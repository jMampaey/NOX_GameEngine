#include <doctest/doctest.h>
#include "cascade_math.hpp"
#include "camera_math.hpp"
#include "math.hpp"
#include "shadow_constants.hpp"

#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>

// ── Shadow receiving (roadmap: Shadows, step 4) ────────────────────────────
// The CPU side of mesh_shader.hlsl's Shadow cbuffer (b2): its layout, what
// the renderer writes for a view, and the shader's cascade choice, blend and
// fade - recomputed here from the constants exactly as ShadowFactor does -
// against cascade_math.cpp. The PCF lookup itself is checked on screen
// (step 6: shadow_validation.noxscene).

using namespace nox::render;

namespace {

    ShadowCascades MakeCascades(const uint32_t count = 3) {
        const mat4 world = Math::TRS({0.f, 2.f, 0.f}, {-10.f, 30.f, 0.f}, {1.f, 1.f, 1.f});
        CascadeSettings settings;
        settings.cascadeCount = count;
        return BuildShadowCascades(CameraMath::ViewFromWorld(world),
                                   CameraMath::Perspective(16.f / 9.f, 60.f, 0.1f, 1000.f), {0.4f, -1.f, 0.3f},
                                   settings);
    }

    // ShadowFactor in mesh_shader.hlsl with every lookup "in shadow" (0):
    // what is left is how much the cascade choice, blend and fade let through
    // of the shadow. Returns the shadow strength (0 none, 1 full) and the cascade.
    struct ShaderResult {
        float strength = 0.f;
        int   cascade  = -1;
    };

    ShaderResult ShaderCascadeChoice(const ShadowConstants& c, const float viewDepth) {
        ShaderResult r;
        if (c.cascadeCount == 0) return r;
        uint32_t index = c.cascadeCount;
        for (uint32_t i = 0; i < c.cascadeCount; ++i) {
            if (viewDepth <= c.cascades[i].splitFar) {
                index = i;
                break;
            }
        }
        if (index >= c.cascadeCount) return r;
        r.cascade = static_cast<int>(index);

        const uint32_t last     = c.cascadeCount - 1;
        const float    fadeSize = std::fmax(c.cascades[last].splitFar - c.cascades[last].bandStart, 1e-6f);
        const float    fade     = 1.f - Math::Saturate((viewDepth - c.cascades[last].bandStart) / fadeSize);
        r.strength              = fade; // lit = lerp(1, 0, fade) -> shadow strength = fade
        return r;
    }

    float ShaderBlendWeight(const ShadowConstants& c, const int index, const float viewDepth) {
        if (index < 0 || static_cast<uint32_t>(index) + 1 >= c.cascadeCount) return 0.f;
        const GpuCascade& g    = c.cascades[index];
        const float       size = std::fmax(g.splitFar - g.bandStart, 1e-6f);
        return Math::Saturate((viewDepth - g.bandStart) / size);
    }

} // namespace

TEST_SUITE("Shadow receiving - constants") {

    TEST_CASE("The layout matches the HLSL cbuffer") {
        // cbuffer Shadow : register(b2) - four float4x4, four float4, then two registers
        CHECK(offsetof(ShadowConstants, cascadeViewProj) == 0);
        CHECK(offsetof(ShadowConstants, cascades) == 256);
        CHECK(sizeof(GpuCascade) == 16);
        CHECK(offsetof(GpuCascade, splitFar) == 0);
        CHECK(offsetof(GpuCascade, bandStart) == 4);
        CHECK(offsetof(GpuCascade, texelSize) == 8);
        CHECK(offsetof(ShadowConstants, cascadeCount) == 320);
        CHECK(offsetof(ShadowConstants, filterRadius) == 324);
        CHECK(offsetof(ShadowConstants, depthBias) == 328);
        CHECK(offsetof(ShadowConstants, normalBias) == 332);
        CHECK(offsetof(ShadowConstants, mapTexel) == 336);
        CHECK(sizeof(ShadowConstants) == 352);
    }

    TEST_CASE("No shadows: a count of 0 and nothing else the shader could trip on") {
        const ShadowConstants c = NoShadowConstants();
        CHECK(c.cascadeCount == 0);
        CHECK(c.mapTexel == 0.f);
        for (const mat4& m : c.cascadeViewProj) CHECK(m == Math::Identity());
    }

    TEST_CASE("A view's constants carry its cascades") {
        const ShadowCascades cascades = MakeCascades(3);
        REQUIRE(cascades.valid);
        const ShadowConstants c = MakeShadowConstants(cascades, ShadowFilter::PCF3x3, 1.5f, 0.5f, 2048);

        CHECK(c.cascadeCount == 3);
        CHECK(c.filterRadius == 1);
        CHECK(c.depthBias == 1.5f);
        CHECK(c.normalBias == 0.5f);
        CHECK(c.mapTexel == doctest::Approx(1.f / 2048.f));
        for (uint32_t i = 0; i < 3; ++i) {
            CAPTURE(i);
            CHECK(c.cascadeViewProj[i] == cascades.cascades[i].viewProj);
            CHECK(c.cascades[i].splitFar == cascades.cascades[i].splitFar);
            CHECK(c.cascades[i].texelSize == cascades.cascades[i].texelSize);
            CHECK(c.cascades[i].bandStart < c.cascades[i].splitFar);
            CHECK(c.cascades[i].bandStart > cascades.cascades[i].splitNear);
        }
        CHECK(c.cascades[3].splitFar == 0.f); // unused slot left empty
    }

    TEST_CASE("Invalid cascades, or no resolution, give no shadows") {
        CHECK(MakeShadowConstants(ShadowCascades{}, ShadowFilter::PCF3x3, 1.f, 1.f, 2048).cascadeCount == 0);
        CHECK(MakeShadowConstants(MakeCascades(), ShadowFilter::PCF3x3, 1.f, 1.f, 0).cascadeCount == 0);
    }

    TEST_CASE("The filter becomes the PCF radius") {
        CHECK(ShadowFilterRadius(ShadowFilter::Hard) == 0);
        CHECK(ShadowFilterRadius(ShadowFilter::PCF3x3) == 1);
        CHECK(ShadowFilterRadius(ShadowFilter::PCF5x5) == 2);
        CHECK(ShadowFilterRadius(static_cast<ShadowFilter>(42)) == 1);
    }

    TEST_CASE("Biases are clamped to 0..10 texels, NaN reads as the default") {
        CHECK(SafeShadowBias(2.5f) == 2.5f);
        CHECK(SafeShadowBias(-1.f) == 0.f);
        CHECK(SafeShadowBias(40.f) == 10.f);
        CHECK(SafeShadowBias(std::numeric_limits<float>::quiet_NaN()) == 1.f);

        const ShadowConstants c = MakeShadowConstants(MakeCascades(), ShadowFilter::Hard, -3.f, 99.f, 1024);
        CHECK(c.depthBias == 0.f);
        CHECK(c.normalBias == 10.f);
    }
}

TEST_SUITE("Shadow receiving - shader cascade choice") {

    TEST_CASE("The shader picks the same cascade as SelectCascade, at every depth") {
        for (const uint32_t count : {1u, 2u, 3u, 4u}) {
            CAPTURE(count);
            const ShadowCascades  cascades = MakeCascades(count);
            const ShadowConstants c        = MakeShadowConstants(cascades, ShadowFilter::PCF3x3, 1.f, 1.f, 2048);
            for (float d = 0.f; d <= 70.f; d += 0.25f) {
                CAPTURE(d);
                CHECK(ShaderCascadeChoice(c, d).cascade == SelectCascade(cascades, d));
            }
        }
    }

    TEST_CASE("The shader's blend and fade equal CascadeBlendWeight and ShadowFadeOut") {
        const ShadowCascades  cascades = MakeCascades(3);
        const ShadowConstants c        = MakeShadowConstants(cascades, ShadowFilter::PCF3x3, 1.f, 1.f, 2048);
        for (float d = 0.f; d <= 60.f; d += 0.1f) {
            CAPTURE(d);
            const int index = SelectCascade(cascades, d);
            CHECK(ShaderBlendWeight(c, index, d) ==
                  doctest::Approx(CascadeBlendWeight(cascades, index, d)).epsilon(1e-4));
            if (index >= 0)
                CHECK(ShaderCascadeChoice(c, d).strength ==
                      doctest::Approx(ShadowFadeOut(cascades, d)).epsilon(1e-4));
        }
    }

    TEST_CASE("Past the shadow distance nothing is shadowed") {
        const ShadowConstants c = MakeShadowConstants(MakeCascades(3), ShadowFilter::PCF3x3, 1.f, 1.f, 2048);
        CHECK(ShaderCascadeChoice(c, 61.f).cascade == -1);
        CHECK(ShaderCascadeChoice(c, 61.f).strength == 0.f);
        CHECK(ShaderCascadeChoice(NoShadowConstants(), 5.f).cascade == -1);
    }

    TEST_CASE("Full shadow up close, none at the shadow distance") {
        const ShadowConstants c = MakeShadowConstants(MakeCascades(3), ShadowFilter::PCF3x3, 1.f, 1.f, 2048);
        CHECK(ShaderCascadeChoice(c, 1.f).strength == 1.f);
        CHECK(ShaderCascadeChoice(c, 60.f).strength == doctest::Approx(0.f).epsilon(1e-4));
    }
}

TEST_SUITE("Shadow receiving - lookup position") {

    TEST_CASE("No bias: the pixel's own position") {
        const vec3 p = ShadowLookupPosition({1.f, 2.f, 3.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}, 0.05f, 0.f, 0.f);
        CHECK(p.x == 1.f);
        CHECK(p.y == 2.f);
        CHECK(p.z == 3.f);
    }

    TEST_CASE("The depth bias moves towards the light, the normal bias along the normal, in texels") {
        const vec3 towardsLight = {0.f, 1.f, 0.f};
        const vec3 normal       = {1.f, 0.f, 0.f};
        const vec3 p            = ShadowLookupPosition({0.f, 0.f, 0.f}, normal, towardsLight, 0.1f, 2.f, 3.f);
        CHECK(p.y == doctest::Approx(0.2f)); // 2 texels of 0.1
        CHECK(p.x == doctest::Approx(0.3f)); // 3 texels of 0.1
        CHECK(p.z == 0.f);
    }

    TEST_CASE("The same bias in texels is wider in a coarser cascade") {
        const ShadowCascades cascades = MakeCascades(3);
        REQUIRE(cascades.cascades[2].texelSize > cascades.cascades[0].texelSize);
        const vec3 nearLookup =
            ShadowLookupPosition({}, {0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}, cascades.cascades[0].texelSize, 1.f, 0.f);
        const vec3 farLookup =
            ShadowLookupPosition({}, {0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}, cascades.cascades[2].texelSize, 1.f, 0.f);
        CHECK(farLookup.y > nearLookup.y);
    }
}