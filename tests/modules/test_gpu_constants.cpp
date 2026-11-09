#include <doctest/doctest.h>
#include "gpu_constants.hpp"
#include "view_mode.hpp"
#include "gpu_timing.hpp"
#include "math.hpp"

#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <vector>

// ── GPU constants (roadmap: Lighting, steps 1 and 5; PBR step 3) ───────────
// The CPU side of mesh_shader.hlsl's constant buffers: the layout HLSL
// expects, and the values the renderer writes for a camera, its lights and
// a draw. Plus the CPU copy of lighting_common.hlsl (lighting_math.hpp).

using nox::render::AmbientLighting;
using nox::render::ApplyLighting;
using nox::render::Brdf;
using nox::render::BrdfSurface;
using nox::render::BuildPointLights;
using nox::render::DrawConstants;
using nox::render::EnvBrdfApprox;
using nox::render::FrameConstants;
using nox::render::GpuPointLight;
using nox::render::HemisphereAmbient;
using nox::render::kMaxPointLightsPerView;
using nox::render::MakeDrawConstants;
using nox::render::MakeFrameConstants;
using nox::render::PackedSrgbToLinear;
using nox::render::PerturbNormal;
using nox::render::PointLightFalloff;
using nox::render::SpecularDominantDir;
using nox::render::SpecularOcclusion;

namespace {
    // A normal (row vector) through the upper 3x3 of the normal matrix, as
    // the vertex shader does: mul(normal, (float3x3)gNormalMat)
    vec3 TransformNormal(const vec3& n, const mat4& m) {
        return {n.x * m.m[0][0] + n.y * m.m[1][0] + n.z * m.m[2][0],
                n.x * m.m[0][1] + n.y * m.m[1][1] + n.z * m.m[2][1],
                n.x * m.m[0][2] + n.y * m.m[1][2] + n.z * m.m[2][2]};
    }

    bool Near(const float a, const float b) { return a == doctest::Approx(b).epsilon(1e-4); }

    bool Near(const vec3& a, const vec3& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }

    bool Near(const mat4& a, const mat4& b) {
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                if (!Near(a.m[r][c], b.m[r][c])) return false;
        return true;
    }
}

TEST_SUITE("GpuConstants") {

    TEST_CASE("Layouts match the HLSL cbuffers") {
        // cbuffer Frame : register(b0) - three float4x4, then four float3 + 4-byte registers
        CHECK(offsetof(FrameConstants, view) == 0);
        CHECK(offsetof(FrameConstants, proj) == 64);
        CHECK(offsetof(FrameConstants, viewProj) == 128);
        CHECK(offsetof(FrameConstants, cameraPosition) == 192);
        CHECK(offsetof(FrameConstants, pointLightCount) == 204);
        CHECK(offsetof(FrameConstants, lightDirection) == 208);
        CHECK(offsetof(FrameConstants, viewMode) == 220);
        CHECK(offsetof(FrameConstants, lightColor) == 224);
        CHECK(offsetof(FrameConstants, ambientSky) == 240);
        CHECK(offsetof(FrameConstants, ambientGround) == 256);
        CHECK(sizeof(FrameConstants) == 272);

        // StructuredBuffer<PointLight> : register(t5) - two float3 + float
        CHECK(offsetof(GpuPointLight, position) == 0);
        CHECK(offsetof(GpuPointLight, range) == 12);
        CHECK(offsetof(GpuPointLight, color) == 16);
        CHECK(sizeof(GpuPointLight) == 32);

        // cbuffer Draw : register(b1) - two float4x4, then the material: three
        // registers of four 4-byte fields (the last one alphaMode + uint3 pad)
        CHECK(offsetof(DrawConstants, world) == 0);
        CHECK(offsetof(DrawConstants, normalMatrix) == 64);
        CHECK(offsetof(DrawConstants, tint) == 128);
        CHECK(offsetof(DrawConstants, emissive) == 132);
        CHECK(offsetof(DrawConstants, metallic) == 136);
        CHECK(offsetof(DrawConstants, roughness) == 140);
        CHECK(offsetof(DrawConstants, normalStrength) == 144);
        CHECK(offsetof(DrawConstants, occlusionStrength) == 148);
        CHECK(offsetof(DrawConstants, emissiveIntensity) == 152);
        CHECK(offsetof(DrawConstants, alphaCutoff) == 156);
        CHECK(offsetof(DrawConstants, alphaMode) == 160);
        CHECK(sizeof(DrawConstants) == 176);

        // Every draw takes one 256-byte CBV slot; the frame (once per view) two
        CHECK(sizeof(FrameConstants) <= 512);
        CHECK(sizeof(DrawConstants) <= 256);
    }

    TEST_CASE("Frame constants hold the camera") {
        const vec3 eye  = {3.f, 4.f, 5.f};
        const mat4 view = Math::Inverse(Math::TRS(eye, {10.f, 20.f, 0.f}, {1.f, 1.f, 1.f}));
        mat4       proj = Math::Identity();
        proj.m[0][0]    = 1.5f;
        proj.m[1][1]    = 2.f;
        proj.m[2][3]    = 1.f;
        proj.m[3][3]    = 0.f;

        const FrameConstants c = MakeFrameConstants(view, proj);
        CHECK(c.view == view);
        CHECK(c.proj == proj);
        CHECK(Near(c.viewProj, Math::MatMul(view, proj)));
        CHECK(Near(c.cameraPosition, eye));
    }

    TEST_CASE("Draw constants hold the world matrix and tint") {
        const mat4          world = Math::TRS({1.f, 2.f, 3.f}, {0.f, 45.f, 0.f}, {1.f, 1.f, 1.f});
        const DrawConstants c     = MakeDrawConstants(world, 0x80FF4020u);
        CHECK(c.world == world);
        CHECK(c.tint == 0x80FF4020u);
    }

    TEST_CASE("The normal matrix ignores translation") {
        const DrawConstants c = MakeDrawConstants(Math::Translate({5.f, -2.f, 9.f}), 0xFFFFFFFFu);
        CHECK(Near(TransformNormal({0.f, 1.f, 0.f}, c.normalMatrix), {0.f, 1.f, 0.f}));
        CHECK(c.normalMatrix.m[3][0] == 0.f);
        CHECK(c.normalMatrix.m[3][1] == 0.f);
        CHECK(c.normalMatrix.m[3][2] == 0.f);
        CHECK(c.normalMatrix.m[3][3] == 1.f);
    }

    TEST_CASE("Under rotation the normal turns with the mesh") {
        const mat4          world = Math::TRS({0.f, 0.f, 0.f}, {0.f, 0.f, 90.f}, {1.f, 1.f, 1.f});
        const DrawConstants c     = MakeDrawConstants(world, 0xFFFFFFFFu);
        // +90 degrees about Z turns +X into +Y (Math::TRS)
        CHECK(Near(TransformNormal({1.f, 0.f, 0.f}, c.normalMatrix), {0.f, 1.f, 0.f}));
    }

    TEST_CASE("Under non-uniform scale the normal tilts away from the stretched axis") {
        // A 45-degree face normal on a box stretched 2x along X: the surface
        // gets flatter, so its normal leans towards Y (inverse-transpose:
        // diag(0.5, 1, 1)), not towards X as the world matrix itself would
        const DrawConstants c = MakeDrawConstants(Math::Scale({2.f, 1.f, 1.f}), 0xFFFFFFFFu);
        const vec3          n = TransformNormal({1.f, 1.f, 0.f}, c.normalMatrix);
        CHECK(Near(n, {0.5f, 1.f, 0.f}));
        CHECK(n.y > n.x);
    }
}

// ── Material factors in the draw constants (PBR step 3) ────────────────────

TEST_SUITE("GpuConstants - material") {

    TEST_CASE("Every material factor reaches the draw constants") {
        Material m;
        m.tint              = 0xFF102030;
        m.emissive          = 0xFF00FF00;
        m.metallic          = 1.f;
        m.roughness         = 0.25f;
        m.normalStrength    = 2.f;
        m.occlusionStrength = 0.5f;
        m.emissiveIntensity = 8.f;
        m.alphaMode         = MaterialAlphaMode::Mask;
        m.alphaCutoff       = 0.3f;

        const DrawConstants c = MakeDrawConstants(Math::Identity(), m);
        CHECK(c.tint == 0xFF102030u);
        CHECK(c.emissive == 0xFF00FF00u);
        CHECK(c.metallic == 1.f);
        CHECK(c.roughness == 0.25f);
        CHECK(c.normalStrength == 2.f);
        CHECK(c.occlusionStrength == 0.5f);
        CHECK(c.emissiveIntensity == 8.f);
        CHECK(c.alphaMode == static_cast<uint32_t>(MaterialAlphaMode::Mask));
        CHECK(c.alphaCutoff == 0.3f);
        CHECK(c.pad[0] == 0u);
        CHECK(c.pad[1] == 0u);
        CHECK(c.pad[2] == 0u);
    }

    TEST_CASE("The tint-only overload is the default material with that tint") {
        const DrawConstants c = MakeDrawConstants(Math::Identity(), 0xFF808080u);
        const Material      defaults;
        CHECK(c.tint == 0xFF808080u);
        CHECK(c.metallic == defaults.metallic);
        CHECK(c.roughness == defaults.roughness);
        CHECK(c.normalStrength == 1.f);
        CHECK(c.occlusionStrength == 1.f);
        CHECK(c.emissiveIntensity == 0.f);
        CHECK(c.alphaMode == static_cast<uint32_t>(MaterialAlphaMode::Opaque));
    }

    TEST_CASE("Bad factors never reach the shader") {
        Material m;
        m.metallic          = std::nanf("");
        m.roughness         = 3.f;
        m.normalStrength    = -1.f;
        m.occlusionStrength = std::nanf("");
        m.emissiveIntensity = -5.f;
        m.alphaCutoff       = -0.5f;
        m.alphaMode         = static_cast<MaterialAlphaMode>(9);

        const DrawConstants c = MakeDrawConstants(Math::Identity(), m);
        CHECK(c.metallic == 0.f);          // NaN: the default
        CHECK(c.roughness == 1.f);         // clamped
        CHECK(c.normalStrength == 0.f);
        CHECK(c.occlusionStrength == 1.f); // NaN: the default
        CHECK(c.emissiveIntensity == 0.f);
        CHECK(c.alphaCutoff == 0.f);
        CHECK(c.alphaMode == static_cast<uint32_t>(MaterialAlphaMode::Opaque));
    }
}

// ── Lighting in the frame constants (Lighting, step 5) ─────────────────────

namespace {
    // A camera at the origin looking down -Z (CameraMath convention), 90 degree
    // vertical FOV, near 0.1, far 100: row-major, row vectors, D3D depth 0..1
    FrameConstants LookDownMinusZ() {
        const float n = 0.1f, f = 100.f;
        mat4 proj    = {};
        proj.m[0][0] = 1.f;
        proj.m[1][1] = 1.f;
        proj.m[2][2] = f / (n - f);
        proj.m[2][3] = -1.f;
        proj.m[3][2] = n * f / (n - f);
        return MakeFrameConstants(Math::Identity(), proj);
    }

    PointLight MakeLight(const vec3& position, const float range = 5.f, const uint32_t color = 0xFFFFFFFF,
                         const float intensity = 2.f) {
        PointLight light;
        light.position  = position;
        light.range     = range;
        light.color     = color;
        light.intensity = intensity;
        return light;
    }
}

TEST_SUITE("GpuConstants - lighting") {

    TEST_CASE("No directional light means no light colour, not a black direction") {
        FrameConstants c = LookDownMinusZ();
        ApplyLighting(c, SceneLighting{});
        CHECK(c.lightColor.x == 0.f);
        CHECK(c.lightColor.y == 0.f);
        CHECK(c.lightColor.z == 0.f);
        CHECK(Near(c.lightDirection, {0.f, 1.f, 0.f})); // unit, so the shader never normalises zero
    }

    TEST_CASE("The directional light points towards the light, linear times intensity") {
        SceneLighting lighting;
        lighting.hasDirectional       = true;
        lighting.directionalDirection = {0.f, -2.f, 0.f}; // travelling down, not unit
        lighting.directionalColor     = 0xFF0080FF;       // sRGB (255, 128, 0)
        lighting.directionalIntensity = 3.f;

        FrameConstants c = LookDownMinusZ();
        ApplyLighting(c, lighting);
        CHECK(Near(c.lightDirection, {0.f, 1.f, 0.f}));
        CHECK(Near(c.lightColor.x, 3.f));
        CHECK(Near(c.lightColor.y, 3.f * nox::render::SrgbToLinear(128.f / 255.f)));
        CHECK(c.lightColor.z == 0.f);
    }

    TEST_CASE("A zero direction or a bad intensity lights nothing") {
        SceneLighting lighting;
        lighting.hasDirectional       = true;
        lighting.directionalDirection = {0.f, 0.f, 0.f};
        lighting.directionalIntensity = 3.f;
        FrameConstants c = LookDownMinusZ();
        ApplyLighting(c, lighting);
        CHECK(c.lightColor.x == 0.f);
        CHECK(Near(c.lightDirection, {0.f, 1.f, 0.f}));

        lighting.directionalDirection = {0.f, -1.f, 0.f};
        lighting.directionalIntensity = -4.f;
        ApplyLighting(c, lighting);
        CHECK(c.lightColor.x == 0.f);

        lighting.directionalIntensity = std::nanf("");
        ApplyLighting(c, lighting);
        CHECK(c.lightColor.x == 0.f);
    }

    TEST_CASE("Ambient colours are decoded and scaled by the ambient intensity") {
        SceneLighting lighting;
        lighting.skyColor         = 0xFFFFFFFF;
        lighting.groundColor      = 0xFF000000;
        lighting.ambientIntensity = 0.5f;
        FrameConstants c = LookDownMinusZ();
        ApplyLighting(c, lighting);
        CHECK(Near(c.ambientSky, {0.5f, 0.5f, 0.5f}));
        CHECK(Near(c.ambientGround, {0.f, 0.f, 0.f}));
    }

    TEST_CASE("Point lights are culled to the view and converted to the GPU layout") {
        const PointLight lights[] = {
            MakeLight({0.f, 0.f, -10.f}, 5.f, 0xFF0000FF, 4.f), // in front: red
            MakeLight({0.f, 0.f, 50.f}),                         // behind the camera, out of reach
        };
        SceneLighting lighting;
        lighting.pointLights     = lights;
        lighting.pointLightCount = 2;

        FrameConstants c = LookDownMinusZ();
        GpuPointLight  out[kMaxPointLightsPerView];
        REQUIRE(BuildPointLights(c, lighting, out) == 1);
        CHECK(c.pointLightCount == 1);
        CHECK(Near(out[0].position, {0.f, 0.f, -10.f}));
        CHECK(out[0].range == 5.f);
        CHECK(Near(out[0].color, {4.f, 0.f, 0.f}));
        CHECK(out[0].pad == 0.f);
    }

    TEST_CASE("More point lights than the shader takes: the count stops at the cap") {
        std::vector<PointLight> lights;
        for (int i = 0; i < 100; ++i) lights.push_back(MakeLight({0.f, 0.f, -2.f - static_cast<float>(i)}));
        SceneLighting lighting;
        lighting.pointLights     = lights.data();
        lighting.pointLightCount = static_cast<uint32_t>(lights.size());

        FrameConstants c = LookDownMinusZ();
        GpuPointLight  out[kMaxPointLightsPerView];
        CHECK(BuildPointLights(c, lighting, out) == kMaxPointLightsPerView);
        CHECK(c.pointLightCount == kMaxPointLightsPerView);
        CHECK(Near(out[0].position, {0.f, 0.f, -2.f})); // the nearest first
    }

    TEST_CASE("No point lights, or no output buffer, gives a count of 0") {
        FrameConstants c = LookDownMinusZ();
        c.pointLightCount = 7;
        GpuPointLight out[kMaxPointLightsPerView];
        CHECK(BuildPointLights(c, SceneLighting{}, out) == 0);
        CHECK(c.pointLightCount == 0);

        const PointLight light = MakeLight({0.f, 0.f, -5.f});
        SceneLighting    lighting;
        lighting.pointLights     = &light;
        lighting.pointLightCount = 1;
        c.pointLightCount        = 7;
        CHECK(BuildPointLights(c, lighting, nullptr) == 0);
        CHECK(c.pointLightCount == 0);
    }
}

// ── Lighting math: the CPU copy of lighting_common.hlsl (PBR step 4: GGX) ──

TEST_SUITE("Lighting math") {

    TEST_CASE("Point falloff is 1 at the light and exactly 0 at the range") {
        CHECK(PointLightFalloff(0.f, 10.f) == 1.f);
        CHECK(PointLightFalloff(10.f, 10.f) == 0.f);
        CHECK(PointLightFalloff(25.f, 10.f) == 0.f); // beyond the range too
    }

    TEST_CASE("Point falloff never rises with distance") {
        float previous = PointLightFalloff(0.f, 8.f);
        bool  rising   = false;
        for (int i = 1; i <= 800; ++i) {
            const float value = PointLightFalloff(static_cast<float>(i) * 0.01f, 8.f);
            if (value > previous) rising = true;
            previous = value;
        }
        CHECK_FALSE(rising);
    }

    TEST_CASE("Point falloff is close to inverse square well inside the range") {
        // At a tenth of the range the window is 1 - 1e-4: inverse square
        // (with the +1) to within 0.02 percent
        const float d = 2.f;
        CHECK(PointLightFalloff(d, 20.f) == doctest::Approx(1.f / (d * d + 1.f)).epsilon(1e-3));
    }

    TEST_CASE("Point falloff with no range, or a negative distance, stays finite") {
        CHECK(PointLightFalloff(1.f, 0.f) == 0.f);
        CHECK(PointLightFalloff(1.f, -5.f) == 0.f);
        CHECK(PointLightFalloff(1.f, std::nanf("")) == 0.f);
        CHECK(PointLightFalloff(-1.f, 10.f) == 1.f); // treated as at the light
    }

    TEST_CASE("Brdf: a rough white dielectric lit head-on reflects about all of the light") {
        // Diffuse 1 * (1 - 0.04) plus GGX at alpha 1: D = 1/pi, V = 1/4, F = 0.04,
        // times pi: 0.01. Energy is conserved: 0.97, not more than 1.
        const vec3 up = {0.f, 1.f, 0.f};
        const vec3 r  = Brdf(up, up, up, {{1.f, 1.f, 1.f}, 0.f, 1.f});
        CHECK(Near(r, {0.97f, 0.97f, 0.97f}));
    }

    TEST_CASE("Brdf: light from behind the surface or at grazing angle adds nothing") {
        const vec3        up   = {0.f, 1.f, 0.f};
        const BrdfSurface surf = {{1.f, 1.f, 1.f}, 0.f, 0.5f};
        CHECK(Near(Brdf(up, up, {0.f, -1.f, 0.f}, surf), {0.f, 0.f, 0.f}));
        CHECK(Near(Brdf(up, up, {1.f, 0.f, 0.f}, surf), {0.f, 0.f, 0.f}));
    }

    TEST_CASE("Brdf: a metal has no diffuse and reflects in its own colour") {
        // Head-on, F = F0 = albedo: the green and blue channels get nothing
        const vec3 up = {0.f, 1.f, 0.f};
        const vec3 r  = Brdf(up, up, up, {{1.f, 0.f, 0.f}, 1.f, 0.5f});
        CHECK(r.x == doctest::Approx(nox::render::DistributionGgx(1.f, 0.25f) * 0.25f * nox::render::kPi));
        CHECK(r.y == 0.f);
        CHECK(r.z == 0.f);
    }

    TEST_CASE("Brdf: a dielectric's highlight is white whatever its colour") {
        // Two albedos: the difference between them is the diffuse term only
        const vec3  up = {0.f, 1.f, 0.f};
        const vec3  black = Brdf(up, up, up, {{0.f, 0.f, 0.f}, 0.f, 0.5f});
        CHECK(black.x > 0.f);
        CHECK(black.x == doctest::Approx(black.y));
        CHECK(black.x == doctest::Approx(black.z));
        const vec3 red = Brdf(up, up, up, {{1.f, 0.f, 0.f}, 0.f, 0.5f});
        CHECK(red.y == doctest::Approx(black.y));
        CHECK(red.x == doctest::Approx(black.x + (1.f - nox::render::kDielectricF0)));
    }

    TEST_CASE("Brdf: smoother surfaces have a brighter, tighter highlight") {
        const vec3        up     = {0.f, 1.f, 0.f};
        const BrdfSurface smooth = {{0.f, 0.f, 0.f}, 0.f, 0.2f};
        const BrdfSurface rough  = {{0.f, 0.f, 0.f}, 0.f, 0.8f};
        CHECK(Brdf(up, up, up, smooth).x > Brdf(up, up, up, rough).x * 10.f); // at the reflection

        const float s = std::sqrt(0.5f); // camera far from the reflection
        CHECK(Brdf(up, {0.f, 0.f, 1.f}, {s, s, 0.f}, smooth).x < Brdf(up, {0.f, 0.f, 1.f}, {s, s, 0.f}, rough).x);
    }

    TEST_CASE("Brdf: Fresnel - a dielectric reflects more at grazing angles") {
        const vec3        up   = {0.f, 1.f, 0.f};
        const BrdfSurface surf = {{0.f, 0.f, 0.f}, 0.f, 0.5f};
        const float       c = std::cos(1.4f), s = std::sin(1.4f); // 80 degrees from the normal
        const vec3 grazing = Brdf(up, {s, c, 0.f}, {-s, c, 0.f}, surf);
        const vec3 headOn  = Brdf(up, up, up, surf);
        CHECK(grazing.x > headOn.x * 10.f);
    }

    TEST_CASE("Brdf: factors out of range are clamped, roughness 0 stays finite") {
        const vec3 up = {0.f, 1.f, 0.f};
        CHECK(Near(Brdf(up, up, up, {{0.5f, 0.5f, 0.5f}, 5.f, 0.5f}), Brdf(up, up, up, {{0.5f, 0.5f, 0.5f}, 1.f, 0.5f})));
        CHECK(Near(Brdf(up, up, up, {{0.5f, 0.5f, 0.5f}, 0.f, 0.f}),
                   Brdf(up, up, up, {{0.5f, 0.5f, 0.5f}, 0.f, nox::render::kMinRoughness})));
        const vec3 mirror = Brdf(up, up, up, {{1.f, 1.f, 1.f}, 0.f, 0.f});
        CHECK(std::isfinite(mirror.x));
    }

    TEST_CASE("Brdf: camera opposite the light gives no NaN and no highlight") {
        const vec3 up = {0.f, 1.f, 0.f};
        const vec3 r  = Brdf(up, {0.f, -1.f, 0.f}, up, {{1.f, 1.f, 1.f}, 0.f, 0.f});
        CHECK(r.x == r.x);
        CHECK(std::isfinite(r.x));
        CHECK(r.x <= 1.f);
    }

    TEST_CASE("Normal map: a flat sample, or strength 0, keeps the normal") {
        const vec3 up = {0.f, 1.f, 0.f};
        CHECK(Near(PerturbNormal(up, {1.f, 0.f, 0.f}, 1.f, {0.5f, 0.5f, 1.f}, 1.f), up));
        CHECK(Near(PerturbNormal(up, {1.f, 0.f, 0.f}, 1.f, {1.f, 1.f, 0.5f}, 0.f), up));
    }

    TEST_CASE("Normal map: X follows the tangent, Y the bitangent and its sign") {
        const vec3 up = {0.f, 1.f, 0.f};
        const vec3 t  = {1.f, 0.f, 0.f};
        // Fully tilted along +X of the map: the tangent
        CHECK(Near(PerturbNormal(up, t, 1.f, {1.f, 0.5f, 0.5f}, 1.f), t));
        // +Y of the map: the bitangent, cross(n, t) * sign
        const vec3 b = PerturbNormal(up, t, 1.f, {0.5f, 1.f, 0.5f}, 1.f);
        CHECK(Near(b, {0.f, 0.f, -1.f}));
        CHECK(Near(PerturbNormal(up, t, -1.f, {0.5f, 1.f, 0.5f}, 1.f), {0.f, 0.f, 1.f})); // mirrored UVs
    }

    TEST_CASE("Normal map: the tangent is made perpendicular, the result is unit length") {
        const vec3 up = {0.f, 1.f, 0.f};
        // Tilted, too long tangent: same result as the clean one
        CHECK(Near(PerturbNormal(up, {3.f, 1.f, 0.f}, 1.f, {1.f, 0.5f, 0.5f}, 1.f), {1.f, 0.f, 0.f}));
        const vec3 n = PerturbNormal(up, {1.f, 0.f, 0.f}, 1.f, {0.8f, 0.3f, 0.9f}, 3.f);
        CHECK(std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z) == doctest::Approx(1.f));
    }

    TEST_CASE("Normal map: a tangent along the normal or zero falls back to the normal") {
        const vec3 up = {0.f, 1.f, 0.f};
        CHECK(Near(PerturbNormal(up, {0.f, 2.f, 0.f}, 1.f, {1.f, 0.5f, 0.5f}, 1.f), up));
        CHECK(Near(PerturbNormal(up, {0.f, 0.f, 0.f}, 1.f, {1.f, 0.5f, 0.5f}, 1.f), up));
    }

    TEST_CASE("Hemisphere ambient: sky up, ground down, half-way at the horizon") {
        const vec3 sky    = {0.2f, 0.4f, 0.8f};
        const vec3 ground = {0.f, 0.f, 0.f};
        CHECK(Near(HemisphereAmbient({0.f, 1.f, 0.f}, sky, ground), sky));
        CHECK(Near(HemisphereAmbient({0.f, -1.f, 0.f}, sky, ground), ground));
        CHECK(Near(HemisphereAmbient({1.f, 0.f, 0.f}, sky, ground), {0.1f, 0.2f, 0.4f}));
    }

    // -- Ambient light (PBR step 5) -----------------------------------------

    TEST_CASE("Environment BRDF: a perfect mirror reflects everything, rough and dielectric less") {
        CHECK(Near(EnvBrdfApprox({1.f, 1.f, 1.f}, 0.f, 1.f), {1.f, 1.f, 1.f}));
        CHECK(EnvBrdfApprox({1.f, 1.f, 1.f}, 1.f, 1.f).x < EnvBrdfApprox({1.f, 1.f, 1.f}, 0.f, 1.f).x);
        const vec3 headOn = EnvBrdfApprox({0.04f, 0.04f, 0.04f}, 0.f, 1.f);
        CHECK(headOn.x == doctest::Approx(0.04f).epsilon(0.2)); // about F0
        CHECK(EnvBrdfApprox({0.04f, 0.04f, 0.04f}, 0.f, 0.05f).x > headOn.x * 10.f); // Fresnel at grazing
    }

    TEST_CASE("Environment BRDF: every value is between 0 and 1") {
        for (int r = 0; r <= 10; ++r)
            for (int v = 1; v <= 10; ++v)
                for (const float f0 : {0.f, 0.04f, 0.5f, 1.f}) {
                    const float e = EnvBrdfApprox({f0, f0, f0}, r * 0.1f, v * 0.1f).x;
                    CHECK(e >= 0.f);
                    CHECK(e <= 1.0001f);
                }
    }

    TEST_CASE("Rough reflections come from nearer the normal") {
        const vec3  up = {0.f, 1.f, 0.f};
        const float s  = std::sqrt(0.5f);
        CHECK(Near(SpecularDominantDir(up, {s, s, 0.f}, 0.f), {s, s, 0.f}));
        CHECK(Near(SpecularDominantDir(up, {s, s, 0.f}, 1.f), up));
        const vec3 half = SpecularDominantDir(up, {s, s, 0.f}, 0.5f);
        CHECK(half.y > s);
        CHECK(std::sqrt(half.x * half.x + half.y * half.y + half.z * half.z) == doctest::Approx(1.f));
    }

    TEST_CASE("Specular occlusion: none without occlusion, full at ao 0") {
        CHECK(SpecularOcclusion(1.f, 1.f, 0.5f) == doctest::Approx(1.f));
        CHECK(SpecularOcclusion(0.3f, 1.f, 0.1f) == doctest::Approx(1.f));
        CHECK(SpecularOcclusion(0.5f, 0.f, 0.5f) == doctest::Approx(0.f));
        const float partial = SpecularOcclusion(0.5f, 0.5f, 0.5f);
        CHECK(partial > 0.f);
        CHECK(partial < 1.f);
    }

    TEST_CASE("Ambient: a white dielectric in a uniform environment reflects exactly that environment") {
        // Diffuse takes what specular doesn't: (1 - env) + env = 1, any roughness or angle
        const vec3  up = {0.f, 1.f, 0.f};
        const vec3  white = {1.f, 1.f, 1.f};
        const float c = std::cos(1.3f), s = std::sin(1.3f);
        for (const float roughness : {0.f, 0.3f, 1.f}) {
            CAPTURE(roughness);
            CHECK(Near(AmbientLighting(up, up, {white, 0.f, roughness}, 1.f, white, white), white));
            CHECK(Near(AmbientLighting(up, {s, c, 0.f}, {white, 0.f, roughness}, 1.f, white, white), white));
        }
    }

    TEST_CASE("Ambient: metals are lit by the environment, in their own colour") {
        const vec3 up    = {0.f, 1.f, 0.f};
        const vec3 white = {1.f, 1.f, 1.f};
        const vec3 gold  = AmbientLighting(up, up, {{1.f, 0.5f, 0.f}, 1.f, 0.3f}, 1.f, white, white);
        CHECK(gold.x > 0.8f);
        CHECK(gold.x > gold.y);
        CHECK(gold.y > gold.z);
        CHECK(gold.z < 0.01f);
    }

    TEST_CASE("Ambient: a smooth metal reflects the sky where it reflects up") {
        // White sky, black ground: facing up it sees the sky; facing sideways
        // the reflection is the horizon, half way
        const BrdfSurface mirror = {{1.f, 1.f, 1.f}, 1.f, 0.f};
        const vec3        sky = {1.f, 1.f, 1.f}, ground = {0.f, 0.f, 0.f};
        const vec3        up   = AmbientLighting({0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}, mirror, 1.f, sky, ground);
        const vec3        side = AmbientLighting({1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, mirror, 1.f, sky, ground);
        CHECK(up.x > 0.9f);
        CHECK(side.x == doctest::Approx(up.x * 0.5f).epsilon(0.02));
    }

    TEST_CASE("Ambient: full occlusion removes it") {
        const vec3 up    = {0.f, 1.f, 0.f};
        const vec3 white = {1.f, 1.f, 1.f};
        CHECK(Near(AmbientLighting(up, up, {white, 0.f, 0.5f}, 0.f, white, white), {0.f, 0.f, 0.f}));
        CHECK(Near(AmbientLighting(up, up, {white, 1.f, 0.5f}, 0.f, white, white), {0.f, 0.f, 0.f}));
    }

    TEST_CASE("Packed sRGB colours decode per channel, alpha ignored") {
        CHECK(Near(PackedSrgbToLinear(0x00FFFFFF), {1.f, 1.f, 1.f}));
        CHECK(Near(PackedSrgbToLinear(0xFF000000), {0.f, 0.f, 0.f}));
        CHECK(Near(PackedSrgbToLinear(0xFF0000FF, 2.f), {2.f, 0.f, 0.f}));   // R is the low byte
        CHECK(Near(PackedSrgbToLinear(0xFF808080).x, nox::render::SrgbToLinear(128.f / 255.f)));
    }
}

// ── Debug view modes (Lighting, step 7; PBR step 7; Shadows step 5) ────────

TEST_SUITE("View modes") {

    TEST_CASE("Every mode has a label and a name that parses back to it") {
        for (uint32_t i = 0; i < kViewModeCount; ++i) {
            const ViewMode mode = static_cast<ViewMode>(i);
            CAPTURE(i);
            REQUIRE(ViewModeName(mode) != nullptr);
            CHECK(std::string(ViewModeLabel(mode)) != "Unknown");
            ViewMode parsed = ViewMode::Lit;
            CHECK(ViewModeFromName(ViewModeName(mode), &parsed));
            CHECK(parsed == mode);
        }
    }

    TEST_CASE("Names are the command-line spelling, any case") {
        ViewMode mode = ViewMode::Lit;
        CHECK(ViewModeFromName("normals", &mode));
        CHECK(mode == ViewMode::Normals);
        CHECK(ViewModeFromName("Lighting-Only", &mode));
        CHECK(mode == ViewMode::LightingOnly);
        CHECK(ViewModeFromName("BASE-COLOR", &mode));
        CHECK(mode == ViewMode::BaseColor);
        CHECK(ViewModeFromName("roughness", &mode));
        CHECK(mode == ViewMode::Roughness);
        CHECK(ViewModeFromName("Metallic", &mode));
        CHECK(mode == ViewMode::Metallic);
        CHECK(ViewModeFromName("ao", &mode));
        CHECK(mode == ViewMode::AmbientOcclusion);
        CHECK(ViewModeFromName("shadow-cascades", &mode));
        CHECK(mode == ViewMode::ShadowCascades);
    }

    TEST_CASE("The old name unlit still reads as Base Colour") {
        ViewMode mode = ViewMode::Lit;
        CHECK(ViewModeFromName("UNLIT", &mode));
        CHECK(mode == ViewMode::BaseColor);
    }

    TEST_CASE("Unknown names, prefixes and null are refused and leave the value alone") {
        ViewMode mode = ViewMode::Normals;
        CHECK_FALSE(ViewModeFromName("lighting", &mode));
        CHECK_FALSE(ViewModeFromName("normalsx", &mode));
        CHECK_FALSE(ViewModeFromName("base", &mode));
        CHECK_FALSE(ViewModeFromName("shadow", &mode));
        CHECK_FALSE(ViewModeFromName("", &mode));
        CHECK_FALSE(ViewModeFromName(nullptr, &mode));
        CHECK_FALSE(ViewModeFromName("lit", nullptr));
        CHECK(mode == ViewMode::Normals);
    }

    TEST_CASE("A stored index out of range reads as Lit") {
        CHECK(ViewModeFromIndex(0) == ViewMode::Lit);
        CHECK(ViewModeFromIndex(1) == ViewMode::BaseColor); // a saved Unlit
        CHECK(ViewModeFromIndex(3) == ViewMode::Normals);
        CHECK(ViewModeFromIndex(6) == ViewMode::AmbientOcclusion);
        CHECK(ViewModeFromIndex(7) == ViewMode::ShadowCascades);
        CHECK(ViewModeFromIndex(kViewModeCount) == ViewMode::Lit);
        CHECK(ViewModeFromIndex(0xFFFFFFFFu) == ViewMode::Lit);
    }

    TEST_CASE("Only Lit and Lighting Only use exposure and ACES") {
        CHECK_FALSE(ViewModeSkipsTonemap(ViewMode::Lit));
        CHECK_FALSE(ViewModeSkipsTonemap(ViewMode::LightingOnly));
        CHECK(ViewModeSkipsTonemap(ViewMode::BaseColor));
        CHECK(ViewModeSkipsTonemap(ViewMode::Normals));
        CHECK(ViewModeSkipsTonemap(ViewMode::Roughness));
        CHECK(ViewModeSkipsTonemap(ViewMode::Metallic));
        CHECK(ViewModeSkipsTonemap(ViewMode::AmbientOcclusion));
        CHECK(ViewModeSkipsTonemap(ViewMode::ShadowCascades));
    }

    TEST_CASE("The shader's values are fixed") {
        // mesh_shader.hlsl compares gViewMode with these numbers, and the
        // editor state stores them
        CHECK(static_cast<uint32_t>(ViewMode::Lit) == 0);
        CHECK(static_cast<uint32_t>(ViewMode::BaseColor) == 1);
        CHECK(static_cast<uint32_t>(ViewMode::LightingOnly) == 2);
        CHECK(static_cast<uint32_t>(ViewMode::Normals) == 3);
        CHECK(static_cast<uint32_t>(ViewMode::Roughness) == 4);
        CHECK(static_cast<uint32_t>(ViewMode::Metallic) == 5);
        CHECK(static_cast<uint32_t>(ViewMode::AmbientOcclusion) == 6);
        CHECK(static_cast<uint32_t>(ViewMode::ShadowCascades) == 7); // Shadows step 5
        CHECK(kViewModeCount == 8);
    }
}

// ── Mesh pipelines (PBR step 7) ────────────────────────────────────────────

TEST_SUITE("Mesh pipelines") {
    using nox::render::MeshPipeline;
    using nox::render::MeshPipelineFor;

    TEST_CASE("Mask materials take the Masked pipeline") {
        CHECK(MeshPipelineFor(MaterialAlphaMode::Mask) == MeshPipeline::Masked);
    }

    TEST_CASE("Opaque never takes the Masked pipeline, nor does a bad alpha mode") {
        CHECK(MeshPipelineFor(MaterialAlphaMode::Opaque) == MeshPipeline::Opaque);
        CHECK(MeshPipelineFor(static_cast<MaterialAlphaMode>(7)) == MeshPipeline::Opaque);
        CHECK(MeshPipelineFor(Material{}.alphaMode) == MeshPipeline::Opaque); // the default material
    }
}

// ── GPU pass timing (Lighting, step 7) ─────────────────────────────────────

TEST_SUITE("GPU pass timing") {
    using nox::render::kMaxPassMarks;
    using nox::render::kPassMarkEnd;
    using nox::render::PassMarkFits;
    using nox::render::PassTimingAverager;
    using nox::render::SumPassTimes;

    constexpr uint32_t P(const RenderPass pass) { return static_cast<uint32_t>(pass); }

    TEST_CASE("Each mark's pass runs until the next mark") {
        // 1000 ticks per second: one tick is 1 ms
        const uint32_t marks[] = {P(RenderPass::Scene), P(RenderPass::Tonemap), P(RenderPass::Outline),
                                  P(RenderPass::DebugLines), kPassMarkEnd};
        const uint64_t ticks[] = {100, 105, 106, 108, 109};
        float          ms[kRenderPassCount] = {};
        SumPassTimes(marks, ticks, 5, 1000, ms);
        CHECK(ms[P(RenderPass::Scene)] == doctest::Approx(5.f));
        CHECK(ms[P(RenderPass::Tonemap)] == doctest::Approx(1.f));
        CHECK(ms[P(RenderPass::Outline)] == doctest::Approx(2.f));
        CHECK(ms[P(RenderPass::DebugLines)] == doctest::Approx(1.f));
        CHECK(ms[P(RenderPass::DebugText)] == 0.f);
    }

    TEST_CASE("Two views add up per pass, and the gap between them counts for nothing") {
        const uint32_t marks[] = {P(RenderPass::Scene), P(RenderPass::Tonemap), kPassMarkEnd,
                                  P(RenderPass::Scene), P(RenderPass::Tonemap), kPassMarkEnd};
        const uint64_t ticks[] = {0, 4, 5, 50, 53, 54}; // 45 ticks between the views
        float          ms[kRenderPassCount] = {};
        SumPassTimes(marks, ticks, 6, 1000, ms);
        CHECK(ms[P(RenderPass::Scene)] == doctest::Approx(7.f));
        CHECK(ms[P(RenderPass::Tonemap)] == doctest::Approx(2.f));
    }

    TEST_CASE("Switching back to a pass adds to it") {
        const uint32_t marks[] = {P(RenderPass::DebugLines), P(RenderPass::DebugText), P(RenderPass::DebugLines),
                                  kPassMarkEnd};
        const uint64_t ticks[] = {0, 2, 3, 7};
        float          ms[kRenderPassCount] = {};
        SumPassTimes(marks, ticks, 4, 1000, ms);
        CHECK(ms[P(RenderPass::DebugLines)] == doctest::Approx(6.f));
        CHECK(ms[P(RenderPass::DebugText)] == doctest::Approx(1.f));
    }

    TEST_CASE("Backwards timestamps, unknown passes and no frequency add nothing") {
        const uint32_t marks[] = {P(RenderPass::Scene), 99u, kPassMarkEnd};
        const uint64_t ticks[] = {10, 5, 20};
        float          ms[kRenderPassCount] = {};
        SumPassTimes(marks, ticks, 3, 1000, ms);
        for (const float value : ms) CHECK(value == 0.f);

        const uint32_t ok[]   = {P(RenderPass::Scene), kPassMarkEnd};
        const uint64_t okT[]  = {0, 10};
        SumPassTimes(ok, okT, 2, 0, ms);
        CHECK(ms[0] == 0.f);
        SumPassTimes(nullptr, okT, 2, 1000, ms);
        SumPassTimes(ok, okT, 1, 1000, ms); // one mark: no interval
        CHECK(ms[0] == 0.f);
    }

    TEST_CASE("Ticks convert with the GPU's frequency") {
        const uint32_t marks[] = {P(RenderPass::Scene), kPassMarkEnd};
        const uint64_t ticks[] = {0, 25000000}; // a quarter second at 100 MHz
        float          ms[kRenderPassCount] = {};
        SumPassTimes(marks, ticks, 2, 100000000, ms);
        CHECK(ms[0] == doctest::Approx(250.f));
    }

    TEST_CASE("A pass mark always leaves room for its view's end mark") {
        CHECK(PassMarkFits(0, P(RenderPass::Scene)));
        CHECK(PassMarkFits(kMaxPassMarks - 2, P(RenderPass::Scene)));
        CHECK_FALSE(PassMarkFits(kMaxPassMarks - 1, P(RenderPass::Scene)));
        CHECK(PassMarkFits(kMaxPassMarks - 1, kPassMarkEnd));
        CHECK_FALSE(PassMarkFits(kMaxPassMarks, kPassMarkEnd));
    }

    TEST_CASE("The average covers the frames so far, then the last 30") {
        PassTimingAverager averager;
        CHECK(averager.Average().frames == 0);

        float ms[kRenderPassCount] = {};
        ms[0] = 2.f;
        averager.Add(ms, 4.f);
        ms[0] = 4.f;
        averager.Add(ms, 6.f);
        PassTimings t = averager.Average();
        CHECK(t.frames == 2);
        CHECK(t.Of(RenderPass::Scene) == doctest::Approx(3.f));
        CHECK(t.frameMs == doctest::Approx(5.f));

        // 30 more frames of 10 ms push the first two out
        ms[0] = 10.f;
        for (uint32_t i = 0; i < PassTimingAverager::kWindow; ++i) averager.Add(ms, 10.f);
        t = averager.Average();
        CHECK(t.frames == PassTimingAverager::kWindow);
        CHECK(t.Of(RenderPass::Scene) == doctest::Approx(10.f));

        averager.Reset();
        CHECK(averager.Average().frames == 0);
    }

    TEST_CASE("Every pass has a label") {
        for (uint32_t i = 0; i < kRenderPassCount; ++i)
            CHECK(std::string(RenderPassLabel(static_cast<RenderPass>(i))) != "Unknown");
    }
}