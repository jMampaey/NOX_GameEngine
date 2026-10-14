#include <doctest/doctest.h>
#include "light_culling.hpp"
#include "camera_math.hpp"
#include "math.hpp"

#include <vector>

// -- Light culling (roadmap: Lighting, step 4) ------------------------------
// Which point lights a view gets: frustum test on each light's sphere, then
// the nearest kMaxPointLightsPerView. No GPU: real CameraMath matrices.

using nox::render::kMaxPointLightsPerView;
using nox::render::SelectPointLights;
using nox::render::SphereInFrustum;

namespace {
    // A camera at the origin looking down -Z (CameraMath's convention), 90
    // degrees vertical field of view, square, near 0.1, far 100
    struct Camera {
        vec3 position = {0.f, 0.f, 0.f};
        mat4 viewProj;

        Camera() {
            const mat4 world = Math::TRS(position, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
            viewProj         = Math::MatMul(CameraMath::ViewFromWorld(world), CameraMath::Perspective(1.f, 90.f, 0.1f, 100.f));
        }
    };

    PointLight Light(const vec3& position, const float range = 1.f, const float intensity = 1.f) {
        PointLight light;
        light.position  = position;
        light.range     = range;
        light.intensity = intensity;
        return light;
    }

    std::vector<PointLight> Select(const std::vector<PointLight>& lights, const uint32_t maxLights = kMaxPointLightsPerView) {
        const Camera            camera;
        std::vector<PointLight> out(lights.size() + 1);
        out.resize(SelectPointLights(lights.data(), static_cast<uint32_t>(lights.size()), camera.viewProj,
                                     camera.position, maxLights, out.data()));
        return out;
    }
}

TEST_SUITE("LightCulling") {

    TEST_CASE("A sphere in front of the camera is inside, one behind it is not") {
        const Camera camera;
        CHECK(SphereInFrustum(camera.viewProj, {0.f, 0.f, -10.f}, 1.f));
        CHECK_FALSE(SphereInFrustum(camera.viewProj, {0.f, 0.f, 10.f}, 1.f));
    }

    TEST_CASE("Spheres beside, above or past the far plane are outside") {
        const Camera camera;
        // 90 degrees: at 10 m ahead the frustum is 10 m to either side
        CHECK_FALSE(SphereInFrustum(camera.viewProj, {20.f, 0.f, -10.f}, 1.f));
        CHECK_FALSE(SphereInFrustum(camera.viewProj, {-20.f, 0.f, -10.f}, 1.f));
        CHECK_FALSE(SphereInFrustum(camera.viewProj, {0.f, 20.f, -10.f}, 1.f));
        CHECK_FALSE(SphereInFrustum(camera.viewProj, {0.f, 0.f, -150.f}, 1.f));
    }

    TEST_CASE("A sphere whose centre is outside but whose range reaches in is kept") {
        const Camera camera;
        // Centre 2 m outside the right edge at 10 m depth; range 5 m covers it
        CHECK_FALSE(SphereInFrustum(camera.viewProj, {12.f, 0.f, -10.f}, 0.5f));
        CHECK(SphereInFrustum(camera.viewProj, {12.f, 0.f, -10.f}, 5.f));
        // Behind the camera, but its light reaches into the view
        CHECK(SphereInFrustum(camera.viewProj, {0.f, 0.f, 2.f}, 5.f));
    }

    TEST_CASE("Only the visible lights are selected, in scene order") {
        const auto out = Select({Light({0.f, 0.f, -5.f}), Light({0.f, 0.f, 50.f}), Light({1.f, 0.f, -20.f})});
        REQUIRE(out.size() == 2);
        CHECK(out[0].position.z == -5.f);
        CHECK(out[1].position.z == -20.f);
    }

    TEST_CASE("Over the cap the nearest lights win") {
        std::vector<PointLight> lights;
        for (int i = 0; i < 10; ++i) lights.push_back(Light({0.f, 0.f, -2.f - 3.f * static_cast<float>(9 - i)}));
        // Farthest first in the input: the selection must still pick the 4 nearest
        const auto out = Select(lights, 4);
        REQUIRE(out.size() == 4);
        CHECK(out[0].position.z == -2.f);
        CHECK(out[1].position.z == -5.f);
        CHECK(out[2].position.z == -8.f);
        CHECK(out[3].position.z == -11.f);
    }

    TEST_CASE("The default cap is 64") {
        CHECK(kMaxPointLightsPerView == 64);
        std::vector<PointLight> lights;
        for (int i = 0; i < 100; ++i) lights.push_back(Light({0.f, 0.f, -1.f - 0.5f * static_cast<float>(i)}));
        const auto out = Select(lights);
        REQUIRE(out.size() == 64);
        CHECK(out.back().position.z == doctest::Approx(-1.f - 0.5f * 63.f)); // the 64 nearest
    }

    TEST_CASE("Equal distances keep the scene's order") {
        std::vector<PointLight> lights = {Light({-1.f, 0.f, -5.f}), Light({1.f, 0.f, -5.f}),
                                          Light({0.f, 1.f, -5.f})};
        lights[0].intensity = 1.f;
        lights[1].intensity = 2.f;
        lights[2].intensity = 3.f;
        const auto out = Select(lights, 2);
        REQUIRE(out.size() == 2);
        CHECK(out[0].intensity == 1.f);
        CHECK(out[1].intensity == 2.f);
    }

    TEST_CASE("Lights that can't light anything are skipped") {
        const auto out = Select({Light({0.f, 0.f, -5.f}, 0.f), Light({0.f, 0.f, -5.f}, 1.f, 0.f),
                                 Light({0.f, 0.f, -5.f}, -2.f), Light({0.f, 0.f, -5.f})});
        CHECK(out.size() == 1);
    }

    TEST_CASE("Null input, null output or no room selects nothing") {
        const Camera     camera;
        const PointLight light = Light({0.f, 0.f, -5.f});
        PointLight       out[4];
        CHECK(SelectPointLights(nullptr, 3, camera.viewProj, camera.position, 4, out) == 0);
        CHECK(SelectPointLights(&light, 1, camera.viewProj, camera.position, 4, nullptr) == 0);
        CHECK(SelectPointLights(&light, 1, camera.viewProj, camera.position, 0, out) == 0);
        CHECK(SelectPointLights(&light, 0, camera.viewProj, camera.position, 4, out) == 0);
    }
}