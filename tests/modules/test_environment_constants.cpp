#include <doctest/doctest.h>
#include "environment_constants.hpp"

#include <cmath>
#include <cstddef>

// ── Environment constants (HDR environment maps and sky, step 3b) ──────────
// The C++ side of mesh_shader.hlsl's Environment cbuffer (b3): its layout,
// and what MakeEnvironmentConstants writes for a view with and without a map.

using namespace nox::render;

namespace {

EnvironmentInfo SampleInfo() {
    EnvironmentInfo info;
    for (uint32_t i = 0; i < NOX_ENV_SH_FLOATS; ++i) info.irradianceSh[i] = static_cast<float>(i) + 1.f;
    info.mipCount = 7;
    return info;
}

} // namespace

TEST_SUITE("Environment constants") {

    TEST_CASE("The layout matches the HLSL cbuffer") {
        CHECK(sizeof(EnvironmentConstants) == 176);
        CHECK(offsetof(EnvironmentConstants, hasEnvironment) == 144);
        CHECK(offsetof(EnvironmentConstants, maxLod) == 148);
        CHECK(offsetof(EnvironmentConstants, intensity) == 152);
        CHECK(offsetof(EnvironmentConstants, rotationCos) == 160);
        CHECK(offsetof(EnvironmentConstants, rotationSin) == 164);
    }

    TEST_CASE("No environment gives the hemisphere path") {
        const EnvironmentConstants c = NoEnvironmentConstants();
        CHECK(c.hasEnvironment == 0);
        CHECK(c.rotationCos == 1.f);
        CHECK(c.rotationSin == 0.f);

        const SceneLighting lighting;
        CHECK(MakeEnvironmentConstants(lighting, nullptr).hasEnvironment == 0);

        EnvironmentInfo empty; // mipCount 0: nothing uploaded
        CHECK(MakeEnvironmentConstants(lighting, &empty).hasEnvironment == 0);
    }

    TEST_CASE("The SH goes one coefficient per register, RGB in xyz") {
        const EnvironmentInfo      info = SampleInfo();
        const EnvironmentConstants c    = MakeEnvironmentConstants(SceneLighting{}, &info);
        CHECK(c.hasEnvironment == 1);
        for (uint32_t i = 0; i < 9; ++i) {
            for (uint32_t ch = 0; ch < 3; ++ch) CHECK(c.sh[i][ch] == info.irradianceSh[i * 3 + ch]);
            CHECK(c.sh[i][3] == 0.f);
        }
    }

    TEST_CASE("The last mip is roughness 1") {
        const EnvironmentInfo info = SampleInfo();
        CHECK(MakeEnvironmentConstants(SceneLighting{}, &info).maxLod == doctest::Approx(6.f));
    }

    TEST_CASE("Intensity is clamped to zero and NaN reads as zero") {
        const EnvironmentInfo info = SampleInfo();
        SceneLighting         lighting;

        lighting.iblIntensity = 2.5f;
        CHECK(MakeEnvironmentConstants(lighting, &info).intensity == doctest::Approx(2.5f));
        lighting.iblIntensity = -1.f;
        CHECK(MakeEnvironmentConstants(lighting, &info).intensity == 0.f);
        lighting.iblIntensity = std::nanf("");
        CHECK(MakeEnvironmentConstants(lighting, &info).intensity == 0.f);
    }

    TEST_CASE("The rotation becomes its cosine and sine") {
        const EnvironmentInfo info = SampleInfo();
        SceneLighting         lighting;

        lighting.environmentRotation = 1.5707964f; // 90 degrees
        EnvironmentConstants c       = MakeEnvironmentConstants(lighting, &info);
        CHECK(c.rotationCos == doctest::Approx(0.f).epsilon(1e-5));
        CHECK(c.rotationSin == doctest::Approx(1.f));

        lighting.environmentRotation = std::nanf("");
        c                            = MakeEnvironmentConstants(lighting, &info);
        CHECK(c.rotationCos == 1.f);
        CHECK(c.rotationSin == 0.f);
    }
}