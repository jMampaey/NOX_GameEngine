#include "asset_scanner.hpp"
#include "cooker.hpp"
#include "gltf_parser.hpp"
#include "model_cook.hpp"
#include "model_import.hpp"
#include "model_meta.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"
#include "nox_mat.hpp"
#include "nox_skel.hpp"
#include "nox_anim.hpp"
#include "nox_env.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace fs = std::filesystem;

// ── Helpers ────────────────────────────────────────────────────────────────

namespace {
    constexpr const char* kMetaExtension = ".meta";

    bool EndsWith(const std::string& str, const char* suffix) {
        const size_t length = strlen(suffix);
        return str.size() >= length && str.compare(str.size() - length, length, suffix) == 0;
    }

    std::string IdText(const AssetID id) {
        char text[AssetID::kStringSize];
        id.ToString(text, sizeof(text));
        return text;
    }

    // Creation time for duplicate resolution. std::filesystem has no creation
    // time, so this goes to Win32; elsewhere (local test builds) the last-write
    // time stands in.
    uint64_t CreationTime(const std::string& path) {
#ifdef _WIN32
        WIN32_FILE_ATTRIBUTE_DATA data = {};
        if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data)) return UINT64_MAX;
        return (static_cast<uint64_t>(data.ftCreationTime.dwHighDateTime) << 32) | data.ftCreationTime.dwLowDateTime;
#else
        std::error_code error;
        const auto time = fs::last_write_time(path, error);
        return error ? UINT64_MAX : static_cast<uint64_t>(time.time_since_epoch().count());
#endif
    }

    // The two leading header fields every cooked format shares
    bool ReadCookedFormat(const std::string& path, uint32_t* magic, uint32_t* version) {
        FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
        uint32_t words[2] = {};
        const bool ok = fread(words, sizeof(words), 1, f) == 1;
        fclose(f);
        *magic   = words[0];
        *version = words[1];
        return ok;
    }

    // True when `a` was written after `b` (false if either can't be read)
    bool IsNewer(const std::string& a, const std::string& b) {
        std::error_code error;
        const auto aTime = fs::last_write_time(a, error);
        if (error) return false;
        const auto bTime = fs::last_write_time(b, error);
        return !error && aTime > bTime;
    }

    // A source found in this scan
    struct Found {
        std::string relative;
        AssetType   type     = AssetType::Mesh;
        AssetID     id;
        uint64_t    creation = 0;
    };

    // One asset this scan saw: a source, or a sub-asset of a model
    struct Entry {
        AssetID     id;
        AssetType   type = AssetType::Mesh;
        std::string path; // table path ("<file>|<key>" for a sub-asset)
        bool        cook = false;
        std::string label; // sub-assets only (AssetRecord::label)
    };
}

AssetRecord* FindRecord(AssetTable& table, const AssetID id) {
    for (AssetRecord& record : table)
        if (record.id == id) return &record;
    return nullptr;
}

const AssetRecord* FindRecord(const AssetTable& table, const AssetID id) {
    for (const AssetRecord& record : table)
        if (record.id == id) return &record;
    return nullptr;
}

// ── AssetScanner ───────────────────────────────────────────────────────────

AssetScanner::AssetScanner(std::string sourceRoot, std::string cookedDir)
    : m_sourceRoot(std::move(sourceRoot)), m_cookedDir(std::move(cookedDir)) {}

std::string AssetScanner::SourcePath(const std::string& relative) const {
    if (m_sourceRoot.empty()) return relative;
    const char last = m_sourceRoot.back();
    return (last == '/' || last == '\\') ? m_sourceRoot + relative : m_sourceRoot + "/" + relative;
}

std::string AssetScanner::CookedPath(const AssetID id, const AssetType type) const {
    char path[1024];
    return MakeCookedPath(path, sizeof(path), m_cookedDir.c_str(), id, type) ? std::string(path) : std::string();
}

bool AssetScanner::NeedsCook(const std::string& relativeSource, const AssetID id, const AssetType type) const {
    // A model has no cooked file of its own; each sub-asset has one, checked
    // against the model file and its .meta (NeedsCook is called with the file)
    if (type == AssetType::Model) return false;

    const std::string cooked = CookedPath(id, type);
    if (cooked.empty()) return true;

    std::error_code error;
    const auto cookedTime = fs::last_write_time(cooked, error);
    if (error) return true; // missing (or unreadable) cooked file

    const std::string source = SourcePath(relativeSource);
    const auto sourceTime = fs::last_write_time(source, error);
    if (!error && sourceTime > cookedTime) return true;

    const auto metaTime = fs::last_write_time(source + kMetaExtension, error);
    if (!error && metaTime > cookedTime) return true;

    // Cooked in an older format (e.g. before a NOX_*_VERSION bump)?
    uint32_t magic = 0, version = 0;
    if (!ReadCookedFormat(cooked, &magic, &version)) return true;
    switch (type) {
        case AssetType::Mesh:     return magic != NOX_MESH_MAGIC || version != NOX_MESH_VERSION;
        case AssetType::Texture:  return magic != NOX_TEX_MAGIC  || version != NOX_TEX_VERSION;
        case AssetType::Material: return magic != NOX_MAT_MAGIC  || version != NOX_MAT_VERSION;
        case AssetType::Model:    return false; // handled above
        case AssetType::Skeleton:      return magic != NOX_SKEL_MAGIC || version != NOX_SKEL_VERSION;
        case AssetType::AnimationClip: return magic != NOX_ANIM_MAGIC || version != NOX_ANIM_VERSION;
        case AssetType::Environment:   return magic != NOX_ENV_MAGIC  || version != NOX_ENV_VERSION;
    }
    return true; // unknown type: cook, and let the cook report it
}

AssetScanResult AssetScanner::Scan(AssetTable& table) const {
    AssetScanResult result;

    // Collected, not logged: a persistent problem (e.g. an orphaned .meta)
    // is found again on every poll, so the caller decides what is new enough
    // to log — see AssetWatcher::ReportWarnings
    auto warn = [&result](std::string message) { result.warnings.push_back(std::move(message)); };

    // ── 1. Walk the source tree ────────────────────────────────────────────
    std::vector<Found>       found;
    std::vector<std::string> metaFiles;    // relative paths of every .meta seen
    std::vector<std::string> brokenMetas;  // relative SOURCE paths whose meta couldn't be used
    std::vector<Found>       withoutMeta;  // sources that have no .meta yet (id not assigned)

    const fs::path root(m_sourceRoot);
    std::error_code error;
    auto it = fs::recursive_directory_iterator(root, error);
    if (error) warn("cannot scan '" + m_sourceRoot + "': " + error.message());

    for (; !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        std::error_code entryError; // one unreadable entry must not stop the scan
        if (!it->is_regular_file(entryError)) continue;

        std::string relative;
        try {
            relative = it->path().lexically_relative(root).generic_string();
        } catch (const std::exception&) {
            warn("skipped a file whose name can't be represented in the ANSI code page");
            continue;
        }

        if (EndsWith(relative, kMetaExtension)) {
            metaFiles.push_back(std::move(relative));
            continue;
        }

        AssetType sourceType;
        if (!AssetTypeFromSourcePath(relative.c_str(), &sourceType)) continue;

        const std::string source   = SourcePath(relative);
        const std::string metaPath = source + kMetaExtension;

        AssetMeta meta;
        switch (ReadMeta(metaPath.c_str(), &meta)) {
            case MetaReadResult::Ok:
                if (meta.type != sourceType) {
                    warn("'" + relative + ".meta' declares type '" + AssetTypeName(meta.type) + "' but the source is a " +
                         AssetTypeName(sourceType) + " - asset skipped until the .meta is fixed or deleted");
                    brokenMetas.push_back(relative);
                    continue;
                }
                found.push_back({relative, sourceType, meta.id, CreationTime(source)});
                break;

            case MetaReadResult::NotFound:
                // Decided below, once every orphaned .meta is known: this may
                // be a source that was moved without its .meta
                withoutMeta.push_back({relative, sourceType, INVALID_ASSET, CreationTime(source)});
                break;

            case MetaReadResult::Malformed:
            case MetaReadResult::UnsupportedVersion:
                // ReadMeta logged the reason. Never regenerate: the asset would
                // silently get a new identity.
                warn("'" + relative + ".meta' can't be used - asset skipped until it is fixed");
                brokenMetas.push_back(relative);
                break;
        }
    }
    if (error) warn("scan of '" + m_sourceRoot + "' stopped early: " + error.message());

    // ── 1b. Sources moved without their .meta ──────────────────────────────
    // A .meta that became orphaned IN THIS SCAN (the table knew its source at
    // that path until now) is adopted by a new meta-less source with the same
    // file name and type — but only when exactly one of each exists, so the
    // guess is never ambiguous. The .meta is moved next to the source and the
    // asset keeps its UUID: a normal Moved change, no new cooked file, no
    // orphan left behind. A model's sub-assets move with it, because they are
    // listed in the .meta that moves.
    struct NewOrphan {
        std::string metaRelative;
        AssetMeta   meta;
    };
    std::vector<NewOrphan> newOrphans;
    for (const std::string& metaRelative : metaFiles) {
        const std::string sourceRelative = metaRelative.substr(0, metaRelative.size() - strlen(kMetaExtension));
        std::error_code existsError;
        if (fs::exists(SourcePath(sourceRelative), existsError)) continue;

        AssetMeta meta;
        if (ReadMeta(SourcePath(metaRelative).c_str(), &meta) != MetaReadResult::Ok) continue;
        const AssetRecord* known = FindRecord(table, meta.id);
        if (known && known->sourcePath == sourceRelative) newOrphans.push_back({metaRelative, meta});
    }

    auto fileNameOf = [](const std::string& path) {
        const size_t slash = path.find_last_of('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    };

    for (Found& source : withoutMeta) {
        const std::string name = fileNameOf(source.relative);

        const NewOrphan* candidate = nullptr;
        uint32_t candidateCount = 0;
        for (const NewOrphan& orphan : newOrphans) {
            const std::string orphanSource = orphan.metaRelative.substr(0, orphan.metaRelative.size() - strlen(kMetaExtension));
            if (fileNameOf(orphanSource) == name && orphan.meta.type == source.type) {
                candidate = &orphan;
                ++candidateCount;
            }
        }
        const auto sameNameSources = std::count_if(withoutMeta.begin(), withoutMeta.end(), [&](const Found& other) {
            return fileNameOf(other.relative) == name && other.type == source.type;
        });

        const std::string metaPath = SourcePath(source.relative) + kMetaExtension;

        if (candidateCount == 1 && sameNameSources == 1) {
            std::error_code moveError;
            fs::rename(SourcePath(candidate->metaRelative), metaPath, moveError);
            if (!moveError) {
                source.id = candidate->meta.id;
                warn("'" + source.relative + "' was moved without its .meta - moved '" + candidate->metaRelative +
                     "' along, the asset keeps its UUID");
                found.push_back(source);
                continue;
            }
            warn("could not move '" + candidate->metaRelative + "' next to '" + source.relative + "': " +
                 moveError.message() + " - the asset gets a new UUID");
        }

        // A genuinely new asset
        AssetMeta meta;
        meta.id   = AssetID::Generate();
        meta.type = source.type;
        if (!WriteMeta(metaPath.c_str(), meta)) {
            warn("could not create '" + source.relative + ".meta' - asset skipped");
            continue;
        }
        Log::Info("[AssetScanner] created '{}.meta' ({})", source.relative, IdText(meta.id));
        source.id = meta.id;
        found.push_back(source);
    }

    // Directory order isn't guaranteed — sort so every scan is deterministic
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.relative < b.relative; });

    // ── 2. Resolve duplicate UUIDs ─────────────────────────────────────────
    // The older copy keeps the UUID. Ties: the copy the table already knows at
    // that path, then the lexicographically smaller path.
    auto keepsId = [&table](const Found& a, const Found& b) {
        if (a.creation != b.creation) return a.creation < b.creation;
        const AssetRecord* known = FindRecord(table, a.id);
        if (known && known->sourcePath == a.relative) return true;
        if (known && known->sourcePath == b.relative) return false;
        return a.relative < b.relative;
    };

    std::vector<size_t> kept;
    kept.reserve(found.size());
    for (size_t i = 0; i < found.size(); ++i) {
        auto owner = std::find_if(kept.begin(), kept.end(), [&](const size_t k) { return found[k].id == found[i].id; });
        if (owner == kept.end()) {
            kept.push_back(i);
            continue;
        }

        size_t winner = *owner, loser = i;
        if (keepsId(found[i], found[*owner])) std::swap(winner, loser);
        *owner = winner;

        // Only the UUID changes: the copy keeps its import settings (a copied
        // normal map must stay "srgb": false). The meta was read fine in step 1;
        // should it have changed since, the defaults stand in
        const std::string loserMeta = SourcePath(found[loser].relative) + kMetaExtension;
        const AssetID     oldId     = found[loser].id;
        AssetMeta         renewed;
        if (ReadMeta(loserMeta.c_str(), &renewed) != MetaReadResult::Ok) renewed = AssetMeta{};
        renewed.id   = AssetID::Generate();
        renewed.type = found[loser].type;

        bool written;
        if (renewed.type == AssetType::Model) {
            // A copied model is a new model: every mesh in it gets a new
            // identity too, or the two files would fight over the same meshes
            std::vector<SubAssetEntry> subAssets;
            if (ReadSubAssets(loserMeta.c_str(), &subAssets) == SubAssetReadResult::Ok) {
                for (SubAssetEntry& entry : subAssets) entry.id = AssetID::Generate();
                written = WriteModelMeta(loserMeta.c_str(), renewed, subAssets);
            } else {
                written = WriteModelMetaKeepingSubAssets(loserMeta.c_str(), renewed); // no list: imported next
            }
        } else {
            written = WriteMeta(loserMeta.c_str(), renewed);
        }
        if (!written) {
            warn("'" + found[loser].relative + "' duplicates the UUID of '" + found[winner].relative +
                 "' and its .meta could not be rewritten - asset skipped");
            continue;
        }
        found[loser].id = renewed.id;
        warn("'" + found[loser].relative + "' had the same UUID as '" + found[winner].relative + "' (" +
             IdText(oldId) + ") - the newer copy got a new UUID " + IdText(renewed.id));
        kept.push_back(loser);
    }
    std::sort(kept.begin(), kept.end()); // back to path order

    // ── 2b. Everything this scan saw, models expanded into their sub-assets ──
    std::vector<Entry> entries;
    entries.reserve(kept.size());
    for (const size_t k : kept) {
        const Found& f = found[k];
        if (f.type != AssetType::Model) {
            entries.push_back({f.id, f.type, f.relative, NeedsCook(f.relative, f.id, f.type)});
            continue;
        }

        const std::string source   = SourcePath(f.relative);
        const std::string metaPath = source + kMetaExtension;

        // A bad setting or list makes the model "broken" like a bad .meta:
        // cooking it with the defaults would silently ignore the user's edit
        ModelMetaData            data;
        std::string              metaError;
        const SubAssetReadResult read = ReadModelMeta(metaPath.c_str(), &data, &metaError);
        if (read == SubAssetReadResult::Malformed || read == SubAssetReadResult::NotFound) {
            warn("'" + f.relative + ".meta': " + (metaError.empty() ? std::string("can't be read") : metaError) +
                 " - model skipped until it is fixed");
            brokenMetas.push_back(f.relative);
            continue;
        }

        // Re-import when it was never imported or the file changed since:
        // its meshes, textures and materials (model_import.hpp)
        // (or by an older import, which leaves things out: kModelImportVersion)
        if (read == SubAssetReadResult::Absent || IsNewer(source, metaPath) ||
            data.importVersion < kModelImportVersion) {
            ImportedScene scene;
            std::string   parseError;
            if (ParseGltfFile(source.c_str(), &scene, &parseError)) {
                ModelMetaData updated = data;
                updated.container.id   = f.id;
                updated.container.type = AssetType::Model;
                updated.hasSubAssets   = true;

                std::vector<std::string> importWarnings;
                ImportModel(m_sourceRoot, source, scene, read == SubAssetReadResult::Absent, &updated,
                            &importWarnings);
                for (const std::string& warning : importWarnings) warn("'" + f.relative + "': " + warning);

                if (WriteModelMeta(metaPath.c_str(), updated)) data = std::move(updated);
                else warn("could not update '" + f.relative + ".meta' - its sub-assets are unchanged");
            } else {
                warn("cannot read '" + f.relative + "': " + parseError + " - its sub-assets are unchanged");
            }
        }
        const std::vector<SubAssetEntry>& subAssets = data.subAssets;

        entries.push_back({f.id, AssetType::Model, f.relative, false});
        for (const SubAssetEntry& entry : subAssets)
            entries.push_back({entry.id, entry.type, MakeSubAssetPath(f.relative, entry.key),
                               NeedsCook(f.relative, entry.id, entry.type), entry.label}); // against the model file
    }

    // ── 3. Compare with the table ──────────────────────────────────────────
    AssetTable next;
    next.reserve(entries.size() + table.size());

    for (const Entry& e : entries) {
        // A sub-asset whose UUID another asset already uses this scan (a
        // hand-copied .meta): the first one wins, the other is skipped
        if (FindRecord(next, e.id)) {
            warn("'" + e.path + "' has the same UUID as '" + FindRecord(next, e.id)->sourcePath + "' (" +
                 IdText(e.id) + ") - skipped; delete the model's .meta to give its sub-assets new UUIDs");
            continue;
        }

        const AssetRecord* known = FindRecord(table, e.id);

        AssetChange change;
        change.id         = e.id;
        change.type       = e.type;
        change.sourcePath = e.path;
        change.needsCook  = e.cook;

        if (!known) {
            change.kind = AssetChangeKind::Added;
            result.changes.push_back(change);
        } else if (known->sourcePath != e.path) {
            change.kind         = AssetChangeKind::Moved;
            change.previousPath = known->sourcePath;
            result.changes.push_back(change);
        } else if (e.cook || known->type != e.type) {
            // A type change means a different cooked file; a model itself has none
            change.kind      = AssetChangeKind::Modified;
            change.needsCook = e.type != AssetType::Model;
            result.changes.push_back(change);
        }

        next.push_back({e.id, e.type, e.path, e.label});
    }

    // ── 4. Removals ────────────────────────────────────────────────────────
    for (const AssetRecord& record : table) {
        if (FindRecord(next, record.id)) continue;

        // The source is still there but its meta is broken: keep the entry
        // (and a broken model's sub-assets) rather than reporting a removal
        // the user didn't make
        const std::string file = SourceFileOf(record.sourcePath);
        if (std::find(brokenMetas.begin(), brokenMetas.end(), file) != brokenMetas.end()) {
            next.push_back(record);
            continue;
        }

        AssetChange change;
        change.kind       = AssetChangeKind::Removed;
        change.id         = record.id;
        change.type       = record.type;
        change.sourcePath = record.sourcePath;
        result.changes.push_back(change);
    }

    // ── 5. Orphaned metas ──────────────────────────────────────────────────
    std::sort(metaFiles.begin(), metaFiles.end());
    for (const std::string& meta : metaFiles) {
        const std::string sourceRelative = meta.substr(0, meta.size() - strlen(kMetaExtension));
        std::error_code existsError;
        if (!fs::exists(SourcePath(meta), existsError)) continue; // adopted and moved in step 1b
        if (!fs::exists(SourcePath(sourceRelative), existsError))
            warn("orphaned '" + meta + "' - its source file is missing (left on disk in case it is being moved)");
    }

    table = std::move(next);
    return result;
}

bool AssetScanner::Cook(const AssetChange& change) const {
    if (change.kind == AssetChangeKind::Removed) return false;

    if (change.type == AssetType::Model) return true; // nothing of its own to cook

    const std::string cooked = CookedPath(change.id, change.type);
    if (cooked.empty()) {
        Log::Error("[AssetScanner] '{}': cooked path too long", change.sourcePath);
        return false;
    }

    std::error_code error;
    fs::create_directories(m_cookedDir, error);
    if (error) {
        Log::Error("[AssetScanner] cannot create '{}': {}", m_cookedDir, error.message());
        return false;
    }

    // A sub-asset: that one mesh, texture or material, from its model (and
    // the model's .meta)
    std::string file, key;
    if (SplitSubAssetPath(change.sourcePath, &file, &key))
        return CookModelSubAsset(SourcePath(file).c_str(), key, change.id, cooked.c_str());

    // CookByType reads the source's .meta for its import settings (textures: sRGB)
    const std::string source = SourcePath(change.sourcePath);
    return CookByType(change.type, source.c_str(), change.id, cooked.c_str());
}

// ── Orphaned files ─────────────────────────────────────────────────────────

OrphanedFiles FindOrphanedFiles(const AssetScanner& scanner, const AssetTable& table) {
    OrphanedFiles orphans;
    std::error_code error;

    // Cooked files nothing refers to
    for (auto it = fs::directory_iterator(scanner.CookedDir(), error);
         !error && it != fs::directory_iterator(); it.increment(error)) {
        std::error_code entryError;
        if (!it->is_regular_file(entryError)) continue;

        const fs::path&   path = it->path();
        const std::string ext  = path.extension().string();
        AssetType         type;
        if (ext == ".noxmesh")      type = AssetType::Mesh;
        else if (ext == ".noxtex")  type = AssetType::Texture;
        else if (ext == ".noxmtl")  type = AssetType::Material;
        else if (ext == ".noxskel") type = AssetType::Skeleton;
        else if (ext == ".noxanim") type = AssetType::AnimationClip;
        else if (ext == ".noxenv")  type = AssetType::Environment;
        else continue;

        AssetID id;
        const std::string stem = path.stem().string();
        const AssetRecord* record = AssetID::FromString(stem.c_str(), &id) ? FindRecord(table, id) : nullptr;
        const bool used = record && record->type == type;
        if (!used) orphans.cookedFiles.push_back(path.generic_string());
    }

    // .meta files without their source
    error.clear();
    const fs::path root(scanner.SourceRoot());
    for (auto it = fs::recursive_directory_iterator(root, error);
         !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        std::error_code entryError;
        if (!it->is_regular_file(entryError)) continue;

        const std::string path = it->path().generic_string();
        if (!EndsWith(path, kMetaExtension)) continue;
        if (!fs::exists(path.substr(0, path.size() - strlen(kMetaExtension)), entryError))
            orphans.metaFiles.push_back(path);
    }

    std::sort(orphans.cookedFiles.begin(), orphans.cookedFiles.end());
    std::sort(orphans.metaFiles.begin(), orphans.metaFiles.end());
    return orphans;
}

bool IsSafeRelativePath(const std::string& path) {
    if (path.empty() || path.front() == '/' || path.front() == '\\') return false;

    size_t componentStart = 0;
    for (size_t i = 0; i <= path.size(); ++i) {
        const char c = i < path.size() ? path[i] : '/';
        if (c == '/' || c == '\\') {
            const std::string component = path.substr(componentStart, i - componentStart);
            if (component.empty() || component == "." || component == "..") return false;
            componentStart = i + 1;
            continue;
        }
        if (static_cast<unsigned char>(c) < 32 || strchr("<>:\"|?*", c)) return false;
    }
    return true;
}