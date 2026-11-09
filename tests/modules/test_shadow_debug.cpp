#include <doctest/doctest.h>
#include "cascade_math.hpp"
#include "camera_math.hpp"
#include "i_renderer.hpp"
#include "math.hpp"
#include "module_loader.hpp"
#include "shadow_debug.hpp"
#include "view_mode.hpp"

#include <cmath>
#include <cstring>
#include <string>

// ── Shadow debugging (roadmap: Shadows, step 5) ────────────────────────────
// Cascades as boxes (shadow_debug.hpp, ShadowCascadeBounds::BoxEdges) for the
// Scene view's "Cascades (Game Camera)", the Shadow Cascades view mode's
// names, and the real renderer's GetShadowCascadeBounds without a window.
// The colours on screen are checked by eye (step 6).

using namespace nox::render;

namespace {

    bool Near(const float a, const float b) { return a == doctest::Approx(b).epsilon(1e-3); }

    float Dot(const vec3& a, const vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

    vec3 Sub(const vec3& a, const vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

    float Length(const vec3& v) { return std::sqrt(Dot(v, v)); }

    mat4 CameraView() {
        return CameraMath::ViewFromWorld(Math::TRS({3.f, 2.f, 5.f}, {-15.f, 40.f, 0.f}, {1.f, 1.f, 1.f}));
    }

    mat4 CameraProj() { return CameraMath::Perspective(16.f / 9.f, 60.f, 0.1f, 1000.f); }

    ShadowCascades MakeCascades(const vec3& direction, const uint32_t count = 3) {
        CascadeSettings settings;
        settings.cascadeCount = count;
        return BuildShadowCascades(CameraView(), CameraProj(), direction, settings);
    }

} // namespace

TEST_SUITE("Shadow debug - cascade boxes") {

    TEST_CASE("Each box is a cube of the cascade's diameter around its centre") {
        const ShadowCascades cascades = MakeCascades({0.3f, -1.f, 0.2f});
        REQUIRE(cascades.valid);
        for (uint32_t c = 0; c < cascades.count; ++c) {
            CAPTURE(c);
            vec3 corners[8];
            CascadeBoxCorners(cascades.cascades[c], cascades.lightView, corners);

            const float diameter = 2.f * cascades.cascades[c].radius;
            CHECK(Near(Length(Sub(corners[1], corners[0])), diameter)); // right
            CHECK(Near(Length(Sub(corners[2], corners[0])), diameter)); // up
            CHECK(Near(Length(Sub(corners[4], corners[0])), diameter)); // along the light

            // The corners average to the centre
            vec3 sum = {};
            for (const vec3& p : corners) sum = {sum.x + p.x, sum.y + p.y, sum.z + p.z};
            CHECK(Near(sum.x / 8.f, cascades.cascades[c].center.x));
            CHECK(Near(sum.y / 8.f, cascades.cascades[c].center.y));
            CHECK(Near(sum.z / 8.f, cascades.cascades[c].center.z));
        }
    }

    TEST_CASE("Bit 2 of a corner points the way the light travels, the other axes across it") {
        const vec3           direction = {0.f, -1.f, 0.f}; // straight down
        const ShadowCascades cascades  = MakeCascades(direction);
        REQUIRE(cascades.valid);
        vec3 corners[8];
        CascadeBoxCorners(cascades.cascades[0], cascades.lightView, corners);

        const vec3  along  = Sub(corners[4], corners[0]);
        const float length = Length(along);
        REQUIRE(length > 0.f);
        CHECK(Near(Dot(along, direction) / length, 1.f));
        CHECK(Near(Dot(Sub(corners[1], corners[0]), direction), 0.f));
        CHECK(Near(Dot(Sub(corners[2], corners[0]), direction), 0.f));
    }

    TEST_CASE("Bounds carry every cascade with its splits, in order") {
        const ShadowCascades cascades = MakeCascades({0.3f, -1.f, 0.2f}, 4);
        REQUIRE(cascades.valid);
        ShadowCascadeBounds bounds;
        MakeShadowCascadeBounds(cascades, &bounds);
        REQUIRE(bounds.count == 4);
        for (uint32_t c = 0; c < 4; ++c) {
            CAPTURE(c);
            CHECK(bounds.splitNear[c] == cascades.cascades[c].splitNear);
            CHECK(bounds.splitFar[c] == cascades.cascades[c].splitFar);
            if (c > 0) CHECK(bounds.splitNear[c] == bounds.splitFar[c - 1]);
        }
        CHECK(bounds.splitFar[3] == doctest::Approx(60.f)); // the default shadow distance
    }

    TEST_CASE("Invalid cascades give no bounds, and stale ones are cleared") {
        ShadowCascadeBounds bounds;
        MakeShadowCascadeBounds(MakeCascades({0.3f, -1.f, 0.2f}), &bounds);
        REQUIRE(bounds.count == 3);
        MakeShadowCascadeBounds(ShadowCascades{}, &bounds);
        CHECK(bounds.count == 0);
        MakeShadowCascadeBounds(ShadowCascades{}, nullptr); // no crash
    }

    TEST_CASE("BoxEdges: twelve edges, each between corners one axis apart") {
        ShadowCascadeBounds bounds;
        MakeShadowCascadeBounds(MakeCascades({0.3f, -1.f, 0.2f}), &bounds);
        REQUIRE(bounds.count == 3);

        vec3 edges[24];
        REQUIRE(bounds.BoxEdges(1, edges) == 24);
        const float diameter = Length(Sub(bounds.corners[1][1], bounds.corners[1][0]));
        for (uint32_t i = 0; i < 24; i += 2) {
            CAPTURE(i);
            CHECK(Near(Length(Sub(edges[i + 1], edges[i])), diameter));
        }
        CHECK(bounds.BoxEdges(3, edges) == 0); // past count
        CHECK(bounds.BoxEdges(9, edges) == 0);
        CHECK(bounds.BoxEdges(0, nullptr) == 0);
    }
}

TEST_SUITE("Shadow debug - view mode") {

    TEST_CASE("Shadow Cascades is view mode 7, exact colours, by name") {
        CHECK(static_cast<uint32_t>(ViewMode::ShadowCascades) == 7);
        CHECK(std::string(ViewModeLabel(ViewMode::ShadowCascades)) == "Shadow Cascades");
        CHECK(std::string(ViewModeName(ViewMode::ShadowCascades)) == "shadow-cascades");
        CHECK(ViewModeSkipsTonemap(ViewMode::ShadowCascades));

        ViewMode mode = ViewMode::Lit;
        CHECK(ViewModeFromName("Shadow-Cascades", &mode));
        CHECK(mode == ViewMode::ShadowCascades);
        CHECK(ViewModeFromIndex(7) == ViewMode::ShadowCascades);
    }
}

TEST_SUITE("Shadow debug - renderer without a window") {

    TEST_CASE("GetShadowCascadeBounds works before Init, and follows the settings") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        ShadowCascadeBounds bounds;
        CHECK(renderer->GetShadowCascadeBounds(CameraView(), CameraProj(), {0.3f, -1.f, 0.2f}, &bounds));
        CHECK(bounds.count == 3); // the defaults: no map is needed to compute them

        ShadowSettings settings = renderer->GetShadowSettings();
        settings.cascadeCount   = 2;
        renderer->SetShadowSettings(settings);
        CHECK(renderer->GetShadowCascadeBounds(CameraView(), CameraProj(), {0.3f, -1.f, 0.2f}, &bounds));
        CHECK(bounds.count == 2);

        settings.enabled = false;
        renderer->SetShadowSettings(settings);
        CHECK_FALSE(renderer->GetShadowCascadeBounds(CameraView(), CameraProj(), {0.3f, -1.f, 0.2f}, &bounds));
        CHECK(bounds.count == 0);

        settings.enabled = true;
        renderer->SetShadowSettings(settings);
        CHECK_FALSE(renderer->GetShadowCascadeBounds(CameraView(), CameraProj(), {0.f, 0.f, 0.f}, &bounds));
        CHECK_FALSE(renderer->GetShadowCascadeBounds(CameraView(), Math::Identity(), {0.f, -1.f, 0.f}, &bounds));
        CHECK_FALSE(renderer->GetShadowCascadeBounds(CameraView(), CameraProj(), {0.f, -1.f, 0.f}, nullptr));

        f.Destroy(renderer);
    }
}