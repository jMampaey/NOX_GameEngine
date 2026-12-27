#include <doctest/doctest.h>
#include "package.hpp"
#include "cooker.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// ── Packaging (Phase 22, Step 4) ───────────────────────────────────────────
// PackageGame on a scratch game folder and a fake build folder: what goes in,
// what stays out, the scene check, only referenced assets are cooked, a
// missing reference fails, and the rule that it never deletes a folder it
// didn't create. Everything happens in a scratch folder.

namespace fs = std::filesystem;

namespace {

struct ScratchDir {
    fs::path root;
    explicit ScratchDir(const char* name) : root(fs::absolute(name)) {
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root, error);
    }
    ~ScratchDir() {
        std::error_code error;
        fs::remove_all(root, error);
    }
};

bool WriteText(const fs::path& path, const std::string& text) {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    FILE* f = nullptr;
    if (fopen_s(&f, path.string().c_str(), "wb") != 0 || !f) return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    return ok;
}

std::string ReadText(const fs::path& path) {
    std::ifstream      file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

uint32_t CountFiles(const fs::path& dir, const char* extension) {
    uint32_t        count = 0;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(dir, error))
        if (entry.path().extension() == extension) ++count;
    return count;
}

// Fixed UUIDs, so scenes can reference the materials
constexpr const char* kRed     = "a1a1a1a1-1111-4111-8111-111111111111"; // used by arena.noxscene
constexpr const char* kBlue    = "b2b2b2b2-2222-4222-8222-222222222222"; // used by nothing
constexpr const char* kMissing = "c3c3c3c3-3333-4333-8333-333333333333"; // no such asset
constexpr const char* kEntity  = "e4e4e4e4-4444-4444-8444-444444444444";

constexpr const char* kSceneV4 = R"({"format": "noxscene", "version": 4, "entities": []})";

// The provenance list: both materials, with an origin and a licence
constexpr const char* kProvenance = "# Assets\n\n"
                                    "| Path | Origin | Licence |\n"
                                    "|---|---|---|\n"
                                    "| `materials/red.noxmat` | test | test |\n"
                                    "| `materials/Blue.noxmat` | test (case doesn't matter) | test |\n";

std::string MaterialMeta(const char* uuid) {
    return std::string(R"({"uuid": ")") + uuid + R"(", "type": "material", "metaVersion": 1})";
}

// A scene with one entity whose nox.Material points at `material`
std::string SceneUsing(const char* material) {
    return std::string(R"({"format": "noxscene", "version": 4, "entities": [{"uuid": ")") + kEntity +
           R"(", "name": "Wall", "components": {"nox.Material": {"material": ")" + material + R"("}}}]})";
}

// game/ with two material assets (red used by arena, blue by nothing), two
// scenes (one nested) and a project file; bin/ with what a build folder holds
struct Fixture {
    ScratchDir dir;
    fs::path   game, bin, out;

    explicit Fixture(const char* name) : dir(name) {
        game = dir.root / "game";
        bin  = dir.root / "bin";
        out  = dir.root / "package";

        REQUIRE(WriteText(game / "assets/materials/red.noxmat", WriteMaterialSource({INVALID_ASSET, 0xFF0000FF})));
        REQUIRE(WriteText(game / "assets/materials/red.noxmat.meta", MaterialMeta(kRed)));
        REQUIRE(WriteText(game / "assets/materials/blue.noxmat", WriteMaterialSource({INVALID_ASSET, 0x0000FFFF})));
        REQUIRE(WriteText(game / "assets/materials/blue.noxmat.meta", MaterialMeta(kBlue)));
        REQUIRE(WriteText(game / "assets/ASSETS.md", kProvenance));
        REQUIRE(WriteText(game / "assets/scenes/default.noxscene", kSceneV4));
        REQUIRE(WriteText(game / "assets/scenes/levels/arena.noxscene", SceneUsing(kRed)));
        REQUIRE(WriteText(game / "project.noxproject", R"({"format": "noxsettings", "version": 1})"));

        for (const char* file : {"nox_game.exe", "editor.exe", "engine.cooker.exe", "engine.platform.dll",
                                 "engine.renderer.dll", "engine.scene.dll", "engine.physics.dll", "engine.audio.dll",
                                 "engine.scripting.dll", "engine.debugdraw.dll", "game.dll", "game_17.dll",
                                 "Jolt.dll", "mesh_shader.hlsl", "JetBrainsMono-Regular.ttf",
                                 "LICENSE-JetBrainsMono.txt", "LICENSE-Nox.txt", "LICENSE-ThirdPartyNotices.txt", "game.pdb",
                                 "nox_game.pdb", "game.lib", "notes.txt"})
            REQUIRE(WriteText(bin / file, "x"));
    }

    bool Package(const PackageOptions& options = {}, PackageResult* result = nullptr) const {
        return PackageGame(game.string().c_str(), bin.string().c_str(), out.string().c_str(), options, result);
    }
};

} // namespace

TEST_SUITE("Packaging") {

    TEST_CASE("Which build outputs are packaged") {
        const PackageOptions plain;
        for (const char* yes : {"nox_game.exe", "NOX_GAME.EXE", "game.dll", "engine.renderer.dll", "Jolt.dll",
                                "mesh_shader.hlsl", "JetBrainsMono-Regular.ttf", "LICENSE-JetBrainsMono.txt",
                                "LICENSE-Nox.txt", "LICENSE-ThirdPartyNotices.txt"}) {
            CAPTURE(yes);
            CHECK(IsPackagedBinary(yes, plain));
        }
        for (const char* no : {"editor.exe", "engine.cooker.exe", "engine.tests.exe", "engine.scripting.dll",
                               "engine.debugdraw.dll", "game_17.dll", "game.pdb", "game.lib", "game.ilk",
                               "imgui.ini", "notes.txt", "license.md"}) {
            CAPTURE(no);
            CHECK_FALSE(IsPackagedBinary(no, plain));
        }

        PackageOptions withDebugDraw;
        withDebugDraw.includeDebugDraw = true;
        CHECK(IsPackagedBinary("engine.debugdraw.dll", withDebugDraw));
    }

    TEST_CASE("Which scenes can be packaged") {
        std::string why;
        CHECK(IsPackagableScene(kSceneV4, &why));
        CHECK(IsPackagableScene(R"({"format": "noxscene", "version": 3, "entities": []})", &why));

        CHECK_FALSE(IsPackagableScene(R"({"format": "noxscene", "version": 2, "materials": [], "entities": []})", &why));
        CHECK(why.find("editor") != std::string::npos); // says how to fix it
        CHECK_FALSE(IsPackagableScene(R"({"format": "noxscene", "version": 4, "materials": []})", &why));
        CHECK_FALSE(IsPackagableScene(R"({"format": "noxscene", "version": 99})", &why));
        CHECK_FALSE(IsPackagableScene(R"({"format": "noxsettings", "version": 1})", &why));
        CHECK_FALSE(IsPackagableScene(R"({"format": "noxscene"})", &why));
        CHECK_FALSE(IsPackagableScene("{ broken", &why));
    }

    TEST_CASE("A package holds the runtime, the referenced assets, the scenes and the project file") {
        Fixture f("package_contents");
        PackageResult result;
        REQUIRE(f.Package({}, &result));
        CHECK(result.errors.empty());

        CHECK(fs::exists(f.out / ".noxpackage"));
        CHECK(fs::exists(f.out / "project.noxproject"));
        CHECK(fs::exists(f.out / "scenes/default.noxscene"));
        CHECK(fs::exists(f.out / "scenes/levels/arena.noxscene")); // same relative path
        CHECK(result.scenes == 2);

        // Only red is used by a scene: blue stays out
        CHECK(result.cookedAssets == 1);
        CHECK(result.skippedAssets == 1);
        CHECK(fs::exists(f.out / "assets" / (std::string(kRed) + ".noxmtl")));
        CHECK_FALSE(fs::exists(f.out / "assets" / (std::string(kBlue) + ".noxmtl")));
        CHECK(CountFiles(f.out / "assets", ".noxmtl") == 1);
        CHECK_FALSE(fs::exists(f.out / "materials")); // no source assets
        CHECK(CountFiles(f.out, ".meta") == 0);

        // The manifest says what went in and why
        const std::string manifest = ReadText(f.out / "manifest.txt");
        CHECK(manifest.find("materials/red.noxmat") != std::string::npos);
        CHECK(manifest.find("arena.noxscene") != std::string::npos);
        CHECK(manifest.find("blue.noxmat") == std::string::npos);

        for (const char* file : {"nox_game.exe", "engine.platform.dll", "engine.renderer.dll", "engine.scene.dll",
                                 "engine.physics.dll", "engine.audio.dll", "game.dll", "Jolt.dll", "mesh_shader.hlsl",
                                 "JetBrainsMono-Regular.ttf", "LICENSE-JetBrainsMono.txt", "LICENSE-Nox.txt",
                                 "LICENSE-ThirdPartyNotices.txt"}) {
            CAPTURE(file);
            CHECK(fs::exists(f.out / file)); // Nox's licence and the third-party notices ship too
        }
        for (const char* file : {"editor.exe", "engine.cooker.exe", "engine.scripting.dll", "engine.debugdraw.dll",
                                 "game_17.dll", "game.pdb", "game.lib", "notes.txt"}) {
            CAPTURE(file);
            CHECK_FALSE(fs::exists(f.out / file));
        }
        CHECK(result.binaries == 13);
    }

    TEST_CASE("--all-assets cooks every asset, referenced or not") {
        Fixture        f("package_all_assets");
        PackageOptions options;
        options.allAssets = true;
        PackageResult result;
        REQUIRE(f.Package(options, &result));
        CHECK(result.cookedAssets == 2);
        CHECK(result.skippedAssets == 0);
        CHECK(CountFiles(f.out / "assets", ".noxmtl") == 2);
    }

    TEST_CASE("A scene that references a missing asset fails the package before anything is written") {
        Fixture f("package_missing_asset");
        REQUIRE(WriteText(f.game / "assets/scenes/levels/arena.noxscene", SceneUsing(kMissing)));

        PackageResult result;
        CHECK_FALSE(f.Package({}, &result));
        REQUIRE(result.errors.size() == 1);
        const std::string& error = result.errors[0];
        CHECK(error.find("arena.noxscene") != std::string::npos);
        CHECK(error.find("'Wall'") != std::string::npos);
        CHECK(error.find(kMissing) != std::string::npos);
        CHECK_FALSE(fs::exists(f.out));
    }

    TEST_CASE("A missing asset is fine with --all-assets: nothing is checked") {
        Fixture f("package_missing_all");
        REQUIRE(WriteText(f.game / "assets/scenes/levels/arena.noxscene", SceneUsing(kMissing)));
        PackageOptions options;
        options.allAssets = true;
        CHECK(f.Package(options));
    }

    TEST_CASE("The provenance list: the first backticked path of each table row") {
        const auto paths = ParseProvenanceList("# Assets\r\n"
                                               "Some text with `code` that is not a row.\r\n"
                                               "| Path | Origin |\r\n"
                                               "|---|---|\r\n"
                                               "| `models/Lantern.glb` | Khronos, `CC0` |\r\n"
                                               "  | `textures\\grid.png` | project |\n"
                                               "| `` | empty path |\n");
        REQUIRE(paths.size() == 2);
        CHECK(paths[0] == "models/Lantern.glb");
        CHECK(paths[1] == "textures/grid.png");
    }

    TEST_CASE("An asset that would ship without a provenance entry fails the package") {
        Fixture f("package_unlisted");
        REQUIRE(WriteText(f.game / "assets/ASSETS.md", "| Path |\n|---|\n| `materials/blue.noxmat` |\n"));

        PackageResult result;
        CHECK_FALSE(f.Package({}, &result));
        REQUIRE(result.errors.size() == 1);
        CHECK(result.errors[0].find("materials/red.noxmat") != std::string::npos);
        CHECK(result.errors[0].find("ASSETS.md") != std::string::npos);
        CHECK_FALSE(fs::exists(f.out));
    }

    TEST_CASE("An unlisted asset that doesn't ship is fine") {
        Fixture f("package_unlisted_unused");
        REQUIRE(WriteText(f.game / "assets/ASSETS.md", "| Path |\n|---|\n| `materials/red.noxmat` |\n"));
        CHECK(f.Package()); // blue isn't referenced, so it needs no entry
    }

    TEST_CASE("No provenance list fails the package") {
        Fixture         f("package_no_list");
        std::error_code error;
        fs::remove(f.game / "assets/ASSETS.md", error);
        PackageResult result;
        CHECK_FALSE(f.Package({}, &result));
        REQUIRE(result.errors.size() == 1);
        CHECK(result.errors[0].find("ASSETS.md") != std::string::npos);
    }

    TEST_CASE("--debug-draw adds engine.debugdraw.dll") {
        Fixture        f("package_debug_draw");
        PackageOptions options;
        options.includeDebugDraw = true;
        REQUIRE(f.Package(options));
        CHECK(fs::exists(f.out / "engine.debugdraw.dll"));
    }

    TEST_CASE("Packaging again replaces the previous package") {
        Fixture f("package_again");
        REQUIRE(f.Package());
        REQUIRE(WriteText(f.out / "stale.txt", "left over"));
        REQUIRE(f.Package());
        CHECK_FALSE(fs::exists(f.out / "stale.txt"));
        CHECK(fs::exists(f.out / "nox_game.exe"));
    }

    TEST_CASE("A non-empty folder that isn't a package is never deleted") {
        Fixture f("package_refuses_folder");
        REQUIRE(WriteText(f.out / "my_notes.txt", "important"));

        PackageResult result;
        CHECK_FALSE(f.Package({}, &result));
        CHECK_FALSE(result.errors.empty());
        CHECK(fs::exists(f.out / "my_notes.txt"));
        CHECK_FALSE(fs::exists(f.out / "nox_game.exe"));
    }

    TEST_CASE("An old scene fails the package before anything is written") {
        Fixture f("package_old_scene");
        REQUIRE(WriteText(f.game / "assets/scenes/old.noxscene",
                          R"({"format": "noxscene", "version": 2, "materials": [], "entities": []})"));

        PackageResult result;
        CHECK_FALSE(f.Package({}, &result));
        REQUIRE(result.errors.size() == 1);
        CHECK(result.errors[0].find("old.noxscene") != std::string::npos);
        CHECK_FALSE(fs::exists(f.out));
    }

    TEST_CASE("Missing inputs fail cleanly") {
        Fixture f("package_missing");

        std::error_code error;
        fs::remove(f.bin / "nox_game.exe", error);
        PackageResult result;
        CHECK_FALSE(f.Package({}, &result));
        CHECK(result.errors[0].find("nox_game.exe") != std::string::npos);

        REQUIRE(WriteText(f.bin / "nox_game.exe", "x"));
        fs::remove(f.game / "project.noxproject", error);
        CHECK_FALSE(f.Package({}, &result));
        CHECK(result.errors[0].find("project.noxproject") != std::string::npos);

        CHECK_FALSE(PackageGame(nullptr, nullptr, nullptr, {}, &result));
    }

    // ── Engine package ────────────────────────────────────────────────────

    TEST_CASE("Which build outputs are in an engine package") {
        for (const char* yes : {"editor.exe", "nox_game.exe", "engine.cooker.exe", "EDITOR.EXE", "game.dll",
                                "engine.scripting.dll", "engine.debugdraw.dll", "engine.renderer.dll", "Jolt.dll",
                                "mesh_shader.hlsl", "JetBrainsMono-Regular.ttf", "LICENSE-Nox.txt"}) {
            CAPTURE(yes);
            CHECK(IsEngineBinary(yes));
        }
        for (const char* no : {"engine.tests.exe", "engine.soak.exe", "engine.asan.exe", "game_17.dll", "game.pdb",
                               "editor.pdb", "game.lib", "game.ilk", "imgui.ini", "notes.txt", "crash.dmp"}) {
            CAPTURE(no);
            CHECK_FALSE(IsEngineBinary(no));
        }
    }

    TEST_CASE("An engine package holds the editor, the runtime, the cooker, resources and the project") {
        Fixture f("package_engine");
        REQUIRE(WriteText(f.bin / "engine.tests.exe", "x"));
        REQUIRE(WriteText(f.bin / "resources/fonts/lucide.ttf", "x"));
        REQUIRE(WriteText(f.bin / "assets/stale.noxmtl", "cooked by the build - not packaged"));

        EnginePackageResult result;
        REQUIRE(PackageEngine(f.game.string().c_str(), f.bin.string().c_str(), f.out.string().c_str(), &result));
        CHECK(result.errors.empty());
        CHECK(fs::exists(f.out / ".noxpackage"));

        for (const char* file : {"editor.exe", "nox_game.exe", "engine.cooker.exe", "engine.scripting.dll",
                                 "engine.debugdraw.dll", "game.dll", "Jolt.dll", "mesh_shader.hlsl",
                                 "JetBrainsMono-Regular.ttf", "LICENSE-JetBrainsMono.txt", "LICENSE-Nox.txt",
                                 "resources/fonts/lucide.ttf"}) {
            CAPTURE(file);
            CHECK(fs::exists(f.out / file));
        }
        for (const char* file : {"engine.tests.exe", "game_17.dll", "game.pdb", "game.lib", "notes.txt",
                                 "assets/stale.noxmtl"}) {
            CAPTURE(file);
            CHECK_FALSE(fs::exists(f.out / file));
        }
        CHECK(fs::is_directory(f.out / "assets")); // empty: the editor cooks into it

        // The project, sources and .meta files included: the editor edits it
        CHECK(fs::exists(f.out / "project/project.noxproject"));
        CHECK(fs::exists(f.out / "project/assets/ASSETS.md"));
        CHECK(fs::exists(f.out / "project/assets/materials/red.noxmat"));
        CHECK(fs::exists(f.out / "project/assets/materials/red.noxmat.meta"));
        CHECK(fs::exists(f.out / "project/assets/scenes/levels/arena.noxscene"));
        CHECK(result.projectFiles >= 7);
    }

    TEST_CASE("Editor and game plugins are never packaged") {
        // Where private plugins are loaded from: bin/plugins and bin/game_plugins
        Fixture f("package_no_plugins");
        REQUIRE(WriteText(f.bin / "resources/fonts/lucide.ttf", "x"));
        REQUIRE(WriteText(f.bin / "plugins/private_plugin.dll", "x"));
        REQUIRE(WriteText(f.bin / "game_plugins/private_game_plugin.dll", "x"));

        const fs::path engineOut = f.dir.root / "engine_package";
        REQUIRE(PackageEngine(f.game.string().c_str(), f.bin.string().c_str(), engineOut.string().c_str()));
        REQUIRE(f.Package());
        for (const fs::path& package : {f.out, engineOut}) {
            CAPTURE(package.string());
            CHECK_FALSE(fs::exists(package / "plugins"));
            CHECK_FALSE(fs::exists(package / "private_plugin.dll"));
            CHECK_FALSE(fs::exists(package / "game_plugins"));
            CHECK_FALSE(fs::exists(package / "private_game_plugin.dll"));
        }
    }

    TEST_CASE("The engine package's own cooker can package the project as a game") {
        Fixture f("package_engine_then_game");
        REQUIRE(WriteText(f.bin / "resources/fonts/lucide.ttf", "x"));
        REQUIRE(PackageEngine(f.game.string().c_str(), f.bin.string().c_str(), f.out.string().c_str()));

        const fs::path gameOut = f.dir.root / "game_from_engine";
        PackageResult  result;
        REQUIRE(PackageGame((f.out / "project").string().c_str(), f.out.string().c_str(), gameOut.string().c_str(),
                            {}, &result));
        CHECK(result.cookedAssets == 1);
        CHECK(fs::exists(gameOut / "nox_game.exe"));
        CHECK_FALSE(fs::exists(gameOut / "editor.exe"));
    }

    TEST_CASE("An engine package needs a built editor") {
        Fixture         f("package_engine_missing");
        std::error_code error;
        fs::remove(f.bin / "editor.exe", error);

        EnginePackageResult result;
        CHECK_FALSE(PackageEngine(f.game.string().c_str(), f.bin.string().c_str(), f.out.string().c_str(), &result));
        REQUIRE_FALSE(result.errors.empty());
        bool namesEditor = false, namesResources = false;
        for (const std::string& e : result.errors) {
            namesEditor    = namesEditor || e.find("editor.exe") != std::string::npos;
            namesResources = namesResources || e.find("resources") != std::string::npos;
        }
        CHECK(namesEditor);
        CHECK(namesResources); // the fixture has no resources/ either
        CHECK_FALSE(fs::exists(f.out));
    }

    TEST_CASE("An engine package never deletes a folder it didn't create") {
        Fixture f("package_engine_refuses");
        REQUIRE(WriteText(f.bin / "resources/fonts/lucide.ttf", "x"));
        REQUIRE(WriteText(f.out / "my_notes.txt", "important"));
        CHECK_FALSE(PackageEngine(f.game.string().c_str(), f.bin.string().c_str(), f.out.string().c_str()));
        CHECK(fs::exists(f.out / "my_notes.txt"));
    }
}