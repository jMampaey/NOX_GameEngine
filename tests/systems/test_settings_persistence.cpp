#include <doctest/doctest.h>
#include "support/settings_test_utils.hpp"
#include "user_settings.hpp"
#include "editor_state.hpp"
#include "project_settings.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>

// ── Settings: every type, restart, broken files (Phase 21, Step 6) ─────────
// Generic over every registered settings type and every scope, so a setting
// added later is covered here without a new test.

namespace fs = std::filesystem;

namespace {

struct Registry {
    SettingsRegistry settings;
    Registry() { settings.RegisterAll(); }
};

const SettingsEntry& EntryIn(const SettingsRegistry& registry, const SettingsEntry& like) {
    const SettingsEntry* entry = registry.Find(like.info->name);
    REQUIRE(entry != nullptr);
    return *entry;
}

std::string ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

void WriteText(const fs::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

// A scratch folder that is removed again
struct TempDir {
    fs::path path;
    explicit TempDir(const char* name) : path(fs::temp_directory_path() / name) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

const char* FileName(const SettingsScope scope) {
    switch (scope) {
        case SettingsScope::User:        return "user_settings.json";
        case SettingsScope::Project:     return "project.noxproject";
        case SettingsScope::EditorState: return "editor_state.json";
    }
    return "settings.json";
}

} // namespace

TEST_SUITE("Settings - every registered type") {

    TEST_CASE("Every type in every scope: changed values survive save -> load exactly, and save again is identical") {
        std::mt19937 rng(2121);
        for (int round = 0; round < 20; ++round) {
            Registry source;
            for (uint32_t i = 0; i < source.settings.Count(); ++i)
                SettingsTest::PerturbAll(source.settings.At(i), rng);

            for (const SettingsScope scope : SettingsTest::kScopes) {
                CAPTURE(ToString(scope));
                const std::string text = SettingsFile::SaveToString(source.settings, scope);

                Registry loaded;
                const SettingsLoadResult result =
                    SettingsFile::LoadFromString(text.data(), text.size(), loaded.settings, scope);
                CHECK(result.readable);
                CHECK(result.warnings == 0);

                for (uint32_t i = 0; i < source.settings.Count(); ++i) {
                    const SettingsEntry& entry = source.settings.At(i);
                    if (entry.scope != scope) continue;
                    CAPTURE(entry.info->name);
                    CHECK(SettingsTest::FieldsEqual(*entry.info, entry.value, EntryIn(loaded.settings, entry).value));
                }
                CHECK(SettingsFile::SaveToString(loaded.settings, scope) == text);
            }
        }
    }

    TEST_CASE("Every type's defaults are valid (in range, accepted by Validate)") {
        Registry r;
        for (uint32_t i = 0; i < r.settings.Count(); ++i) {
            const SettingsEntry& entry = r.settings.At(i);
            CAPTURE(entry.info->name);
            CHECK(SettingsTest::IsValid(*entry.info, entry.value));
        }
    }
}

TEST_SUITE("Settings - restart") {

    TEST_CASE("Close and reopen: preferences, project settings and editor state all come back") {
        TempDir dir("nox_settings_restart");

        {   // The first session
            Registry session;
            SettingsRegistry& s = session.settings;
            s.Get<EditorCameraSettings>().moveSpeed       = 12.5f;
            s.Get<EditorCameraSettings>().fastSpeed       = 40.f;
            s.Get<EditorGizmoSettings>().rotateSnap       = 45.f;
            s.Get<EditorOutlineSettings>().color          = {1.f, 0.5f, 0.f, 1.f};
            s.Get<ProjectPhysicsSettings>().gravity       = {0.f, -3.f, 0.f};
            s.Get<ProjectPhysicsSettings>().stepRate      = 120;
            std::snprintf(s.Get<ProjectGeneralSettings>().startupScene, kProjectPathSize, "%s", "scenes/arena.noxscene");
            EditorState::SetLastScene(s, "C:/nox/game/assets/scenes/arena.noxscene");
            EditorState::SetContentFolder(s, "materials/stone");
            s.Get<EditorSessionState>().tileSize = 112.f;
            EditorState::RememberCamera(s, "C:/nox/game/assets/scenes/arena.noxscene", {{1.f, 2.f, 3.f}, 45.f, -20.f});
            EditorState::RememberCamera(s, "C:/nox/game/assets/scenes/default.noxscene", {{0.f, 5.f, 15.f}, 0.f, 0.f});

            for (const SettingsScope scope : SettingsTest::kScopes)
                REQUIRE(SettingsFile::Save((dir.path / FileName(scope)).string().c_str(), s, scope));
        }

        // The next session: a new registry, everything from the files
        Registry next;
        SettingsRegistry& s = next.settings;
        for (const SettingsScope scope : SettingsTest::kScopes) {
            const SettingsLoadResult result = SettingsFile::Load((dir.path / FileName(scope)).string().c_str(), s, scope);
            CHECK(result.found);
            CHECK(result.warnings == 0);
        }

        CHECK(s.Get<EditorCameraSettings>().moveSpeed == 12.5f);
        CHECK(s.Get<EditorGizmoSettings>().rotateSnap == 45.f);
        CHECK(s.Get<EditorOutlineSettings>().color.y == 0.5f);
        CHECK(s.Get<ProjectPhysicsSettings>().gravity.y == -3.f);
        CHECK(s.Get<ProjectPhysicsSettings>().stepRate == 120u);
        CHECK(ProjectSettings::StartupScenePath(s, "C:/nox/game/assets") == "C:/nox/game/assets/scenes/arena.noxscene");
        CHECK(std::string(s.Get<EditorSessionState>().contentFolder) == "materials/stone");
        CHECK(s.Get<EditorSessionState>().tileSize == 112.f);
        CHECK(EditorState::StartupScene(s, "", [](const std::string&) { return true; }) ==
              EditorState::NormalizePath("C:/nox/game/assets/scenes/arena.noxscene"));

        EditorState::CameraPose pose;
        REQUIRE(EditorState::FindCamera(s, "C:/nox/game/assets/scenes/arena.noxscene", &pose));
        CHECK(pose.position.z == 3.f);
        CHECK(pose.yaw == 45.f);
        CHECK(pose.pitch == -20.f);
        REQUIRE(EditorState::FindCamera(s, "C:/nox/game/assets/scenes/default.noxscene", &pose));
        CHECK(pose.position.y == 5.f);

        // Each file holds only its own scope
        CHECK(ReadText(dir.path / FileName(SettingsScope::User)).find("settings.Project") == std::string::npos);
        CHECK(ReadText(dir.path / FileName(SettingsScope::Project)).find("settings.Editor") == std::string::npos);
    }
}

TEST_SUITE("Settings - broken files") {

    TEST_CASE("Junk, empty, cut off halfway, or from a newer editor: never a crash, always valid values") {
        TempDir dir("nox_settings_broken");
        std::mt19937 rng(77);

        for (const SettingsScope scope : SettingsTest::kScopes) {
            CAPTURE(ToString(scope));
            Registry full;
            for (uint32_t i = 0; i < full.settings.Count(); ++i) SettingsTest::PerturbAll(full.settings.At(i), rng);
            const std::string good = SettingsFile::SaveToString(full.settings, scope);

            std::string newer = good;
            newer.replace(newer.find(R"("version": 1)"), 12, R"("version": 99)");

            const std::pair<const char*, std::string> cases[] = {
                {"junk", "this is not a settings file {{{"},
                {"empty", ""},
                {"cut off", good.substr(0, good.size() / 2)},
                {"newer version", newer},
            };
            for (const auto& [label, text] : cases) {
                CAPTURE(label);
                const fs::path path = dir.path / FileName(scope);
                fs::remove(dir.path / (std::string(FileName(scope)) + ".bak"));
                WriteText(path, text);

                Registry loaded;
                const SettingsLoadResult result = SettingsFile::Load(path.string().c_str(), loaded.settings, scope);

                for (uint32_t i = 0; i < loaded.settings.Count(); ++i) {
                    const SettingsEntry& entry = loaded.settings.At(i);
                    CAPTURE(entry.info->name);
                    CHECK(SettingsTest::IsValid(*entry.info, entry.value));
                }

                if (std::string(label) == "newer version") {
                    // Readable: the values this editor understands are kept
                    CHECK(result.readable);
                    for (uint32_t i = 0; i < full.settings.Count(); ++i) {
                        const SettingsEntry& entry = full.settings.At(i);
                        if (entry.scope != scope) continue;
                        CHECK(SettingsTest::FieldsEqual(*entry.info, entry.value, EntryIn(loaded.settings, entry).value));
                    }
                } else if (std::string(label) == "empty" && !result.found) {
                    // An empty file may read as no file at all: defaults, nothing to back up
                    CHECK_FALSE(result.readable);
                } else {
                    // Unreadable: the user's file is kept next to it before anything overwrites it
                    CHECK_FALSE(result.readable);
                    CHECK(result.warnings >= 1);
                    CHECK(fs::exists(dir.path / (std::string(FileName(scope)) + ".bak")));
                }
            }
        }
    }
}
