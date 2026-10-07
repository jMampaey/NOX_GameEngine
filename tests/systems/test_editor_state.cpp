#include <doctest/doctest.h>
#include "editor_state.hpp"
#include "editor_camera.hpp"

#include <cstring>
#include <string>

// ── Editor state (Phase 21, Step 3) ────────────────────────────────────────
// The camera history slots, the startup scene choice and the file round trip.
// No ImGui, no files.

namespace {

struct Fixture {
    SettingsRegistry settings;
    Fixture() { settings.RegisterAll(); }
};

EditorState::CameraPose Pose(const float x) { return {{x, 1.f, 2.f}, 30.f + x, -10.f}; }

std::string Scene(const int i) { return "C:/nox/game/assets/scenes/level" + std::to_string(i) + ".noxscene"; }

} // namespace

TEST_SUITE("EditorState") {

    TEST_CASE("Both editor state types are registered in the EditorState scope") {
        Fixture f;
        REQUIRE(f.settings.Find("settings.EditorState.Session") != nullptr);
        REQUIRE(f.settings.Find("settings.EditorState.Cameras") != nullptr);
        CHECK(f.settings.Find("settings.EditorState.Cameras")->scope == SettingsScope::EditorState);
        CHECK(f.settings.Find("settings.EditorState.Cameras")->info->fieldCount == 3 * EditorState::kCameraSlots);
        CHECK(f.settings.Get<EditorSessionState>().tileSize == 80.f);
    }

    TEST_CASE("Remember -> find - unknown scenes and empty paths find nothing") {
        Fixture f;
        EditorState::RememberCamera(f.settings, Scene(1), Pose(5.f));
        EditorState::CameraPose pose;
        REQUIRE(EditorState::FindCamera(f.settings, Scene(1), &pose));
        CHECK(pose.position.x == 5.f);
        CHECK(pose.yaw == 35.f);
        CHECK(pose.pitch == -10.f);
        CHECK_FALSE(EditorState::FindCamera(f.settings, Scene(2), &pose));
        CHECK_FALSE(EditorState::FindCamera(f.settings, "", &pose));
    }

    TEST_CASE("Paths compare normalized: case, separators and .. don't matter") {
        Fixture f;
        EditorState::RememberCamera(f.settings, "C:\\Nox\\Game\\scenes\\..\\scenes\\A.noxscene", Pose(1.f));
        CHECK(EditorState::FindCamera(f.settings, "c:/nox/game/scenes/a.noxscene", nullptr));
    }

    TEST_CASE("Remembering again updates in place and moves the scene to the front - the oldest drops out") {
        Fixture f;
        for (int i = 0; i < 10; ++i) EditorState::RememberCamera(f.settings, Scene(i), Pose(float(i)));
        EditorState::RememberCamera(f.settings, Scene(0), Pose(100.f)); // 0 is now the most recent
        EditorState::RememberCamera(f.settings, Scene(10), Pose(10.f)); // 11th scene: 1 (oldest) goes

        EditorState::CameraPose pose;
        REQUIRE(EditorState::FindCamera(f.settings, Scene(0), &pose));
        CHECK(pose.position.x == 100.f);
        CHECK_FALSE(EditorState::FindCamera(f.settings, Scene(1), nullptr));
        for (int i = 2; i <= 10; ++i) {
            CAPTURE(i);
            REQUIRE(EditorState::FindCamera(f.settings, Scene(i), &pose));
            CHECK(pose.position.x == float(i));
        }
    }

    TEST_CASE("A path too long to store is ignored") {
        Fixture f;
        const std::string longPath = "C:/" + std::string(300, 'x') + ".noxscene";
        EditorState::RememberCamera(f.settings, longPath, Pose(1.f));
        CHECK_FALSE(EditorState::FindCamera(f.settings, longPath, nullptr));
        EditorState::SetLastScene(f.settings, longPath);
        CHECK(std::string(f.settings.Get<EditorSessionState>().lastScene).empty());
    }

    TEST_CASE("Camera pose to and from EditorCamera") {
        EditorCamera camera;
        EditorState::Apply(Pose(3.f), camera);
        CHECK(camera.position.x == 3.f);
        CHECK(camera.yaw == 33.f);
        const EditorState::CameraPose back = EditorState::PoseOf(camera);
        CHECK(back.pitch == -10.f);
    }

    TEST_CASE("Startup scene: the last one if it exists, else the fallback, else none") {
        Fixture f;
        EditorState::SetLastScene(f.settings, Scene(4));
        const std::string last     = EditorState::NormalizePath(Scene(4));
        const std::string fallback = "default.noxscene";

        CHECK(EditorState::StartupScene(f.settings, fallback, [](const std::string&) { return true; }) == last);
        CHECK(EditorState::StartupScene(f.settings, fallback,
                                        [&](const std::string& p) { return p == fallback; }) == fallback);
        CHECK(EditorState::StartupScene(f.settings, fallback, [](const std::string&) { return false; }).empty());

        EditorState::SetLastScene(f.settings, "");
        CHECK(EditorState::StartupScene(f.settings, fallback, [](const std::string&) { return true; }) == fallback);
    }

    TEST_CASE("Round trip through the file keeps every slot, the session and the order") {
        Fixture f;
        for (int i = 0; i < 4; ++i) EditorState::RememberCamera(f.settings, Scene(i), Pose(float(i)));
        EditorState::SetLastScene(f.settings, Scene(3));
        EditorState::SetContentFolder(f.settings, "materials/stone");
        f.settings.Get<EditorSessionState>().tileSize = 120.f;
        const std::string text = SettingsFile::SaveToString(f.settings, SettingsScope::EditorState);

        Fixture g;
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), g.settings, SettingsScope::EditorState)
                  .warnings == 0);
        CHECK(std::string(g.settings.Get<EditorSessionState>().contentFolder) == "materials/stone");
        CHECK(g.settings.Get<EditorSessionState>().tileSize == 120.f);
        EditorState::CameraPose pose;
        REQUIRE(EditorState::FindCamera(g.settings, Scene(2), &pose));
        CHECK(pose.position.x == 2.f);
        CHECK(SettingsFile::SaveToString(g.settings, SettingsScope::EditorState) == text);
    }
}