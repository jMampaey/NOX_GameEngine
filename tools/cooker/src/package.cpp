#include "package.hpp"
#include "asset_references.hpp"
#include "cooker.hpp"
#include "file_utils.hpp"
#include "log.hpp"
#include "nox_scene.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <initializer_list>

namespace fs = std::filesystem;

namespace {

constexpr const char* kMarkerName   = ".noxpackage";
constexpr const char* kManifestName = "manifest.txt";
constexpr const char* kProvenanceName = "ASSETS.md"; // in game/assets
constexpr const char* kRuntimeExe   = "nox_game.exe";
constexpr size_t      kMaxSceneSize = 64u * 1024u * 1024u;

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool EndsWith(const std::string& text, const char* suffix) {
    const size_t length = std::char_traits<char>::length(suffix);
    return text.size() >= length && text.compare(text.size() - length, length, suffix) == 0;
}

bool StartsWith(const std::string& text, const char* prefix) {
    return text.rfind(prefix, 0) == 0;
}

void Fail(std::vector<std::string>& errors, std::string message) {
    Log::Error("[package] {}", message);
    errors.push_back(std::move(message));
}

void Fail(PackageResult& result, std::string message) { Fail(result.errors, std::move(message)); }

constexpr const char kGameMarker[]   = "Nox game package (Phase 22). This folder is replaced by every package run.\n";
constexpr const char kEngineMarker[] = "Nox engine package. This folder is replaced by every engine package run.\n";

// outDir: created if missing; emptied only if empty or a previous package
bool PrepareOutput(const fs::path& out, std::vector<std::string>& errors, const std::string& markerText) {
    std::error_code error;
    if (fs::exists(out, error)) {
        if (!fs::is_directory(out, error)) {
            Fail(errors, out.string() + " exists and is not a folder");
            return false;
        }
        const bool empty    = fs::is_empty(out, error);
        const bool previous = fs::exists(out / kMarkerName, error);
        if (!empty && !previous) {
            Fail(errors, out.string() + " is not empty and not a previous package - refusing to delete it");
            return false;
        }
        for (const auto& entry : fs::directory_iterator(out, error)) fs::remove_all(entry.path(), error);
        if (error) {
            Fail(errors, "could not empty " + out.string() + ": " + error.message());
            return false;
        }
    }
    fs::create_directories(out, error);
    if (error || !fs::is_directory(out)) {
        Fail(errors, "could not create " + out.string());
        return false;
    }
    // The marker first: a failed run can still be replaced by the next one
    if (!WriteFileAtomic((out / kMarkerName).string().c_str(), markerText.data(), markerText.size())) {
        Fail(errors, "could not write the package marker");
        return false;
    }
    return true;
}

bool CopyOne(const fs::path& from, const fs::path& to, std::vector<std::string>& errors) {
    std::error_code error;
    fs::create_directories(to.parent_path(), error);
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, error);
    if (error) {
        Fail(errors, "could not copy " + from.string() + ": " + error.message());
        return false;
    }
    return true;
}

// Every file under `from` to the same relative path under `to`. Returns the
// number of files copied; failures are added to `errors`.
uint32_t CopyTree(const fs::path& from, const fs::path& to, std::vector<std::string>& errors) {
    uint32_t        copied = 0;
    std::error_code error;
    for (fs::recursive_directory_iterator it(from, error), end; it != end; it.increment(error)) {
        if (error) break;
        std::error_code entryError;
        if (!it->is_regular_file(entryError)) continue;
        if (CopyOne(it->path(), to / fs::relative(it->path(), from), errors)) ++copied;
    }
    if (error) Fail(errors, "could not read " + from.string() + ": " + error.message());
    return copied;
}

// "<source>  <-  <what referenced it>", one line per cooked source file
std::string ManifestText(const std::vector<CookSource>& sources, const AssetReferenceResult& references,
                         const fs::path& assets, const bool allAssets, const size_t skipped) {
    const std::string root = assets.generic_string();
    auto relative = [&root](const std::string& path) {
        return path.size() > root.size() && path.compare(0, root.size(), root) == 0 ? path.substr(root.size() + 1)
                                                                                     : path;
    };

    std::string text = "Nox package manifest: the source files cooked into assets/\n";
    if (allAssets) {
        text += "All assets (--all-assets): " + std::to_string(sources.size()) + " source files\n\n";
        for (const CookSource& source : sources) text += relative(source.path) + "\n";
        return text;
    }
    text += std::to_string(references.needed.size()) + " source files referenced by the scenes, " +
            std::to_string(skipped) + " not referenced (not cooked)\n\n";
    for (size_t i = 0; i < references.needed.size(); ++i)
        text += relative(sources[references.needed[i]].path) + "  <-  " + references.neededBy[i] + "\n";
    return text;
}

// Source path relative to the asset root, '/' separators, lower case: how
// the provenance list is matched (Windows paths are case-insensitive)
std::string RelativeKey(const std::string& path, const std::string& root) {
    std::string relative = path.size() > root.size() && path.compare(0, root.size(), root) == 0
                               ? path.substr(root.size() + 1)
                               : path;
    std::replace(relative.begin(), relative.end(), '\\', '/');
    return Lower(relative);
}

} // namespace

std::vector<std::string> ParseProvenanceList(const std::string& text) {
    std::vector<std::string> paths;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        start = end + 1;

        const size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] != '|') continue; // not a table row
        const size_t open = line.find('`');
        if (open == std::string::npos) continue;                        // header / separator
        const size_t close = line.find('`', open + 1);
        if (close == std::string::npos || close == open + 1) continue;
        std::string path = line.substr(open + 1, close - open - 1);
        std::replace(path.begin(), path.end(), '\\', '/');
        paths.push_back(std::move(path));
    }
    return paths;
}

bool IsPackagableScene(const std::string& text, std::string* error) {
    const nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
    auto reject = [error](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (root.is_discarded() || !root.is_object()) return reject("not valid JSON");

    const auto format = root.find("format");
    if (format == root.end() || !format->is_string() || format->get_ref<const std::string&>() != "noxscene")
        return reject("not a .noxscene file");

    const auto version = root.find("version");
    if (version == root.end() || !version->is_number_unsigned()) return reject("missing version");
    const uint64_t v = version->get<uint64_t>();
    if (v > NOX_SCENE_VERSION)
        return reject("version " + std::to_string(v) + " is newer than this engine (" +
                      std::to_string(NOX_SCENE_VERSION) + ")");
    if (v < 3 || root.contains("materials"))
        return reject("version " + std::to_string(v) +
                      " with a materials table - open and save it in the editor to upgrade it");
    return true;
}

bool IsPackagedBinary(const std::string& fileName, const PackageOptions& options) {
    const std::string name = Lower(fileName);
    if (name == kRuntimeExe) return true;
    if (EndsWith(name, ".hlsl")) return true; // the renderer compiles them at startup
    if (EndsWith(name, ".ttf")) return true;  // the renderer's debug-text font
    if (StartsWith(name, "license-") && EndsWith(name, ".txt")) return true; // licences of shipped files (the font)
    if (!EndsWith(name, ".dll")) return false; // no other .exe, no .pdb / .ilk / .lib

    if (name == "engine.scripting.dll") return false;                           // Decision G
    if (name == "engine.debugdraw.dll") return options.includeDebugDraw;
    if (name.rfind("game", 0) == 0 && name != "game.dll") return false;          // hot-reload temp copies
    return true; // engine modules, game.dll, third-party DLLs (Jolt, ...)
}

bool PackageGame(const char* gameDir, const char* binDir, const char* outDir, const PackageOptions& options,
                 PackageResult* outResult) {
    PackageResult  local;
    PackageResult& result = outResult ? *outResult : local;
    result                = {};

    if (!gameDir || !binDir || !outDir) {
        Fail(result, "missing argument");
        return false;
    }
    const fs::path game   = fs::absolute(gameDir);
    const fs::path bin    = fs::absolute(binDir);
    const fs::path out    = fs::absolute(outDir);
    const fs::path assets = game / "assets";

    std::error_code error;
    if (!fs::is_directory(assets, error)) {
        Fail(result, "no assets folder in " + game.string());
        return false;
    }
    if (!fs::is_regular_file(game / "project.noxproject", error)) {
        Fail(result, "no project.noxproject in " + game.string());
        return false;
    }
    if (!fs::is_regular_file(bin / kRuntimeExe, error)) {
        Fail(result, std::string(kRuntimeExe) + " not found in " + bin.string() + " - build game.runtime first");
        return false;
    }

    // ── Scenes: checked before anything is written ─────────────────────────
    std::vector<fs::path>  scenes;
    std::vector<SceneFile> sceneFiles; // their text, for the reference walk
    for (fs::recursive_directory_iterator it(assets, error), end; it != end; it.increment(error)) {
        if (error) break;
        if (!it->is_regular_file(error) || Lower(it->path().extension().string()) != ".noxscene") continue;

        std::string text, why;
        if (!ReadWholeFile(it->path().string().c_str(), &text, kMaxSceneSize)) {
            Fail(result, "could not read " + it->path().string());
            continue;
        }
        if (!IsPackagableScene(text, &why)) {
            Fail(result, it->path().string() + ": " + why);
            continue;
        }
        scenes.push_back(it->path());
        sceneFiles.push_back({fs::relative(it->path(), assets).generic_string(), std::move(text)});
    }
    if (!result.errors.empty()) return false;

    // ── Sources and references: also before anything is written ────────────
    CookAllResult           cooked;
    std::vector<CookSource> sources;
    if (!CollectCookSources(assets.generic_string().c_str(), &sources, &cooked)) {
        Fail(result, "could not scan " + assets.string());
        return false;
    }
    if (cooked.failed > 0 || cooked.duplicates > 0) {
        Fail(result, std::to_string(cooked.failed) + " assets with a broken .meta, " +
                         std::to_string(cooked.duplicates) + " duplicate UUIDs - see the log above");
        return false;
    }

    AssetReferenceResult references;
    std::vector<CookSource> toCook;
    if (options.allAssets) {
        toCook = sources;
    } else {
        references = CollectReferencedSources(sources, sceneFiles, assets.generic_string());
        for (const std::string& missing : references.missing) Fail(result, "missing asset - " + missing);
        if (!result.errors.empty()) return false;
        for (const size_t index : references.needed) toCook.push_back(sources[index]);
    }
    result.skippedAssets = static_cast<uint32_t>(sources.size() - toCook.size());

    // ── Provenance: every file that ships has a known origin and licence ───
    {
        std::string listText;
        if (!ReadWholeFile((assets / kProvenanceName).string().c_str(), &listText, kMaxSceneSize)) {
            Fail(result, std::string("no ") + kProvenanceName + " in " + assets.string() +
                             " - list every asset's origin and licence there");
            return false;
        }
        std::vector<std::string> listed = ParseProvenanceList(listText);
        for (std::string& path : listed) path = Lower(path);
        std::sort(listed.begin(), listed.end());

        const std::string root = assets.generic_string();
        for (const CookSource& source : toCook) {
            const std::string key = RelativeKey(source.path, root);
            if (!std::binary_search(listed.begin(), listed.end(), key))
                Fail(result, "'" + key + "' is not in " + kProvenanceName +
                                 " - add its origin and licence before it can ship");
        }
        if (!result.errors.empty()) return false;
    }

    if (!PrepareOutput(out, result.errors, kGameMarker)) return false;

    // ── Cooked assets ──────────────────────────────────────────────────────
    if (!CookSources(toCook, (out / "assets").string().c_str(), &cooked))
        Fail(result, "cooking failed (" + std::to_string(cooked.failed) + " failed) - see the log above");
    result.cookedAssets = cooked.cooked;

    const std::string manifest = ManifestText(sources, references, assets, options.allAssets, result.skippedAssets);
    if (!WriteFileAtomic((out / kManifestName).string().c_str(), manifest.data(), manifest.size()))
        Fail(result, "could not write " + std::string(kManifestName));

    // ── Scenes and project settings ────────────────────────────────────────
    for (const fs::path& scene : scenes)
        if (CopyOne(scene, out / fs::relative(scene, assets), result.errors)) ++result.scenes;
    CopyOne(game / "project.noxproject", out / "project.noxproject", result.errors);

    // ── Binaries ───────────────────────────────────────────────────────────
    for (const auto& entry : fs::directory_iterator(bin, error)) {
        if (!entry.is_regular_file(error)) continue;
        const std::string name = entry.path().filename().string();
        if (!IsPackagedBinary(name, options)) continue;
        if (CopyOne(entry.path(), out / name, result.errors)) ++result.binaries;
    }
    if (!fs::exists(out / "game.dll")) Fail(result, "game.dll not found in " + bin.string());

    if (result.errors.empty())
        Log::Info("[package] {}: {} binaries, {} assets cooked ({} source files not referenced, skipped), {} scenes",
                  out.string(), result.binaries, result.cookedAssets, result.skippedAssets, result.scenes);
    return result.errors.empty();
}

// ── Engine package ─────────────────────────────────────────────────────────

bool IsEngineBinary(const std::string& fileName) {
    const std::string name = Lower(fileName);
    if (name == "editor.exe" || name == kRuntimeExe || name == "engine.cooker.exe") return true;
    if (EndsWith(name, ".hlsl") || EndsWith(name, ".ttf")) return true;
    if (StartsWith(name, "license-") && EndsWith(name, ".txt")) return true;
    if (!EndsWith(name, ".dll")) return false; // no tests, .pdb / .lib / .ilk, imgui.ini, crash dumps
    if (name.rfind("game", 0) == 0 && name != "game.dll") return false; // hot-reload temp copies
    return true; // every engine module (scripting and debug draw too), game.dll, third-party DLLs
}

bool PackageEngine(const char* gameDir, const char* binDir, const char* outDir, EnginePackageResult* outResult) {
    EnginePackageResult  local;
    EnginePackageResult& result = outResult ? *outResult : local;
    result                      = {};

    if (!gameDir || !binDir || !outDir) {
        Fail(result.errors, "missing argument");
        return false;
    }
    const fs::path game = fs::absolute(gameDir);
    const fs::path bin  = fs::absolute(binDir);
    const fs::path out  = fs::absolute(outDir);

    // ── Inputs: checked before anything is written ─────────────────────────
    std::error_code error;
    if (!fs::is_regular_file(game / "project.noxproject", error))
        Fail(result.errors, "no project.noxproject in " + game.string());
    if (!fs::is_directory(game / "assets", error)) Fail(result.errors, "no assets folder in " + game.string());
    for (const char* required : {"editor.exe", kRuntimeExe, "engine.cooker.exe", "game.dll"})
        if (!fs::is_regular_file(bin / required, error))
            Fail(result.errors, std::string(required) + " not found in " + bin.string() + " - build the editor first");
    if (!fs::is_directory(bin / "resources", error))
        Fail(result.errors, "no resources folder in " + bin.string() + " - build the editor first");
    if (!result.errors.empty()) return false;

    if (!PrepareOutput(out, result.errors, kEngineMarker)) return false;

    // ── Executables, DLLs, shaders, fonts, licences ────────────────────────
    for (const auto& entry : fs::directory_iterator(bin, error)) {
        if (!entry.is_regular_file(error)) continue;
        const std::string name = entry.path().filename().string();
        if (!IsEngineBinary(name)) continue;
        if (CopyOne(entry.path(), out / name, result.errors)) ++result.binaries;
    }

    // ── Editor resources, the cooked-asset folder, the project ─────────────
    CopyTree(bin / "resources", out / "resources", result.errors);
    fs::create_directories(out / "assets", error); // the editor cooks into it on its first start
    if (error) Fail(result.errors, "could not create " + (out / "assets").string());

    // The project: settings, sources, .meta files, scenes, ASSETS.md. The
    // editor finds it next to editor.exe (EditorPaths), and the package's
    // own engine.cooker can package it as a game.
    const fs::path project = out / "project";
    if (CopyOne(game / "project.noxproject", project / "project.noxproject", result.errors)) ++result.projectFiles;
    result.projectFiles += CopyTree(game / "assets", project / "assets", result.errors);

    if (result.errors.empty())
        Log::Info("[package] {}: engine package, {} binaries, {} project files", out.string(), result.binaries,
                  result.projectFiles);
    return result.errors.empty();
}