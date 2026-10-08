#include <doctest/doctest.h>
#include "support/settings_test_utils.hpp"
#include "user_settings.hpp"
#include "editor_state.hpp"
#include "project_settings.hpp"

#include <cstring>
#include <filesystem>
#include <random>
#include <string>

// ── Settings soak (Phase 21, Step 6) ───────────────────────────────────────
// Thousands of random edits, each followed by a save and a load through real
// files: what was set comes back exactly, a second save is byte-identical,
// and every value stays inside its Range and passes Validate. Every few
// rounds the file is damaged on purpose; the load must recover to valid values.

namespace fs = std::filesystem;

TEST_SUITE("Soak - settings") {

    TEST_CASE("5000 random edits with save -> load: stable bytes, always valid") {
        const fs::path dir = fs::temp_directory_path() / "nox_settings_soak";
        fs::remove_all(dir);
        fs::create_directories(dir);

        std::mt19937 rng(0x5E77);
        SettingsRegistry live;
        live.RegisterAll();
        REQUIRE(live.Count() > 0);

        int damaged = 0;
        for (int round = 0; round < 5000; ++round) {
            CAPTURE(round);

            // A few random edits, the way the settings window makes them
            const int edits = 1 + static_cast<int>(rng() % 4);
            for (int e = 0; e < edits; ++e) {
                const SettingsEntry& entry = live.At(static_cast<uint32_t>(rng() % live.Count()));
                if (entry.info->fieldCount == 0) continue;
                std::string before(static_cast<const char*>(entry.value), entry.info->size);
                SettingsTest::Perturb(entry.info->fields[rng() % entry.info->fieldCount], entry.value, rng);
                if (ValidationError error; !ValidateComponent(*entry.info, entry.value, error))
                    std::memcpy(entry.value, before.data(), before.size()); // the window rejects it too
            }

            const SettingsScope scope = SettingsTest::kScopes[rng() % 3];
            const std::string   path  = (dir / (std::string(ToString(scope)) + ".json")).string();
            REQUIRE(SettingsFile::Save(path.c_str(), live, scope));
            const std::string saved = SettingsFile::SaveToString(live, scope);

            SettingsRegistry loaded;
            loaded.RegisterAll();
            const SettingsLoadResult result = SettingsFile::Load(path.c_str(), loaded, scope);
            REQUIRE(result.readable);
            REQUIRE(result.warnings == 0);
            REQUIRE(SettingsFile::SaveToString(loaded, scope) == saved);

            for (uint32_t i = 0; i < live.Count(); ++i) {
                const SettingsEntry& entry = live.At(i);
                if (entry.scope != scope) continue;
                const SettingsEntry* other = loaded.Find(entry.info->name);
                REQUIRE(other != nullptr);
                CAPTURE(entry.info->name);
                REQUIRE(SettingsTest::FieldsEqual(*entry.info, entry.value, other->value));
                REQUIRE(SettingsTest::IsValid(*entry.info, other->value));
            }

            // Now and then: flip bytes in the file and load it again
            if (round % 50 == 49) {
                std::string text = saved;
                for (int f = 0; f < 8; ++f) text[rng() % text.size()] = static_cast<char>(rng() % 128);
                SettingsRegistry broken;
                broken.RegisterAll();
                (void)SettingsFile::LoadFromString(text.data(), text.size(), broken, scope);
                for (uint32_t i = 0; i < broken.Count(); ++i)
                    REQUIRE(SettingsTest::IsValid(*broken.At(i).info, broken.At(i).value));
                ++damaged;
            }
        }
        CHECK(damaged == 100);

        std::error_code error;
        fs::remove_all(dir, error);
    }
}
