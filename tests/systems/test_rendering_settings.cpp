#include <doctest/doctest.h>
#include "project_settings.hpp"
#include "rendering_settings_sync.hpp"
#include "render_passes.hpp"
#include "user_settings.hpp"

#include "support/stub_renderer.hpp"

#include <cstring>
#include <string>

// ── Rendering settings and the depth prepass switch (roadmap: Depth prepass, step 3) ──
// settings.Project.Rendering, how the hosts apply it, the editor's
// RenderingSettingsSync (the setting wins only when it changes, so the
// Performance panel's override survives), and the new pass names.

namespace {
struct Fixture {
    SettingsRegistry settings;
    Fixture() { settings.RegisterAll(); }
};
} // namespace

TEST_SUITE("Rendering settings") {

    TEST_CASE("Registered in the Project scope, with the depth prepass on") {
        Fixture f;
        const SettingsEntry* entry = f.settings.Find("settings.Project.Rendering");
        REQUIRE(entry != nullptr);
        CHECK(entry->scope == SettingsScope::Project);
        CHECK(f.settings.Get<ProjectRenderingSettings>().depthPrepass);
    }

    TEST_CASE("The setting round-trips through a project file") {
        Fixture f;
        f.settings.Get<ProjectRenderingSettings>().depthPrepass = false;
        const std::string text = SettingsFile::SaveToString(f.settings, SettingsScope::Project);
        CHECK(text.find("settings.Project.Rendering") != std::string::npos);

        Fixture g;
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), g.settings, SettingsScope::Project).warnings == 0);
        CHECK_FALSE(g.settings.Get<ProjectRenderingSettings>().depthPrepass);
    }

    TEST_CASE("A project file without the setting keeps the prepass on") {
        Fixture f;
        const char* text = R"({ "format": "noxsettings", "version": 1, "scope": "project", "settings": {
            "settings.Project.Physics": { "stepRate": 60 } } })";
        CHECK(SettingsFile::LoadFromString(text, std::strlen(text), f.settings, SettingsScope::Project).warnings == 0);
        CHECK(f.settings.Get<ProjectRenderingSettings>().depthPrepass);
    }

    TEST_CASE("ApplyRendering sets the renderer's switch, and ignores a null renderer") {
        RecordingRenderer        renderer;
        ProjectRenderingSettings rendering;
        rendering.depthPrepass = false;
        ProjectSettings::ApplyRendering(rendering, &renderer);
        CHECK_FALSE(renderer.IsDepthPrepassEnabled());
        CHECK(renderer.depthPrepassCalls == 1);

        ProjectSettings::ApplyRendering(rendering, nullptr); // no crash
    }

    TEST_CASE("The project appears in the Project Settings window under Project/Rendering") {
        Fixture f;
        const auto categories = UserSettings::WindowCategories(f.settings, SettingsScope::Project);
        bool found = false;
        for (const std::string& c : categories) found = found || c == "Project/Rendering";
        CHECK(found);
    }
}

TEST_SUITE("Rendering settings sync") {

    TEST_CASE("The first Tick applies the setting") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering;
        rendering.depthPrepass = false;
        sync.Tick(rendering, &renderer);
        CHECK_FALSE(renderer.depthPrepass);
        CHECK(renderer.depthPrepassCalls == 1);
    }

    TEST_CASE("An unchanged setting is not applied again, so a direct override stays") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering; // on
        sync.Tick(rendering, &renderer);

        renderer.SetDepthPrepass(false); // the Performance panel's checkbox
        for (int frame = 0; frame < 10; ++frame) sync.Tick(rendering, &renderer);
        CHECK_FALSE(renderer.depthPrepass);
        CHECK(renderer.depthPrepassCalls == 2); // the first Tick and the override, nothing since
    }

    TEST_CASE("Editing the setting wins over the override") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering; // on
        sync.Tick(rendering, &renderer);
        renderer.SetDepthPrepass(false);

        rendering.depthPrepass = false; // edited in Project Settings (same value as the override)
        sync.Tick(rendering, &renderer);
        CHECK_FALSE(renderer.depthPrepass);

        rendering.depthPrepass = true; // reverted
        sync.Tick(rendering, &renderer);
        CHECK(renderer.depthPrepass);
    }

    TEST_CASE("Reset makes the next Tick apply the setting whatever the renderer has") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering; // on
        sync.Tick(rendering, &renderer);
        renderer.SetDepthPrepass(false);

        sync.Reset();
        sync.Tick(rendering, &renderer);
        CHECK(renderer.depthPrepass);
    }

    TEST_CASE("A null renderer does nothing, and the first real one still gets the setting") {
        RecordingRenderer        renderer;
        RenderingSettingsSync    sync;
        ProjectRenderingSettings rendering;
        rendering.depthPrepass = false;
        sync.Tick(rendering, nullptr);
        sync.Tick(rendering, &renderer);
        CHECK_FALSE(renderer.depthPrepass);
        CHECK(renderer.depthPrepassCalls == 1);
    }
}

TEST_SUITE("Render passes") {

    TEST_CASE("Shading kept Scene's value, the depth prepass and the shadows went at the end") {
        CHECK(static_cast<uint32_t>(RenderPass::Shading) == 0);
        CHECK(RenderPass::Scene == RenderPass::Shading);
        CHECK(static_cast<uint32_t>(RenderPass::EditorUI) == 6);
        CHECK(static_cast<uint32_t>(RenderPass::DepthPrepass) == 7);
        CHECK(static_cast<uint32_t>(RenderPass::Shadows) == 8); // Shadows, step 3
        CHECK(kRenderPassCount == 9);
        CHECK(std::string(RenderPassLabel(RenderPass::Shading)) == "Shading");
        CHECK(std::string(RenderPassLabel(RenderPass::DepthPrepass)) == "Depth prepass");
        CHECK(std::string(RenderPassLabel(RenderPass::Shadows)) == "Shadows");
    }

    TEST_CASE("The frame order lists every pass once: shadows, depth prepass, shading") {
        CHECK(kRenderPassFrameOrder[0] == RenderPass::Shadows);
        CHECK(kRenderPassFrameOrder[1] == RenderPass::DepthPrepass);
        CHECK(kRenderPassFrameOrder[2] == RenderPass::Shading);
        bool seen[kRenderPassCount] = {};
        for (const RenderPass pass : kRenderPassFrameOrder) {
            const auto i = static_cast<uint32_t>(pass);
            REQUIRE(i < kRenderPassCount);
            CHECK_FALSE(seen[i]);
            seen[i] = true;
        }
        for (const bool s : seen) CHECK(s);
    }
}