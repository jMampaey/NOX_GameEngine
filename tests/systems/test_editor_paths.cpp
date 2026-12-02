#include <doctest/doctest.h>
#include "editor_paths.hpp"

#include <initializer_list>
#include <string>
#include <vector>

// -- EditorPaths -----------------------------------------------------------------
// Where the editor finds its project: --project, a project next to editor.exe
// (an engine package), or the build's defaults (the repository's game/).

namespace {
    const EditorPaths::Defaults kRepo{"C:/nox/game", "C:/nox"};

    bool NoProject(const std::string&) { return false; }
    bool PackagedProject(const std::string& dir) { return dir == "D:/NoxEngine/project"; }

    EditorPaths Resolve(const std::vector<std::string>& args, const std::string& exeDir,
                        bool (*hasProject)(const std::string&)) {
        EditorPaths paths;
        std::string error;
        REQUIRE(EditorPaths::Resolve(args, exeDir, kRepo, hasProject, &paths, &error));
        return paths;
    }
}

TEST_SUITE("EditorPaths") {

    TEST_CASE("A normal build uses the repository's game folder, with .nox in the repository root") {
        const EditorPaths p = Resolve({}, "C:/nox/build/Debug/bin/", NoProject);
        CHECK(p.projectDir == "C:/nox/game");
        CHECK(p.assetSourceDir == "C:/nox/game/assets");
        CHECK(p.sceneDir == "C:/nox/game/assets/scenes");
        CHECK(p.projectFile == "C:/nox/game/project.noxproject");
        CHECK(p.stateRoot == "C:/nox"); // where .nox/ always was
        CHECK(p.source == "build default");
    }

    TEST_CASE("An engine package finds the project next to editor.exe") {
        const EditorPaths p = Resolve({}, "D:\\NoxEngine\\", PackagedProject);
        CHECK(p.projectDir == "D:/NoxEngine/project");
        CHECK(p.assetSourceDir == "D:/NoxEngine/project/assets");
        CHECK(p.projectFile == "D:/NoxEngine/project/project.noxproject");
        CHECK(p.stateRoot == "D:/NoxEngine/project"); // never the build machine's repository
        CHECK(p.source == "next to editor.exe");
    }

    TEST_CASE("--project wins over a project next to editor.exe, and backslashes are normalised") {
        const EditorPaths p = Resolve({"--project", "E:\\Games\\MyGame\\"}, "D:/NoxEngine", PackagedProject);
        CHECK(p.projectDir == "E:/Games/MyGame");
        CHECK(p.assetSourceDir == "E:/Games/MyGame/assets");
        CHECK(p.stateRoot == "E:/Games/MyGame");
        CHECK(p.source == "--project");
    }

    TEST_CASE("Other arguments are ignored") {
        const EditorPaths p = Resolve({"--verbose", "--project", "E:/G", "extra"}, "", NoProject);
        CHECK(p.projectDir == "E:/G");
    }

    TEST_CASE("--project without a folder is an error") {
        for (const std::vector<std::string>& args :
             {std::vector<std::string>{"--project"}, std::vector<std::string>{"--project", ""},
              std::vector<std::string>{"--project", "--other"}}) {
            EditorPaths paths;
            std::string error;
            CHECK_FALSE(EditorPaths::Resolve(args, "", kRepo, NoProject, &paths, &error));
            CHECK(error.find("--project") != std::string::npos);
        }
    }

    TEST_CASE("No existence check means no project next to editor.exe") {
        EditorPaths paths;
        REQUIRE(EditorPaths::Resolve({}, "D:/NoxEngine", kRepo, nullptr, &paths));
        CHECK(paths.projectDir == "C:/nox/game");
    }

    TEST_CASE("Current holds what SetCurrent was given") {
        const EditorPaths p = Resolve({}, "D:/NoxEngine", PackagedProject);
        EditorPaths::SetCurrent(p);
        CHECK(EditorPaths::Current().assetSourceDir == "D:/NoxEngine/project/assets");
        EditorPaths::SetCurrent({});
    }
}