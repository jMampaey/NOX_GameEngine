#include <doctest/doctest.h>
#include "mesh_culling.hpp"
#include "camera_math.hpp"
#include "i_renderer.hpp"
#include "math.hpp"

#include "support/stub_renderer.hpp"

// -- Mesh culling (roadmap: Frustum culling, step 2) ------------------------
// The renderer's DrawMesh culling decision and counters (MeshCuller, the
// same object D3D12Renderer uses), and the toggle on RecordingRenderer.
// No GPU: real CameraMath matrices.

using nox::render::MeshCuller;

namespace {
    // A camera at the origin looking down -Z, 90 degrees, square, near 0.1, far 100
    mat4 CameraViewProj(const vec3& position = {0.f, 0.f, 0.f}, const vec3& euler = {0.f, 0.f, 0.f}) {
        const mat4 world = Math::TRS(position, euler, {1.f, 1.f, 1.f});
        return Math::MatMul(CameraMath::ViewFromWorld(world), CameraMath::Perspective(1.f, 90.f, 0.1f, 100.f));
    }

    const vec3 kMin = {-0.5f, -0.5f, -0.5f};
    const vec3 kMax = {0.5f, 0.5f, 0.5f};

    mat4 At(const vec3& position) { return Math::TRS(position, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}); }

    const mat4 kInFront = At({0.f, 0.f, -10.f});
    const mat4 kBehind  = At({0.f, 0.f, 10.f});
}

TEST_SUITE("Mesh culling") {

    TEST_CASE("Culling is on by default") {
        const MeshCuller culler;
        CHECK(culler.Enabled());
    }

    TEST_CASE("A mesh in front is drawn and one behind the camera is culled") {
        MeshCuller culler;
        culler.SetViewProj(CameraViewProj());
        CHECK(culler.ShouldDraw(kMin, kMax, kInFront));
        CHECK_FALSE(culler.ShouldDraw(kMin, kMax, kBehind));

        const CullingStats& now = culler.CurrentFrame();
        CHECK(now.submitted == 2);
        CHECK(now.drawn == 1);
        CHECK(now.culled == 1);
    }

    TEST_CASE("With culling off every mesh is drawn and counted") {
        MeshCuller culler;
        culler.SetEnabled(false);
        culler.SetViewProj(CameraViewProj());
        CHECK(culler.ShouldDraw(kMin, kMax, kInFront));
        CHECK(culler.ShouldDraw(kMin, kMax, kBehind));
        CHECK(culler.CurrentFrame().submitted == 2);
        CHECK(culler.CurrentFrame().drawn == 2);
        CHECK(culler.CurrentFrame().culled == 0);

        culler.SetEnabled(true); // back on: applies to the next draw
        CHECK_FALSE(culler.ShouldDraw(kMin, kMax, kBehind));
    }

    TEST_CASE("Before a camera is set nothing is culled") {
        MeshCuller culler;
        CHECK(culler.ShouldDraw(kMin, kMax, kBehind));
    }

    TEST_CASE("A new view forgets the previous view's camera") {
        MeshCuller culler;
        culler.SetViewProj(CameraViewProj());
        CHECK_FALSE(culler.ShouldDraw(kMin, kMax, kBehind));
        culler.ResetView();
        CHECK(culler.ShouldDraw(kMin, kMax, kBehind)); // no camera yet in this view
    }

    TEST_CASE("Each view culls against its own camera, and the frame counts add up") {
        MeshCuller culler;
        culler.BeginFrame();

        // View 1 looks down -Z: the mesh in front is drawn, the one behind culled
        culler.ResetView();
        culler.SetViewProj(CameraViewProj());
        CHECK(culler.ShouldDraw(kMin, kMax, kInFront));
        CHECK_FALSE(culler.ShouldDraw(kMin, kMax, kBehind));

        // View 2 is turned around: the other way round
        culler.ResetView();
        culler.SetViewProj(CameraViewProj({0.f, 0.f, 0.f}, {0.f, 180.f, 0.f}));
        CHECK_FALSE(culler.ShouldDraw(kMin, kMax, kInFront));
        CHECK(culler.ShouldDraw(kMin, kMax, kBehind));

        culler.BeginFrame();
        CullingStats last;
        REQUIRE(culler.LastFrame(&last));
        CHECK(last.submitted == 4);
        CHECK(last.drawn == 2);
        CHECK(last.culled == 2);
    }

    TEST_CASE("Stats are per frame: BeginFrame closes one and starts the next") {
        MeshCuller culler;
        CullingStats last;
        CHECK_FALSE(culler.LastFrame(&last)); // nothing finished yet
        CHECK(last.submitted == 0);

        culler.BeginFrame();
        culler.SetViewProj(CameraViewProj());
        culler.ShouldDraw(kMin, kMax, kBehind);
        culler.BeginFrame();
        REQUIRE(culler.LastFrame(&last));
        CHECK(last.culled == 1);
        CHECK(culler.CurrentFrame().submitted == 0);

        culler.BeginFrame(); // an empty frame
        REQUIRE(culler.LastFrame(&last));
        CHECK(last.submitted == 0);
    }

    TEST_CASE("A new frame starts without a camera") {
        MeshCuller culler;
        culler.SetViewProj(CameraViewProj());
        culler.BeginFrame();
        CHECK(culler.ShouldDraw(kMin, kMax, kBehind));
    }

    TEST_CASE("RecordingRenderer records the switch and culls nothing") {
        RecordingRenderer renderer;
        IRenderer&        r = renderer;
        CHECK(r.IsFrustumCullingEnabled());
        r.SetFrustumCulling(false);
        CHECK_FALSE(r.IsFrustumCullingEnabled());
        CHECK(renderer.frustumCullingCalls == 1);

        r.SetFrustumCulling(true);
        r.SetCamera(CameraViewProj(), Math::Identity());
        r.DrawMesh(0, kBehind, {});
        CHECK(renderer.draws.size() == 1);

        CullingStats stats;
        CHECK_FALSE(r.GetCullingStats(&stats));
    }
}