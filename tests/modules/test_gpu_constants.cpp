#include <doctest/doctest.h>
#include "gpu_constants.hpp"
#include "math.hpp"

#include <cstddef>

// ── GPU constants (roadmap: Lighting, step 1) ──────────────────────────────
// The CPU side of mesh_shader.hlsl's constant buffers: the layout HLSL
// expects, and the values the renderer writes for a camera and a draw.

using nox::render::DrawConstants;
using nox::render::FrameConstants;
using nox::render::MakeDrawConstants;
using nox::render::MakeFrameConstants;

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
        // cbuffer Frame : register(b0) - three float4x4, then float3 + pad
        CHECK(offsetof(FrameConstants, view) == 0);
        CHECK(offsetof(FrameConstants, proj) == 64);
        CHECK(offsetof(FrameConstants, viewProj) == 128);
        CHECK(offsetof(FrameConstants, cameraPosition) == 192);
        CHECK(sizeof(FrameConstants) == 208);

        // cbuffer Draw : register(b1) - two float4x4, then uint + uint3 pad
        CHECK(offsetof(DrawConstants, world) == 0);
        CHECK(offsetof(DrawConstants, normalMatrix) == 64);
        CHECK(offsetof(DrawConstants, tint) == 128);
        CHECK(sizeof(DrawConstants) == 144);

        // Both fit one 256-byte CBV slot
        CHECK(sizeof(FrameConstants) <= 256);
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