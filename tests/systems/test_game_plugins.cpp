#include <doctest/doctest.h>
#include "editor_plugins.hpp"
#include "game_plugins.hpp"
#include "stats_overlay_switch.hpp"
#include "support/test_paths.hpp"

#include <filesystem>
#include <string>
#include <vector>

// ── Game plugins and the stats overlay switch ──────────────────────────────
// A real plugin DLL (tests/plugins/test_game_plugin.cpp) through GamePlugins,
// and the one value that --stats, F3 and plugins share. Broken DLLs are
// covered by test_editor_plugins.cpp: both use PluginLoader.

namespace fs = std::filesystem;

namespace {

// A game_plugins folder of its own for each test
struct GamePluginFolder {
    fs::path path;

    explicit GamePluginFolder(const char* name) : path(fs::absolute(name)) {
        std::error_code error;
        fs::remove_all(path, error);
        fs::create_directories(path, error);
    }
    ~GamePluginFolder() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    void Add(const char* plugin) const {
        std::error_code error;
        fs::copy_file(fs::path(TestPaths::ExeDir()) / "test_plugins" / plugin, path / plugin, error);
        REQUIRE(error.value() == 0);
    }
};

struct NoControls final : IPlayControls {
    void Play() override {}
    void Pause() override {}
    void Step() override {}
    void Stop() override {}
    [[nodiscard]] EditorPlayState State() const override { return EditorPlayState::Editing; }
};

// One frame of 10 ms, so the overlay has something to forget
FrameStats Frame() {
    FrameStats frame;
    frame.cpuMs = 10.f;
    return frame;
}

} // namespace

TEST_SUITE("GamePlugins") {

    TEST_CASE("A game plugin switches the overlay, stops once and is unloaded") {
        GamePluginFolder folder("game_plugins_good");
        folder.Add("game_good.dll");

        StatsOverlay       overlay;
        StatsOverlaySwitch stats(overlay);
        GamePluginContext  context;
        context.stats = &stats;

        GamePlugins plugins;
        CHECK(plugins.Load(folder.path.string(), context).empty());
        CHECK(plugins.Count() == 1);
        CHECK(stats.IsVisible()); // Start

        plugins.Update();
        CHECK_FALSE(stats.IsVisible());

        // F3 in the game: the plugin sees it on its next update
        stats.UpdateKey(true);
        CHECK(stats.IsVisible());
        plugins.Update();
        CHECK_FALSE(stats.IsVisible());

        plugins.Shutdown();
        CHECK(stats.IsVisible()); // Stop
        CHECK(plugins.Count() == 0);

        // Windows can't delete a loaded DLL, so this proves it was freed
        std::error_code error;
        CHECK(fs::remove(folder.path / "game_good.dll", error));
    }

    TEST_CASE("Editor and game plugins are refused in each other's folder") {
        StatsOverlay       overlay;
        StatsOverlaySwitch stats(overlay);
        GamePluginContext  context;
        context.stats = &stats;

        GamePluginFolder gameFolder("game_plugins_with_editor_plugin");
        gameFolder.Add("good.dll"); // the editor's test plugin
        GamePlugins                      gamePlugins;
        const std::vector<PluginProblem> inGame = gamePlugins.Load(gameFolder.path.string(), context);
        REQUIRE(inGame.size() == 1);
        CHECK(inGame[0].message.find("game plugin") != std::string::npos);
        CHECK(gamePlugins.Count() == 0);

        GamePluginFolder editorFolder("editor_plugins_with_game_plugin");
        editorFolder.Add("game_good.dll");
        NoControls    controls;
        EditorPlugins editorPlugins;
        const auto    inEditor = editorPlugins.Load(editorFolder.path.string(), controls);
        REQUIRE(inEditor.size() == 1);
        CHECK(inEditor[0].message.find("editor plugin") != std::string::npos);
        CHECK(editorPlugins.Count() == 0);
    }

    TEST_CASE("Without a game_plugins folder nothing loads") {
        StatsOverlay       overlay;
        StatsOverlaySwitch stats(overlay);
        GamePluginContext  context;
        context.stats = &stats;
        GamePlugins plugins;
        CHECK(plugins.Load(fs::absolute("no_such_game_plugins").string(), context).empty());
        CHECK(plugins.Count() == 0);
    }
}

TEST_SUITE("StatsOverlaySwitch") {

    TEST_CASE("The key switches once per press, not while it is held") {
        StatsOverlay       overlay;
        StatsOverlaySwitch stats(overlay);
        CHECK_FALSE(stats.IsVisible());

        stats.UpdateKey(true);
        stats.UpdateKey(true);
        stats.UpdateKey(true);
        CHECK(stats.IsVisible());
        stats.UpdateKey(false);
        CHECK(stats.IsVisible());
        stats.UpdateKey(true);
        CHECK_FALSE(stats.IsVisible());
    }

    TEST_CASE("The key and SetVisible change the same value") {
        StatsOverlay       overlay;
        StatsOverlaySwitch stats(overlay);
        stats.SetVisible(true); // --stats, or a plugin
        stats.UpdateKey(true);
        CHECK_FALSE(stats.IsVisible());
        stats.SetVisible(true);
        stats.UpdateKey(true); // still held: no new press
        CHECK(stats.IsVisible());
    }

    TEST_CASE("Turning it on forgets old frames, setting it again doesn't") {
        StatsOverlay       overlay;
        StatsOverlaySwitch stats(overlay);
        stats.SetVisible(true);
        overlay.Push(Frame());
        REQUIRE(overlay.Shown().frames == 1);

        stats.SetVisible(true); // already on
        CHECK(overlay.Shown().frames == 1);

        stats.SetVisible(false);
        stats.SetVisible(true);
        CHECK(overlay.Shown().frames == 0);
    }

    TEST_CASE("The last frame's numbers are there while the overlay is off") {
        StatsOverlay       overlay;
        StatsOverlaySwitch stats(overlay);
        CHECK(stats.LastFrame().frame == 0);

        FrameStats frame = Frame();
        frame.gpuMs      = 4.f;
        frame.physicsMs  = 2.f;
        frame.drawCalls  = 42;
        stats.SetLastFrame(frame);
        CHECK_FALSE(stats.IsVisible());
        CHECK(stats.LastFrame().frame == 1);
        CHECK(stats.LastFrame().frameMs == doctest::Approx(10.f));
        CHECK(stats.LastFrame().gpuMs == doctest::Approx(4.f));
        CHECK(stats.LastFrame().physicsMs == doctest::Approx(2.f));
        CHECK(stats.LastFrame().drawCalls == 42);
        CHECK(overlay.Shown().frames == 0); // measuring doesn't fill the overlay

        stats.SetLastFrame(frame);
        CHECK(stats.LastFrame().frame == 2); // equal numbers are still a new frame
    }
}