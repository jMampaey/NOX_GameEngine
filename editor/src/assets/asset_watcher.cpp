#include "asset_watcher.hpp"
#include "asset_events.hpp"
#include "cooker.hpp"
#include "asset_meta.hpp"
#include "file_utils.hpp"
#include "log.hpp"
#include "model_import.hpp" // ExtractModelMaterials, UseEmbeddedMaterial
#include "model_meta.hpp"   // import settings in a model's .meta
#include "nox_scene.hpp"
#include "recycle_bin.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>

namespace fs = std::filesystem;

namespace {
    // Copies a relative source path into an event's fixed buffer. Paths that
    // don't fit are truncated (logged) — the event is still delivered, because
    // the ID is what matters; the path is display metadata.
    template<size_t Size>
    void CopyEventPath(char (&out)[Size], const std::string& path) {
        if (path.size() >= Size)
            Log::Warning("[AssetWatcher] source path longer than {} characters, truncated in event: '{}'", Size - 1, path);
        const size_t length = std::min(path.size(), Size - 1);
        memcpy(out, path.data(), length);
        out[length] = '\0';
    }

    // Newest last-write time of a source and its .meta — what a failed cook is
    // remembered by, so it is retried as soon as either changes
    fs::file_time_type ChangeStamp(const std::string& source) {
        std::error_code error;
        const auto sourceTime = fs::last_write_time(source, error);
        const auto metaTime   = fs::last_write_time(source + ".meta", error);
        return std::max(sourceTime, error ? fs::file_time_type::min() : metaTime);
    }

    // ── Helpers for the editor file operations ─────────────────────────────

    std::string Lowercase(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // Backslashes become '/', no trailing separator — so relative paths compare reliably
    std::string Normalise(std::string path) {
        std::replace(path.begin(), path.end(), '\\', '/');
        while (!path.empty() && path.back() == '/') path.pop_back();
        return path;
    }

    // What a file in the source tree is, by its extension
    enum class ManagedKind : uint8_t { None, Asset, Scene };

    ManagedKind ClassifyFile(const std::string& path, AssetType* assetType) {
        const std::string name = fs::path(path).filename().string();
        if (AssetTypeFromSourcePath(name.c_str(), assetType)) return ManagedKind::Asset;
        if (Lowercase(fs::path(name).extension().string()) == ".noxscene") return ManagedKind::Scene;
        return ManagedKind::None;
    }

    // Both paths exist and name the same file — on Windows a case-only rename
    // ("Crate.obj" → "crate.obj") targets the file it renames
    bool SameFile(const fs::path& a, const fs::path& b) {
        std::error_code error;
        return fs::exists(b, error) && fs::equivalent(a, b, error) && !error;
    }

    std::string JoinRelative(const std::string& folder, const std::string& name) {
        return folder.empty() ? name : folder + "/" + name;
    }

    // A model file in the source tree, for the model-material requests
    bool IsModel(const std::string& relative) {
        AssetType type{};
        return ClassifyFile(relative, &type) == ManagedKind::Asset && type == AssetType::Model;
    }
}

// ── Lifetime ───────────────────────────────────────────────────────────────

bool AssetWatcher::Init(const char* sourceRoot, const char* cookedDir, const AssetTable& snapshot,
                        const uint32_t pollMs, const bool startThread,
                        const std::vector<std::string>& knownWarnings) {
    Shutdown();
    if (!sourceRoot || !cookedDir) return false;

    m_scanner   = std::make_unique<AssetScanner>(sourceRoot, cookedDir);
    m_table      = snapshot;
    m_sourceRoot = sourceRoot;
    m_cookedDir  = cookedDir;
    m_pollMs    = pollMs;
    m_failedCooks.clear();
    {
        std::lock_guard lock(m_warningsLock);
        m_lastWarnings = knownWarnings;
    }
    {
        std::lock_guard lock(m_requestsLock);
        m_fileRequests.clear();
        m_cleanRequests.clear();
    }
    m_recookAll = false;
    {
        std::lock_guard lock(m_stopLock);
        m_stop = false;
    }

    // Synchronous first poll: stale or missing cooked files are written before
    // anything tries to load them
    ScanOnce();

    if (startThread) {
        try {
            m_thread = std::thread(&AssetWatcher::ThreadMain, this);
        } catch (const std::system_error& e) {
            Log::Error("[AssetWatcher] could not start the watcher thread: {}", e.what());
            return false;
        }
    }
    return true;
}

void AssetWatcher::Shutdown() {
    {
        std::lock_guard lock(m_stopLock);
        m_stop = true;
    }
    m_stopSignal.notify_all();
    if (m_thread.joinable()) m_thread.join();

    // The thread is gone, so this is the only place left to carry out what the
    // editor queued since the last poll (a material saved just before Exit,
    // say). Safe to run here: nothing else touches the table any more. The
    // events these requests produce have nobody to receive them.
    if (m_scanner) ProcessRequests();
}

void AssetWatcher::ThreadMain() {
    for (;;) {
        {
            // Wakes immediately on Shutdown instead of finishing the interval
            std::unique_lock lock(m_stopLock);
            if (m_stopSignal.wait_for(lock, std::chrono::milliseconds(m_pollMs), [this] { return m_stop; })) return;
        }
        ScanOnce();
    }
}

// ── Polling ────────────────────────────────────────────────────────────────

bool AssetWatcher::TryCook(const AssetChange& change, const bool force) {
    const fs::file_time_type stamp = ChangeStamp(m_scanner->SourcePath(change.sourcePath));

    auto failed = std::find_if(m_failedCooks.begin(), m_failedCooks.end(),
                               [&](const FailedCook& f) { return f.id == change.id; });
    if (!force && failed != m_failedCooks.end() && failed->stamp == stamp)
        return false; // same files that failed last time — wait for an edit

    if (m_scanner->Cook(change)) {
        if (failed != m_failedCooks.end()) m_failedCooks.erase(failed);
        return true;
    }

    if (failed != m_failedCooks.end()) failed->stamp = stamp;
    else m_failedCooks.push_back({change.id, stamp});
    Log::Warning("[AssetWatcher] '{}' will be cooked again after it is saved", change.sourcePath);

    AssetCookFailedEvent event;
    event.id   = change.id;
    event.type = change.type;
    CopyEventPath(event.sourcePath, change.sourcePath);
    Enqueue(EVENT_ASSET_COOK_FAILED, event);
    return false;
}

void AssetWatcher::ScanOnce() {
    if (!m_scanner) return;

    ProcessRequests(); // editor file operations first, so this scan sees their result

    const bool           recookAll = m_recookAll.exchange(false);
    AssetScanResult      result    = m_scanner->Scan(m_table);
    std::vector<AssetID> handled; // cooked (or attempted) this poll, for Recook All

    ReportWarnings(std::move(result.warnings));

    for (const AssetChange& change : result.changes) {
        switch (change.kind) {
            case AssetChangeKind::Added: {
                if (change.needsCook || recookAll) TryCook(change, recookAll);
                handled.push_back(change.id);

                // Sent even if the cook failed: the asset exists; it becomes
                // loadable with the UPDATED event of a later successful cook
                AssetAddedEvent event;
                event.id   = change.id;
                event.type = change.type;
                CopyEventPath(event.sourcePath, change.sourcePath);
                Enqueue(EVENT_ASSET_ADDED, event);
                break;
            }
            case AssetChangeKind::Moved: {
                AssetMovedEvent event;
                event.id   = change.id;
                event.type = change.type;
                CopyEventPath(event.newSourcePath, change.sourcePath);
                Enqueue(EVENT_ASSET_MOVED, event);

                // Normally nothing to cook — unless the file was also edited
                if ((change.needsCook || recookAll) && TryCook(change, recookAll))
                    Enqueue(EVENT_ASSET_UPDATED, AssetUpdatedEvent{change.id, change.type});
                handled.push_back(change.id);
                break;
            }
            case AssetChangeKind::Modified:
                if (TryCook(change, recookAll))
                    Enqueue(EVENT_ASSET_UPDATED, AssetUpdatedEvent{change.id, change.type});
                handled.push_back(change.id);
                break;

            case AssetChangeKind::Removed:
                m_failedCooks.erase(std::remove_if(m_failedCooks.begin(), m_failedCooks.end(),
                                                   [&](const FailedCook& f) { return f.id == change.id; }),
                                    m_failedCooks.end());
                AssetRemovedEvent event;
                event.id   = change.id;
                event.type = change.type;
                CopyEventPath(event.sourcePath, change.sourcePath); // the last known path
                Enqueue(EVENT_ASSET_REMOVED, event);
                break;
        }
    }

    if (!recookAll) return;

    // Recook All: everything the scan didn't already handle
    for (const AssetRecord& record : m_table) {
        if (std::find(handled.begin(), handled.end(), record.id) != handled.end()) continue;

        AssetChange change;
        change.kind       = AssetChangeKind::Modified;
        change.id         = record.id;
        change.type       = record.type;
        change.sourcePath = record.sourcePath;
        change.needsCook  = true;
        if (TryCook(change, true)) Enqueue(EVENT_ASSET_UPDATED, AssetUpdatedEvent{record.id, record.type});
    }
}

void AssetWatcher::ReportWarnings(std::vector<std::string> warnings) {
    // m_lastWarnings is only written on this thread, so reading it here
    // without the lock is safe; the lock guards the readers on other threads
    for (const std::string& warning : warnings)
        if (std::find(m_lastWarnings.begin(), m_lastWarnings.end(), warning) == m_lastWarnings.end())
            Log::Warning("[AssetWatcher] {}", warning);

    std::lock_guard lock(m_warningsLock);
    m_lastWarnings = std::move(warnings);
}

std::vector<std::string> AssetWatcher::CurrentWarnings() const {
    std::lock_guard lock(m_warningsLock);
    return m_lastWarnings;
}

// ── Editor file operations ─────────────────────────────────────────────────

void AssetWatcher::RequestMove(std::string fromRelative, std::string toRelative) {
    std::lock_guard lock(m_requestsLock);
    m_fileRequests.push_back({AssetFileOp::Move, {std::move(fromRelative)}, std::move(toRelative)});
}

void AssetWatcher::RequestDelete(std::vector<std::string> relativePaths) {
    std::lock_guard lock(m_requestsLock);
    m_fileRequests.push_back({AssetFileOp::Delete, std::move(relativePaths), {}});
}

void AssetWatcher::RequestCreateFolder(std::string relativePath) {
    std::lock_guard lock(m_requestsLock);
    m_fileRequests.push_back({AssetFileOp::CreateFolder, {}, std::move(relativePath)});
}

void AssetWatcher::RequestImport(std::vector<std::string> externalPaths, std::string targetFolder) {
    std::lock_guard lock(m_requestsLock);
    m_fileRequests.push_back({AssetFileOp::Import, std::move(externalPaths), std::move(targetFolder)});
}

void AssetWatcher::RequestCreateScene(std::string relativePath) {
    std::lock_guard lock(m_requestsLock);
    m_fileRequests.push_back({AssetFileOp::CreateScene, {}, std::move(relativePath)});
}

void AssetWatcher::RequestCreateMaterial(std::string relativePath, MaterialSource material, AssetID id) {
    std::lock_guard lock(m_requestsLock);
    FileRequest     request{AssetFileOp::CreateMaterial, {}, std::move(relativePath)};
    request.material = material;
    request.id       = id;
    m_fileRequests.push_back(std::move(request));
}

void AssetWatcher::RequestWriteMaterial(std::string relativePath, MaterialSource material) {
    std::lock_guard lock(m_requestsLock);
    FileRequest     request{AssetFileOp::WriteMaterial, {}, std::move(relativePath)};
    request.material = material;
    m_fileRequests.push_back(std::move(request));
}

void AssetWatcher::RequestExtractMaterials(std::string modelRelative, std::string folderRelative,
                                           std::vector<std::string> keys) {
    std::lock_guard lock(m_requestsLock);
    FileRequest     request{AssetFileOp::ExtractMaterials, std::move(keys), std::move(modelRelative)};
    request.folder = std::move(folderRelative);
    m_fileRequests.push_back(std::move(request));
}

void AssetWatcher::RequestUseEmbeddedMaterial(std::string modelRelative, std::string key) {
    std::lock_guard lock(m_requestsLock);
    m_fileRequests.push_back({AssetFileOp::UseEmbeddedMaterial, {std::move(key)}, std::move(modelRelative)});
}

void AssetWatcher::RequestModelSettings(std::string modelRelative, const ModelImportSettings settings) {
    RequestModelSettings(std::move(modelRelative), settings, {});
}

void AssetWatcher::RequestModelSettings(std::string modelRelative, const ModelImportSettings settings,
                                        std::vector<ClipSettings> clips) {
    std::lock_guard lock(m_requestsLock);
    FileRequest     request{AssetFileOp::ImportSettings, {}, std::move(modelRelative)};
    request.forModel      = true;
    request.modelSettings = settings;
    request.clips         = std::move(clips);
    m_fileRequests.push_back(std::move(request));
}

void AssetWatcher::RequestTextureSettings(std::string textureRelative, const TextureUsage usage, const bool flipGreen) {
    std::lock_guard lock(m_requestsLock);
    FileRequest     request{AssetFileOp::ImportSettings, {}, std::move(textureRelative)};
    request.usage     = usage;
    request.flipGreen = flipGreen;
    m_fileRequests.push_back(std::move(request));
}

void AssetWatcher::RequestEnvironmentSettings(std::string environmentRelative, const EnvironmentImportSettings settings) {
    std::lock_guard lock(m_requestsLock);
    FileRequest     request{AssetFileOp::ImportSettings, {}, std::move(environmentRelative)};
    request.forEnvironment = true;
    request.environment    = settings;
    m_fileRequests.push_back(std::move(request));
}

void AssetWatcher::RequestCleanOrphans(std::vector<std::string> paths) {
    std::lock_guard lock(m_requestsLock);
    m_cleanRequests.insert(m_cleanRequests.end(), std::make_move_iterator(paths.begin()),
                           std::make_move_iterator(paths.end()));
}

void AssetWatcher::SetDeleteFunction(const DeleteFunction function) {
    m_delete = function;
}

void AssetWatcher::ProcessRequests() {
    std::vector<FileRequest> requests;
    std::vector<std::string> cleans;
    {
        std::lock_guard lock(m_requestsLock);
        requests.swap(m_fileRequests);
        cleans.swap(m_cleanRequests);
    }

    // In request order: "create folder, then move into it" must work
    for (const FileRequest& request : requests) {
        std::string reason;
        switch (request.op) {
            case AssetFileOp::Move: {
                const bool ok = MoveEntry(request.paths[0], request.target, &reason);
                ReportFileOp(AssetFileOp::Move, ok, ok ? Normalise(request.target) : Normalise(request.paths[0]),
                             ok ? std::string() : "cannot move to '" + request.target + "': " + reason);
                break;
            }
            case AssetFileOp::Delete:
                for (const std::string& path : request.paths) {
                    reason.clear();
                    const bool ok = DeleteEntry(path, &reason);
                    ReportFileOp(AssetFileOp::Delete, ok, Normalise(path), reason);
                }
                break;

            case AssetFileOp::CreateFolder: {
                const bool ok = CreateFolder(request.target, &reason);
                ReportFileOp(AssetFileOp::CreateFolder, ok, Normalise(request.target), reason);
                break;
            }
            case AssetFileOp::CreateScene: {
                const bool ok = CreateScene(request.target, &reason);
                ReportFileOp(AssetFileOp::CreateScene, ok, Normalise(request.target), reason);
                break;
            }
            case AssetFileOp::CreateMaterial: {
                const bool ok = CreateMaterial(request.target, request.material, request.id, &reason);
                ReportFileOp(AssetFileOp::CreateMaterial, ok, Normalise(request.target), reason);
                break;
            }
            case AssetFileOp::WriteMaterial: {
                const bool ok = WriteMaterial(request.target, request.material, &reason);
                ReportFileOp(AssetFileOp::WriteMaterial, ok, Normalise(request.target), reason);
                break;
            }
            case AssetFileOp::Import:
                for (const std::string& external : request.paths) {
                    reason.clear();
                    std::string imported;
                    const bool  ok = ImportFile(external, request.target, &imported, &reason);
                    ReportFileOp(AssetFileOp::Import, ok, ok ? imported : fs::path(external).filename().string(),
                                 reason);
                }
                break;

            case AssetFileOp::ExtractMaterials: {
                const std::string model  = Normalise(request.target);
                const std::string folder = Normalise(request.folder);
                std::vector<ExtractedMaterial> written;
                bool ok = false;
                if (!IsSafeRelativePath(model) || !IsModel(model)) reason = "not a model file";
                else if (!folder.empty() && !IsSafeRelativePath(folder)) reason = "invalid folder";
                else ok = ExtractModelMaterials(m_sourceRoot, model, folder, request.paths, &written, &reason);

                for (const ExtractedMaterial& material : written)
                    ReportFileOp(AssetFileOp::ExtractMaterials, true, material.path, {});
                if (!ok || !reason.empty()) // a failure, or some written before one
                    ReportFileOp(AssetFileOp::ExtractMaterials, false, model, reason);
                break;
            }
            case AssetFileOp::ImportSettings: {
                const bool ok = WriteImportSettings(request, &reason);
                ReportFileOp(AssetFileOp::ImportSettings, ok, Normalise(request.target), reason);
                break;
            }
            case AssetFileOp::UseEmbeddedMaterial: {
                const std::string model = Normalise(request.target);
                bool ok = false;
                if (!IsSafeRelativePath(model) || !IsModel(model)) reason = "not a model file";
                else if (request.paths.empty()) reason = "no material";
                else ok = UseEmbeddedMaterial(m_sourceRoot, model, request.paths[0], &reason);
                ReportFileOp(AssetFileOp::UseEmbeddedMaterial, ok, model, reason);
                break;
            }
        }
    }

    if (!cleans.empty()) ProcessCleanOrphans(cleans);
}

void AssetWatcher::ReportFileOp(const AssetFileOp op, const bool succeeded, const std::string& path,
                                const std::string& reason) {
    static constexpr const char* k_names[] = {"move",           "delete",          "create folder",
                                              "import",         "create scene",    "create material",
                                              "write material", "extract material", "use embedded material",
                                              "import settings"};
    static_assert(std::size(k_names) == static_cast<size_t>(AssetFileOp::ImportSettings) + 1,
                  "one name per AssetFileOp");
    const char* name = k_names[static_cast<uint8_t>(op)];

    if (succeeded) Log::Info("[AssetWatcher] {}: '{}'", name, path);
    else Log::Error("[AssetWatcher] {} failed for '{}': {}", name, path, reason);

    AssetFileOpEvent event;
    event.op        = op;
    event.succeeded = succeeded;
    CopyEventPath(event.path, path);
    if (!succeeded) {
        // The reason is a toast message; a cut-off one is fine (the Console has it all)
        const size_t length = std::min(reason.size(), sizeof(event.reason) - 1);
        memcpy(event.reason, reason.data(), length);
        event.reason[length] = '\0';
    }
    Enqueue(EVENT_ASSET_FILE_OP, event);
}

bool AssetWatcher::WriteImportSettings(const FileRequest& request, std::string* reason) {
    auto refuse = [&](std::string why) {
        *reason = std::move(why);
        return false;
    };

    std::string file, key;
    const bool  sub = SplitSubAssetPath(Normalise(request.target), &file, &key);
    if (!sub) file = Normalise(request.target);
    if (!IsSafeRelativePath(file)) return refuse("invalid path");
    const std::string metaPath = m_scanner->SourcePath(file) + ".meta";

    // ── A model ────────────────────────────────────────────────────────────
    if (request.forModel) {
        if (sub || !IsModel(file)) return refuse("not a model file");
        if (!std::isfinite(request.modelSettings.scale) || request.modelSettings.scale <= 0.f)
            return refuse("the scale must be greater than 0");
        for (const ClipSettings& clip : request.clips) {
            if (clip.key.empty()) return refuse("a clip without a key");
            for (const ClipNotify& notify : clip.notifies) {
                std::string why;
                if (!IsValidClipNotify(notify, &why)) return refuse("a notify of '" + clip.key + "': " + why);
            }
        }
        ModelMetaData data;
        if (ReadModelMeta(metaPath.c_str(), &data) != SubAssetReadResult::Ok) return refuse("its .meta can't be read");
        // A different importMaterials changes the sub-asset list: have the
        // next scan re-import it (kModelImportVersion, model_meta.hpp)
        if (data.settings.importMaterials != request.modelSettings.importMaterials) data.importVersion = 0;
        data.settings = request.modelSettings;
        for (const ClipSettings& clip : request.clips) {
            std::erase_if(data.clips, [&](const ClipSettings& known) { return known.key == clip.key; });
            if (!clip.notifies.empty()) data.clips.push_back(clip);
        }
        if (!WriteModelMeta(metaPath.c_str(), data)) return refuse("could not write its .meta");
        return true;
    }

    // ── An environment ─────────────────────────────────────────────────────
    if (request.forEnvironment) {
        AssetType type{};
        if (sub || ClassifyFile(file, &type) != ManagedKind::Asset || type != AssetType::Environment)
            return refuse("not an environment map");
        const char* bad = nullptr;
        if (!request.environment.IsValid(&bad)) return refuse(std::string("\"") + bad + "\" is out of range");
        AssetMeta meta;
        if (ReadMeta(metaPath.c_str(), &meta) != MetaReadResult::Ok) return refuse("its .meta can't be read");
        if (EnvironmentImportSettings::From(meta) == request.environment) return true; // nothing changes: no re-cook
        request.environment.ApplyTo(meta);
        if (!WriteMeta(metaPath.c_str(), meta)) return refuse("could not write its .meta");
        return true;
    }

    // ── An embedded texture: its entry in the model's .meta ────────────────
    if (sub) {
        if (!IsModel(file)) return refuse("not a model's texture");
        AssetMeta container;
        if (ReadMeta(metaPath.c_str(), &container) != MetaReadResult::Ok) return refuse("the model's .meta can't be read");
        if (!WriteModelMetaWithTextureSettings(metaPath.c_str(), container, key, request.usage, request.flipGreen))
            return refuse("not one of the model's textures, or its .meta can't be written");
        return true;
    }

    // ── A texture file ─────────────────────────────────────────────────────
    AssetType type{};
    if (ClassifyFile(file, &type) != ManagedKind::Asset || type != AssetType::Texture) return refuse("not a texture");
    AssetMeta meta;
    if (ReadMeta(metaPath.c_str(), &meta) != MetaReadResult::Ok) return refuse("its .meta can't be read");
    if (meta.usage == request.usage && meta.flipGreen == request.flipGreen) return true; // nothing changes: no re-cook
    meta.usage     = request.usage;
    meta.flipGreen = request.flipGreen;
    if (!WriteMeta(metaPath.c_str(), meta)) return refuse("could not write its .meta");
    return true;
}

void AssetWatcher::ProcessCleanOrphans(const std::vector<std::string>& paths) {
    // Delete only what is still orphaned now, against this thread's table
    const OrphanedFiles current = FindOrphanedFiles(*m_scanner, m_table);
    auto stillOrphaned = [&](const std::string& path) {
        return std::find(current.cookedFiles.begin(), current.cookedFiles.end(), path) != current.cookedFiles.end() ||
               std::find(current.metaFiles.begin(), current.metaFiles.end(), path) != current.metaFiles.end();
    };

    uint32_t deleted = 0;
    for (const std::string& path : paths) {
        if (!stillOrphaned(path)) {
            Log::Info("[AssetWatcher] kept '{}' - it is no longer orphaned", path);
            continue;
        }
        std::error_code error;
        if (fs::remove(path, error)) ++deleted;
        else if (error) Log::Error("[AssetWatcher] could not delete '{}': {}", path, error.message());
    }
    Log::Info("[AssetWatcher] cleaned up {} orphaned file(s)", deleted);
}

bool AssetWatcher::MoveEntry(const std::string& fromRelative, const std::string& toRelative, std::string* reason) {
    auto refuse = [&](std::string why) {
        *reason = std::move(why);
        return false;
    };

    if (!IsSafeRelativePath(fromRelative) || !IsSafeRelativePath(toRelative)) return refuse("invalid path");
    if (Normalise(fromRelative) == Normalise(toRelative)) return true;

    const fs::path from = m_scanner->SourcePath(fromRelative);
    const fs::path to   = m_scanner->SourcePath(toRelative);

    std::error_code error;
    if (!fs::exists(from, error)) return refuse("it does not exist");
    const bool caseOnlyRename = SameFile(from, to);

    // ── A folder: one rename moves every source and .meta inside it ────────
    if (fs::is_directory(from, error)) {
        // Case-insensitive like the file system: "Props" into "props/x" is
        // still a move into itself
        const std::string fromPrefix = Lowercase(Normalise(fromRelative)) + "/";
        if (Lowercase(Normalise(toRelative)).rfind(fromPrefix, 0) == 0)
            return refuse("a folder cannot be moved into itself");
        if (!caseOnlyRename && fs::exists(to, error)) return refuse("something with that name already exists");

        fs::create_directories(to.parent_path(), error);
        if (error) return refuse("cannot create the folder: " + error.message());
        fs::rename(from, to, error);
        if (error) return refuse(error.message());
        return true;
    }

    // ── A single file ──────────────────────────────────────────────────────
    AssetType         fromType{}, toType{};
    const ManagedKind fromKind = ClassifyFile(fromRelative, &fromType);
    const ManagedKind toKind   = ClassifyFile(toRelative, &toType);
    if (fromKind == ManagedKind::None) return refuse("it is not an asset or scene file");
    if (fromKind != toKind || (fromKind == ManagedKind::Asset && fromType != toType))
        return refuse("the file extension (file type) must stay the same");

    const fs::path fromMeta = from.string() + ".meta";
    const fs::path toMeta   = to.string() + ".meta";
    if (!caseOnlyRename &&
        (fs::exists(to, error) || (fromKind == ManagedKind::Asset && fs::exists(toMeta, error))))
        return refuse("a file with that name already exists");

    fs::create_directories(to.parent_path(), error);
    if (error) return refuse("cannot create the folder: " + error.message());

    // Source first, then the .meta: if the second step failed, the next scan
    // would still find the .meta as "moved without it" and adopt it
    fs::rename(from, to, error);
    if (error) return refuse(error.message());

    if (fromKind == ManagedKind::Asset && fs::exists(fromMeta, error)) {
        fs::rename(fromMeta, toMeta, error);
        if (error) Log::Warning("[AssetWatcher] moved '{}' but not its .meta ({}) - the next scan picks it up",
                                fromRelative, error.message());
    }
    return true;
}

bool AssetWatcher::DeleteEntry(const std::string& relative, std::string* reason) {
    if (!IsSafeRelativePath(relative)) {
        *reason = "invalid path";
        return false;
    }

    const fs::path  path = m_scanner->SourcePath(relative);
    std::error_code error;
    if (!fs::exists(path, error)) {
        *reason = "it does not exist";
        return false;
    }

    // A folder goes as a whole, unknown files included — the user deleted
    // the folder. A single file must be managed; its .meta goes with it.
    std::vector<fs::path> targets{path};
    if (!fs::is_directory(path, error)) {
        AssetType         type{};
        const ManagedKind kind = ClassifyFile(relative, &type);
        if (kind == ManagedKind::None) {
            *reason = "it is not an asset, scene or folder";
            return false;
        }
        const fs::path meta = path.string() + ".meta";
        if (kind == ManagedKind::Asset && fs::exists(meta, error)) targets.push_back(meta);
    }

    std::string deleteError;
    const bool  ok = m_delete ? m_delete(targets, &deleteError) : MoveToRecycleBin(targets, &deleteError);
    if (!ok) *reason = deleteError.empty() ? "could not delete it" : deleteError;
    return ok;
}

bool AssetWatcher::CreateFolder(const std::string& relative, std::string* reason) {
    if (!IsSafeRelativePath(relative)) {
        *reason = "invalid path";
        return false;
    }

    const fs::path  path = m_scanner->SourcePath(relative);
    std::error_code error;
    if (fs::exists(path, error)) {
        *reason = "something with that name already exists";
        return false;
    }
    fs::create_directories(path, error);
    if (error) {
        *reason = error.message();
        return false;
    }
    return true;
}

bool AssetWatcher::CreateScene(const std::string& relative, std::string* reason) {
    auto refuse = [&](std::string why) {
        *reason = std::move(why);
        return false;
    };

    AssetType type{};
    if (!IsSafeRelativePath(relative)) return refuse("invalid path");
    if (ClassifyFile(relative, &type) != ManagedKind::Scene) return refuse("a scene file must end in .noxscene");

    const fs::path  path = m_scanner->SourcePath(relative);
    std::error_code error;
    if (fs::exists(path, error)) return refuse("a file with that name already exists");
    fs::create_directories(path.parent_path(), error);
    if (error) return refuse("cannot create the folder: " + error.message());

    // The smallest file SceneSerializer accepts: the header and an empty
    // entity list (no materials table since v3 — materials are assets).
    // Opening it gives an empty scene; the first save fills it in.
    std::ofstream file(path, std::ios::binary);
    if (!file) return refuse("cannot open the file for writing");
    file << "{\n  \"format\": \"noxscene\",\n  \"version\": " << NOX_SCENE_VERSION
         << ",\n  \"entities\": []\n}\n";
    if (!file) return refuse("could not write the file");
    return true;
}

bool AssetWatcher::CreateMaterial(const std::string& relative, const MaterialSource& material, const AssetID& id,
                                  std::string* reason) {
    auto refuse = [&](std::string why) {
        *reason = std::move(why);
        return false;
    };

    AssetType type{};
    if (!IsSafeRelativePath(relative)) return refuse("invalid path");
    if (ClassifyFile(relative, &type) != ManagedKind::Asset || type != AssetType::Material)
        return refuse("a material file must end in .noxmat");
    if (!id.IsValid()) return refuse("no asset ID");
    if (FindRecord(m_table, id)) return refuse("that asset ID is already in use");

    const fs::path  path = m_scanner->SourcePath(relative);
    const fs::path  meta = path.string() + ".meta";
    std::error_code error;
    if (fs::exists(path, error) || fs::exists(meta, error)) return refuse("a file with that name already exists");
    fs::create_directories(path.parent_path(), error);
    if (error) return refuse("cannot create the folder: " + error.message());

    // The .meta first: a scan that ran between the two writes would otherwise
    // see the source alone and give it a new UUID
    if (!WriteMeta(meta.string().c_str(), {id, AssetType::Material})) return refuse("could not write the .meta");

    const std::string text = WriteMaterialSource(material);
    if (!WriteFileAtomic(path.string().c_str(), text.data(), text.size())) {
        fs::remove(meta, error); // no source: the .meta would be an orphan
        return refuse("could not write the file");
    }
    return true;
}

bool AssetWatcher::WriteMaterial(const std::string& relative, const MaterialSource& material, std::string* reason) {
    auto refuse = [&](std::string why) {
        *reason = std::move(why);
        return false;
    };

    AssetType type{};
    if (!IsSafeRelativePath(relative)) return refuse("invalid path");
    if (ClassifyFile(relative, &type) != ManagedKind::Asset || type != AssetType::Material)
        return refuse("not a material file (.noxmat)");

    const fs::path  path = m_scanner->SourcePath(relative);
    std::error_code error;
    if (!fs::is_regular_file(path, error)) return refuse("it does not exist");

    // Atomic: the scanner (same thread) or an editor reading it never sees half a file
    const std::string text = WriteMaterialSource(material);
    if (!WriteFileAtomic(path.string().c_str(), text.data(), text.size())) return refuse("could not write the file");
    return true;
}

bool AssetWatcher::ImportFile(const std::string& external, const std::string& targetFolder,
                              std::string* importedRelative, std::string* reason) {
    auto refuse = [&](std::string why) {
        *reason = std::move(why);
        return false;
    };

    const std::string folder = Normalise(targetFolder);
    if (!folder.empty() && !IsSafeRelativePath(folder)) return refuse("invalid target folder");

    const fs::path  source = external;
    std::error_code error;
    if (!fs::is_regular_file(source, error)) return refuse("the file does not exist");

    AssetType type{};
    if (ClassifyFile(source.filename().string(), &type) != ManagedKind::Asset)
        return refuse("only models, meshes, textures and materials can be imported");

    const fs::path folderPath = folder.empty() ? fs::path(m_sourceRoot) : fs::path(m_scanner->SourcePath(folder));
    fs::create_directories(folderPath, error);
    if (error) return refuse("cannot create the folder: " + error.message());

    // "crate.obj", then "crate (1).obj", "crate (2).obj", ... — the .meta
    // name must be free too, or the new file would adopt a stale identity
    const std::string stem      = source.stem().string();
    const std::string extension = source.extension().string();
    std::string       name;
    for (uint32_t n = 0; n < 1000 && name.empty(); ++n) {
        std::string candidate = n == 0 ? stem + extension : stem + " (" + std::to_string(n) + ")" + extension;
        if (!fs::exists(folderPath / candidate, error) && !fs::exists(folderPath / (candidate + ".meta"), error))
            name = std::move(candidate);
    }
    if (name.empty()) return refuse("no free file name");

    // Only the source: the watcher writes a new .meta (new UUID) on the next scan
    fs::copy_file(source, folderPath / name, fs::copy_options::none, error);
    if (error) return refuse(error.message());

    *importedRelative = JoinRelative(folder, name);
    return true;
}

// ── Events ─────────────────────────────────────────────────────────────────

template<typename Payload>
void AssetWatcher::Enqueue(const EventID id, const Payload& payload) {
    static_assert(sizeof(Payload) <= EVENT_QUEUE_MAX_PAYLOAD, "event payload does not fit a queue slot");

    PendingEvent event;
    event.id = id;
    memcpy(event.payload, &payload, sizeof(Payload));

    std::lock_guard lock(m_eventsLock);
    m_events.push_back(event);
}

void AssetWatcher::FlushEvents(EventBus* bus) {
    // Take the whole batch under the lock, publish without it
    std::vector<PendingEvent> batch;
    {
        std::lock_guard lock(m_eventsLock);
        batch.swap(m_events);
    }
    if (batch.empty()) return;

    if (!bus) {
        if (!m_warnedNullBus) {
            Log::Error("[AssetWatcher] FlushEvents called without an EventBus - {} asset events discarded",
                       batch.size());
            m_warnedNullBus = true;
        }
        return;
    }

    for (const PendingEvent& event : batch) bus->Publish(event.id, event.payload);
}