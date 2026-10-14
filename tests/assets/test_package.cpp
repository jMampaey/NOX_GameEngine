#include <doctest/doctest.h>
#include "package.hpp"
#include "cooker.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

// ── Packaging (Phase 22, Step 4) ───────────────────────────────────────────
// PackageGame on a scratch game folder and a fake build folder: what goes in,
// what stays out, the scene check, and the rule that it never deletes a
// folder it didn't create. Everything happens in a scratch folder.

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

uint32_t CountFiles(const fs::path& dir, const char* extension) {
    uint32_t        count = 0;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(dir, error))
        if (entry.path().extension() == extension) ++count;
    return count;
}

constexpr const char* kSceneV4 = R"({"format": "noxscene", "version": 4, "entities": []})";

// game/ with one material asset, two scenes (one nested) and a project file;
// bin/ with what a build folder holds
struct Fixture {
    ScratchDir dir;
    fs::path   game, bin, out;

    explicit Fixture(const char* name) : dir(name) {
        game = dir.root / "game";
        bin  = dir.root / "bin";
        out  = dir.root / "package";

        REQUIRE(WriteText(game / "assets/materials/red.noxmat", WriteMaterialSource({INVALID_ASSET, 0xFF0000FF})));
        REQUIRE(WriteText(game / "assets/scenes/default.noxscene", kSceneV4));
        REQUIRE(WriteText(game / "assets/scenes/levels/arena.noxscene", kSceneV4));
        REQUIRE(WriteText(game / "project.noxproject", R"({"format": "noxsettings", "version": 1})"));

        for (const char* file : {"nox_game.exe", "editor.exe", "engine.cooker.exe", "engine.platform.dll",
                                 "engine.renderer.dll", "engine.scene.dll", "engine.physics.dll", "engine.audio.dll",
                                 "engine.scripting.dll", "engine.debugdraw.dll", "game.dll", "game_17.dll",
                                 "Jolt.dll", "mesh_shader.hlsl", "JetBrainsMono-Regular.ttf",
                                 "LICENSE-JetBrainsMono.txt", "game.pdb", "nox_game.pdb", "game.lib", "notes.txt"})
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
                                "mesh_shader.hlsl", "JetBrainsMono-Regular.ttf", "LICENSE-JetBrainsMono.txt"}) {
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

    TEST_CASE("A package holds the runtime, the cooked assets, the scenes and the project file") {
        Fixture f("package_contents");
        PackageResult result;
        REQUIRE(f.Package({}, &result));
        CHECK(result.errors.empty());

        CHECK(fs::exists(f.out / ".noxpackage"));
        CHECK(fs::exists(f.out / "project.noxproject"));
        CHECK(fs::exists(f.out / "scenes/default.noxscene"));
        CHECK(fs::exists(f.out / "scenes/levels/arena.noxscene")); // same relative path
        CHECK(result.scenes == 2);

        CHECK(result.cookedAssets == 1);
        CHECK(CountFiles(f.out / "assets", ".noxmtl") == 1);
        CHECK_FALSE(fs::exists(f.out / "materials")); // no source assets
        CHECK(CountFiles(f.out, ".meta") == 0);

        for (const char* file : {"nox_game.exe", "engine.platform.dll", "engine.renderer.dll", "engine.scene.dll",
                                 "engine.physics.dll", "engine.audio.dll", "game.dll", "Jolt.dll", "mesh_shader.hlsl",
                                 "JetBrainsMono-Regular.ttf", "LICENSE-JetBrainsMono.txt"}) {
            CAPTURE(file);
            CHECK(fs::exists(f.out / file));
        }
        for (const char* file : {"editor.exe", "engine.cooker.exe", "engine.scripting.dll", "engine.debugdraw.dll",
                                 "game_17.dll", "game.pdb", "game.lib", "notes.txt"}) {
            CAPTURE(file);
            CHECK_FALSE(fs::exists(f.out / file));
        }
        CHECK(result.binaries == 11);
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
}