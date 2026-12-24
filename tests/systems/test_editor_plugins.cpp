#include <doctest/doctest.h>
#include "editor_play_controls.hpp"
#include "editor_plugins.hpp"
#include "module_loader.hpp"
#include "scene_manager.hpp"
#include "support/test_paths.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// ── Editor plugins ─────────────────────────────────────────────────────────
// Loading real DLLs (tests/plugins/test_plugin.cpp, built into
// bin/test_plugins) from a scratch folder, and the play controls plugins get,
// over a real PlayController with engine.physics.dll.

namespace fs = std::filesystem;

namespace {

// Counts what a plugin pressed
struct FakeControls final : IPlayControls {
    int plays = 0, pauses = 0, steps = 0, stops = 0;

    void Play() override { ++plays; }
    void Pause() override { ++pauses; }
    void Step() override { ++steps; }
    void Stop() override { ++stops; }
    [[nodiscard]] EditorPlayState State() const override { return EditorPlayState::Editing; }
};

// A plugins folder of its own for each test
struct PluginFolder {
    fs::path path;

    explicit PluginFolder(const char* name) : path(fs::absolute(name)) {
        std::error_code error;
        fs::remove_all(path, error);
        fs::create_directories(path, error);
    }
    ~PluginFolder() {
        std::error_code error;
        fs::remove_all(path, error);
    }

    // Copies one of the built test plugins into the folder
    void Add(const char* plugin, const char* as) const {
        std::error_code error;
        fs::copy_file(fs::path(TestPaths::ExeDir()) / "test_plugins" / plugin, path / as, error);
        REQUIRE(error.value() == 0);
    }
    void AddText(const char* file, const char* text) const { std::ofstream(path / file) << text; }
};

// A PlayController with an empty scene
struct PlayWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;
    SceneManager           scene;
    MaterialRegistry       materials;
    MeshRegistry           meshes;
    TextureRegistry        textures;
    PlayController         play;
    EditorPlayControls     controls{play};

    PlayWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));
        play.Init(&scene, physics, &materials, &meshes, &textures);
    }
    ~PlayWorld() {
        if (!physics) return;
        play.Stop();
        physics->Shutdown();
        module.Destroy(physics);
    }
};

} // namespace

TEST_SUITE("EditorPlugins") {

    TEST_CASE("Without a plugins folder nothing loads and nothing is reported") {
        FakeControls  controls;
        EditorPlugins plugins;
        CHECK(plugins.Load(fs::absolute("no_such_plugins_folder").string(), controls).empty());
        CHECK(plugins.Count() == 0);
        plugins.Update();
        plugins.Shutdown();
    }

    TEST_CASE("A plugin starts, updates every frame, stops once and is unloaded") {
        PluginFolder folder("plugins_good");
        folder.Add("good.dll", "good.dll");

        FakeControls  controls;
        EditorPlugins plugins;
        CHECK(plugins.Load(folder.path.string(), controls).empty());
        CHECK(plugins.Count() == 1);
        CHECK(controls.plays == 1); // pressed in Start

        plugins.Update();
        plugins.Update();
        CHECK(controls.pauses == 2);
        CHECK(controls.stops == 0);

        plugins.Shutdown();
        plugins.Shutdown(); // safe twice
        CHECK(controls.stops == 1);
        CHECK(plugins.Count() == 0);

        // Windows can't delete a loaded DLL, so this proves it was freed
        std::error_code error;
        CHECK(fs::remove(folder.path / "good.dll", error));
    }

    TEST_CASE("Loading again while plugins run does nothing") {
        PluginFolder folder("plugins_twice");
        folder.Add("good.dll", "good.dll");

        FakeControls  controls;
        EditorPlugins plugins;
        plugins.Load(folder.path.string(), controls);
        CHECK(plugins.Load(folder.path.string(), controls).empty());
        CHECK(plugins.Count() == 1);
        CHECK(controls.plays == 1);
    }

    TEST_CASE("The destructor stops the plugins") {
        PluginFolder folder("plugins_destructor");
        folder.Add("good.dll", "good.dll");
        FakeControls controls;
        {
            EditorPlugins plugins;
            plugins.Load(folder.path.string(), controls);
        }
        CHECK(controls.stops == 1);
    }

    TEST_CASE("DLLs that can't be used are reported, unloaded, and don't stop the others") {
        PluginFolder folder("plugins_bad");
        folder.AddText("a_broken.dll", "not a DLL");
        folder.Add("no_factory.dll", "b_no_factory.dll");
        folder.Add("no_version.dll", "c_no_version.dll");
        folder.Add("wrong_version.dll", "d_wrong_version.dll");
        folder.Add("refuses.dll", "e_refuses.dll");
        folder.Add("good.dll", "f_good.DLL");
        folder.AddText("readme.txt", "ignored");

        FakeControls  controls;
        EditorPlugins plugins;
        const std::vector<EditorPlugins::Problem> problems = plugins.Load(folder.path.string(), controls);

        REQUIRE(problems.size() == 5);
        CHECK(problems[0].file == "a_broken.dll");
        CHECK(problems[1].file == "b_no_factory.dll");
        CHECK(problems[2].file == "c_no_version.dll");
        CHECK(problems[3].file == "d_wrong_version.dll");
        CHECK(problems[3].message.find("rebuild") != std::string::npos); // says how to fix it
        CHECK(problems[4].file == "e_refuses.dll");

        CHECK(plugins.Count() == 1); // the last one still started
        CHECK(controls.plays == 1);

        // The refused ones aren't updated or stopped, and their DLLs are free
        plugins.Update();
        CHECK(controls.pauses == 1);
        CHECK(controls.stops == 0);
        std::error_code error;
        for (const EditorPlugins::Problem& problem : problems) {
            CAPTURE(problem.file);
            CHECK(fs::remove(folder.path / problem.file, error));
        }
    }
}

TEST_SUITE("EditorPlayControls") {

    TEST_CASE("Editing: only Play does something") {
        PlayWorld w;
        CHECK(w.controls.State() == EditorPlayState::Editing);
        w.controls.Pause();
        w.controls.Step();
        w.controls.Stop();
        CHECK(w.controls.State() == EditorPlayState::Editing);

        w.controls.Play();
        CHECK(w.controls.State() == EditorPlayState::Playing);
        CHECK(w.play.Current() == PlayController::Mode::Play);
    }

    TEST_CASE("Playing: Play and Step are ignored, Pause pauses, Stop stops") {
        PlayWorld w;
        w.controls.Play();
        w.controls.Play();
        w.controls.Step();
        CHECK(w.controls.State() == EditorPlayState::Playing);

        w.controls.Pause();
        CHECK(w.controls.State() == EditorPlayState::Paused);

        w.controls.Play();
        w.controls.Stop();
        CHECK(w.controls.State() == EditorPlayState::Editing);
    }

    TEST_CASE("Paused: Play resumes, Step stays paused, Stop stops") {
        PlayWorld w;
        w.controls.Play();
        w.controls.Pause();
        w.controls.Pause();
        w.controls.Step();
        w.play.Update(1.f / 60.f, nullptr);
        CHECK(w.controls.State() == EditorPlayState::Paused);

        w.controls.Play();
        CHECK(w.controls.State() == EditorPlayState::Playing);

        w.controls.Pause();
        w.controls.Stop();
        CHECK(w.controls.State() == EditorPlayState::Editing);
    }

    TEST_CASE("A change in the editor itself shows up in State") {
        PlayWorld w;
        REQUIRE(w.play.Play()); // the toolbar
        CHECK(w.controls.State() == EditorPlayState::Playing);
        w.play.Stop();
        CHECK(w.controls.State() == EditorPlayState::Editing);
    }

    TEST_CASE("Play doesn't start while the editor is busy, but Resume always works") {
        PlayWorld w;
        bool      busy = true;
        w.controls.canStartPlaying = [&busy] { return !busy; };
        w.controls.Play();
        CHECK(w.controls.State() == EditorPlayState::Editing);

        busy = false;
        w.controls.Play();
        w.controls.Pause();
        busy = true;
        w.controls.Play();
        CHECK(w.controls.State() == EditorPlayState::Playing);
    }
}