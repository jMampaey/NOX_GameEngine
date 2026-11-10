#include <doctest/doctest.h>
#include "mesh_draw_queue.hpp"

// ── Skinned bounds (Skeletal animation step 4, D11) ────────────────────────
// The box DrawMesh culls a skinned draw with: the bind box's corners moved by
// every joint. Plain maths, no GPU.

namespace {

    mat4 Identity() {
        mat4 m = {};
        m.m[0][0] = m.m[1][1] = m.m[2][2] = m.m[3][3] = 1.f;
        return m;
    }

    mat4 Translation(const float x, const float y, const float z) {
        mat4 m    = Identity();
        m.m[3][0] = x;
        m.m[3][1] = y;
        m.m[3][2] = z;
        return m;
    }

} // namespace

TEST_SUITE("Renderer - skinned bounds") {

    TEST_CASE("No joints gives the bind bounds") {
        vec3 mn, mx;
        nox::render::SkinnedBounds({-1.f, 0.f, -1.f}, {1.f, 2.f, 1.f}, nullptr, 0, &mn, &mx);
        CHECK(mn.y == 0.f);
        CHECK(mx.y == 2.f);
    }

    TEST_CASE("Identity joints keep the bind bounds") {
        const mat4 joints[2] = {Identity(), Identity()};
        vec3       mn, mx;
        nox::render::SkinnedBounds({-1.f, 0.f, -1.f}, {1.f, 2.f, 1.f}, joints, 2, &mn, &mx);
        CHECK(mn.x == -1.f);
        CHECK(mx.x == 1.f);
        CHECK(mx.y == 2.f);
    }

    TEST_CASE("Moved joints grow the box to cover every one of them") {
        const mat4 joints[2] = {Identity(), Translation(3.f, 0.f, 0.f)};
        vec3       mn, mx;
        nox::render::SkinnedBounds({-1.f, 0.f, -1.f}, {1.f, 2.f, 1.f}, joints, 2, &mn, &mx);
        CHECK(mn.x == -1.f);
        CHECK(mx.x == 4.f);  // 1 + 3
        CHECK(mn.z == -1.f);
    }

    TEST_CASE("A rotated joint is covered: 90 degrees about Y swaps X and Z") {
        mat4 rotation    = Identity(); // row vectors: x' = -z, z' = x
        rotation.m[0][0] = 0.f;
        rotation.m[0][2] = 1.f;
        rotation.m[2][0] = -1.f;
        rotation.m[2][2] = 0.f;
        vec3 mn, mx;
        nox::render::SkinnedBounds({0.f, 0.f, 0.f}, {2.f, 1.f, 0.5f}, &rotation, 1, &mn, &mx);
        CHECK(mn.x == doctest::Approx(-0.5f));
        CHECK(mx.x == doctest::Approx(0.f));
        CHECK(mx.z == doctest::Approx(2.f));
    }
}