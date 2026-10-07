#include <doctest/doctest.h>
#include "settings.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// ── Settings (Phase 21, Step 1) ────────────────────────────────────────────
// NOX_SETTINGS registration, SettingsRegistry and the per-field file rules.
// The types below are this test executable's own settings.

namespace settings_test {

enum class Quality : uint32_t { Low, Medium, High };
NOX_REFLECT_ENUM(Quality, "Low", "Medium", "High")

struct CameraSettings {
    float    moveSpeed = 5.f;
    float    fastSpeed = 20.f;
    vec3     offset    = {0.f, 1.f, 2.f};
    uint32_t color     = 0xFF8800FFu;
    Quality  quality   = Quality::Medium;
    char     label[16] = "Nox";
    bool     enabled   = true;
};
NOX_SETTINGS(CameraSettings, "settings.Test.Camera", User, "Test/Camera",
             moveSpeed, fastSpeed, offset, color, quality, label, enabled)
NOX_META(CameraSettings) {
    r.Meta(&CameraSettings::moveSpeed).Range(0.1f, 100.f).Tooltip("Units per second");
    r.Meta(&CameraSettings::color).Color();
    r.Validate([](const CameraSettings& s, ValidationError& error) {
        if (s.fastSpeed >= s.moveSpeed) return true;
        error.Set("fastSpeed must be at least moveSpeed");
        return false;
    });
}

// Sorts before Camera: checks the file's type order
struct AaaSettings {
    int32_t value = 7;
};
NOX_SETTINGS(AaaSettings, "settings.Test.Aaa", User, "Test", value)

struct ProjectPhysics {
    float    gravity  = -9.81f;
    uint32_t stepRate = 60;
};
NOX_SETTINGS(ProjectPhysics, "settings.Test.Physics", Project, "Test/Physics", gravity, stepRate)

struct Fixture {
    SettingsRegistry registry;
    // The executable also has the editor's own settings (user_settings.hpp
    // and others): only this file's three types are checked by name
    Fixture() { REQUIRE(registry.RegisterAll() >= 3); }

    CameraSettings& Camera() { return registry.Get<CameraSettings>(); }

    SettingsLoadResult Load(const std::string& text, const SettingsScope scope = SettingsScope::User) {
        return SettingsFile::LoadFromString(text.data(), text.size(), registry, scope);
    }
};

std::string File(const std::string& settings, const char* scope = "user", const char* version = "1") {
    return std::string(R"({ "format": "noxsettings", "version": )") + version + R"(, "scope": ")" + scope +
           R"(", "settings": )" + settings + " }";
}

bool IsDefault(const CameraSettings& s) {
    const CameraSettings d;
    return s.moveSpeed == d.moveSpeed && s.fastSpeed == d.fastSpeed && s.offset.x == d.offset.x &&
           s.offset.y == d.offset.y && s.offset.z == d.offset.z && s.color == d.color && s.quality == d.quality &&
           std::string(s.label) == d.label && s.enabled == d.enabled;
}

std::string ReadText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

} // namespace settings_test

using namespace settings_test;

TEST_SUITE("Settings - registry") {

    TEST_CASE("RegisterAll: every NOX_SETTINGS at its defaults, with scope and category - twice adds nothing") {
        Fixture f;
        const uint32_t count = f.registry.Count();
        CHECK(f.registry.RegisterAll() == 0);
        CHECK(f.registry.Count() == count);

        const SettingsEntry* camera = f.registry.Find("settings.Test.Camera");
        REQUIRE(camera != nullptr);
        CHECK(camera->scope == SettingsScope::User);
        CHECK(std::string(camera->category) == "Test/Camera");
        CHECK(f.registry.Find(ComponentID<CameraSettings>()) == camera);
        CHECK(FindField(*camera->info, "moveSpeed")->hasRange);
        CHECK(std::string(FindField(*camera->info, "moveSpeed")->tooltip) == "Units per second");

        CHECK(IsDefault(f.Camera()));
        CHECK(f.registry.Get<ProjectPhysics>().stepRate == 60u);
        CHECK(f.registry.Find("settings.Test.Missing") == nullptr);
    }

    TEST_CASE("Get returns the live value - ResetToDefaults resets one scope only") {
        Fixture f;
        f.Camera().moveSpeed = 9.f;
        f.registry.Get<ProjectPhysics>().gravity = -3.f;
        CHECK(static_cast<const SettingsRegistry&>(f.registry).Get<CameraSettings>().moveSpeed == 9.f);

        f.registry.ResetToDefaults(SettingsScope::User);
        CHECK(IsDefault(f.Camera()));
        CHECK(f.registry.Get<ProjectPhysics>().gravity == -3.f);
    }
}

TEST_SUITE("Settings - files") {

    TEST_CASE("Round trip of every field type - saving again gives the same text") {
        Fixture f;
        CameraSettings& c = f.Camera();
        c.moveSpeed = 7.5f;
        c.fastSpeed = 42.f;
        c.offset    = {-1.f, 0.25f, 3.f};
        c.color     = 0x11223344u;
        c.quality   = Quality::High;
        std::snprintf(c.label, sizeof(c.label), "Hello");
        c.enabled   = false;
        f.registry.Get<AaaSettings>().value = -12;

        const std::string text = SettingsFile::SaveToString(f.registry, SettingsScope::User);
        CHECK(text.find(R"("color": "11223344")") != std::string::npos); // Color: hex text like scenes
        CHECK(text.find(R"("quality": "High")") != std::string::npos);
        CHECK(text.find(R"("offset": [-1.0, 0.25, 3.0])") != std::string::npos); // one line
        CHECK(text.find("settings.Test.Physics") == std::string::npos);     // another scope
        CHECK(text.find("settings.Test.Aaa") < text.find("settings.Test.Camera")); // sorted

        Fixture g;
        const SettingsLoadResult result = g.Load(text);
        CHECK(result.readable);
        CHECK(result.warnings == 0);
        const CameraSettings& d = g.Camera();
        CHECK(d.moveSpeed == 7.5f);
        CHECK(d.fastSpeed == 42.f);
        CHECK(d.offset.y == 0.25f);
        CHECK(d.color == 0x11223344u);
        CHECK(d.quality == Quality::High);
        CHECK(std::string(d.label) == "Hello");
        CHECK_FALSE(d.enabled);
        CHECK(g.registry.Get<AaaSettings>().value == -12);
        CHECK(SettingsFile::SaveToString(g.registry, SettingsScope::User) == text);
    }

    TEST_CASE("Missing fields and types keep their defaults, without warnings") {
        Fixture f;
        f.Camera().moveSpeed = 50.f; // must be reset by the load
        const SettingsLoadResult result = f.Load(File(R"({ "settings.Test.Camera": { "fastSpeed": 30.0 } })"));
        CHECK(result.warnings == 0);
        CHECK(f.Camera().moveSpeed == 5.f);
        CHECK(f.Camera().fastSpeed == 30.f);
        CHECK(f.registry.Get<AaaSettings>().value == 7);
    }

    TEST_CASE("A bad value keeps that field's default with a warning - the other fields still load") {
        Fixture f;
        const SettingsLoadResult result = f.Load(File(R"({ "settings.Test.Camera": {
            "moveSpeed": 500.0, "fastSpeed": "fast", "quality": "Ultra", "label": 3, "offset": [1, 2],
            "enabled": false } })"));
        CHECK(result.readable);
        CHECK(result.warnings == 5);
        CHECK(result.firstWarning.find("settings.Test.Camera.") != std::string::npos);
        CHECK(f.Camera().moveSpeed == 5.f);   // outside its Range
        CHECK(f.Camera().fastSpeed == 20.f);  // wrong type
        CHECK(f.Camera().quality == Quality::Medium);
        CHECK(std::string(f.Camera().label) == "Nox");
        CHECK(f.Camera().offset.z == 2.f);
        CHECK_FALSE(f.Camera().enabled);      // the good field
    }

    TEST_CASE("A type its Validate rejects goes back to all its defaults") {
        Fixture f;
        const SettingsLoadResult result =
            f.Load(File(R"({ "settings.Test.Camera": { "moveSpeed": 10.0, "fastSpeed": 2.0 }, "settings.Test.Aaa": { "value": 3 } })"));
        CHECK(result.warnings == 1);
        CHECK(result.firstWarning.find("fastSpeed must be at least moveSpeed") != std::string::npos);
        CHECK(IsDefault(f.Camera()));
        CHECK(f.registry.Get<AaaSettings>().value == 3); // other types unaffected
    }

    TEST_CASE("Unknown types and unknown fields are kept and written back - known values win") {
        Fixture f;
        const SettingsLoadResult result = f.Load(File(R"({
            "settings.Test.Camera": { "moveSpeed": 6.0, "removedField": [1, 2, 3] },
            "settings.Future.Thing": { "a": 1, "b": "two" } })"));
        CHECK(result.warnings == 0); // keeping data is not a problem
        CHECK(f.Camera().moveSpeed == 6.f);

        f.Camera().moveSpeed = 8.f;
        const std::string text = SettingsFile::SaveToString(f.registry, SettingsScope::User);
        CHECK(text.find(R"("removedField": [1, 2, 3])") != std::string::npos);
        CHECK(text.find(R"("settings.Future.Thing")") != std::string::npos);
        CHECK(text.find(R"("b": "two")") != std::string::npos);
        CHECK(text.find(R"("moveSpeed": 8.0)") != std::string::npos);

        // And again: nothing is lost on the second round trip either
        Fixture g;
        g.Load(text);
        CHECK(SettingsFile::SaveToString(g.registry, SettingsScope::User) == text);
    }

    TEST_CASE("Not JSON, or not a settings file: everything at defaults, one warning, never a failure") {
        for (const char* text : {"{ this is not json", "[1, 2, 3]", R"({ "format": "noxscene", "version": 4 })"}) {
            CAPTURE(text);
            Fixture f;
            f.Camera().moveSpeed = 50.f;
            const SettingsLoadResult result = f.Load(text);
            CHECK_FALSE(result.readable);
            CHECK(result.warnings == 1);
            CHECK(IsDefault(f.Camera()));
        }
    }

    TEST_CASE("A newer version and a wrong scope are warnings, and the values are still read") {
        Fixture f;
        SettingsLoadResult result = f.Load(File(R"({ "settings.Test.Camera": { "moveSpeed": 6.0 } })", "user", "9"));
        CHECK(result.warnings == 1);
        CHECK(result.firstWarning.find("newer") != std::string::npos);
        CHECK(f.Camera().moveSpeed == 6.f);

        result = f.Load(File(R"({ "settings.Test.Camera": { "moveSpeed": 7.0 } })", "project"));
        CHECK(result.warnings == 1);
        CHECK(f.Camera().moveSpeed == 7.f);
    }

    TEST_CASE("Loading one scope never touches another - another scope's type in the file is just kept") {
        Fixture f;
        f.registry.Get<ProjectPhysics>().gravity = -1.f;
        f.Load(File(R"({ "settings.Test.Physics": { "gravity": -20.0 } })"));
        CHECK(f.registry.Get<ProjectPhysics>().gravity == -1.f);
        CHECK(SettingsFile::SaveToString(f.registry, SettingsScope::User).find(R"("gravity": -20.0)") != std::string::npos);

        const SettingsLoadResult project =
            f.Load(File(R"({ "settings.Test.Physics": { "gravity": -20.0, "stepRate": 120 } })", "project"),
                   SettingsScope::Project);
        CHECK(project.warnings == 0);
        CHECK(f.registry.Get<ProjectPhysics>().gravity == -20.f);
        CHECK(f.registry.Get<ProjectPhysics>().stepRate == 120u);
    }

    TEST_CASE("Files: a missing file is no warning - save creates folders - an unreadable file is backed up") {
        const std::filesystem::path dir = std::filesystem::temp_directory_path() / "nox_settings_test";
        std::filesystem::remove_all(dir);
        const std::string path = (dir / "nested" / "user_settings.json").string();

        Fixture f;
        SettingsLoadResult result = SettingsFile::Load(path.c_str(), f.registry, SettingsScope::User);
        CHECK_FALSE(result.found);
        CHECK(result.warnings == 0);

        f.Camera().fastSpeed = 33.f;
        REQUIRE(SettingsFile::Save(path.c_str(), f.registry, SettingsScope::User));
        Fixture g;
        result = SettingsFile::Load(path.c_str(), g.registry, SettingsScope::User);
        CHECK(result.found);
        CHECK(result.readable);
        CHECK(g.Camera().fastSpeed == 33.f);

        {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << "{ broken";
        }
        result = SettingsFile::Load(path.c_str(), g.registry, SettingsScope::User);
        CHECK_FALSE(result.readable);
        CHECK(ReadText(path + ".bak") == "{ broken");
        CHECK(IsDefault(g.Camera()));

        std::filesystem::remove_all(dir);
    }
}