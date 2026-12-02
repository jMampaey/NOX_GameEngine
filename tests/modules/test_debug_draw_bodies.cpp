#include <doctest/doctest.h>
#include "i_debug_draw.hpp"
#include "module_loader.hpp"
#include "support/stub_renderer.hpp"

#include <cmath>

// ── IDebugDraw::DrawBodies (roadmap: Demo scene, step 0) ───────────────────
// engine.debugdraw.dll against the RecordingRenderer: colliders handed in
// are drawn at once, one line list each, in the overlay's colours, whatever
// the settings say (the editor decides what to show).

namespace {

struct BodiesWorld {
    ScopedModule<IDebugDraw> module;
    RecordingRenderer        renderer;
    IDebugDraw*              debugDraw = nullptr;

    BodiesWorld() {
        REQUIRE(module.Load("engine.debugdraw.dll", "CreateDebugDraw", "DestroyDebugDraw"));
        debugDraw = module.Create();
        REQUIRE(debugDraw != nullptr);
        REQUIRE(debugDraw->Init(&renderer, nullptr));
    }
    ~BodiesWorld() {
        if (debugDraw) {
            debugDraw->Shutdown();
            module.Destroy(debugDraw);
        }
    }
};

DebugBodyInfo Box(const MotionType motion, const bool sensor = false) {
    DebugBodyInfo body;
    body.position    = {1.f, 2.f, 3.f};
    body.shape       = ShapeType::Box;
    body.halfExtents = {1.f, 0.5f, 2.f};
    body.motionType  = motion;
    body.sensor      = sensor;
    return body;
}

bool Same(const vec3& a, const vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

} // namespace

TEST_SUITE("DebugDrawBodies") {

    TEST_CASE("Each body is one line list in the overlay's colour, through geometry") {
        BodiesWorld         w;
        const DebugBodyInfo bodies[] = {Box(MotionType::Static), Box(MotionType::Dynamic)};
        w.debugDraw->DrawBodies(bodies, 2);

        REQUIRE(w.renderer.lines.size() == 2);
        CHECK(w.renderer.lines[0].points.size() == 24); // a box: 12 edges
        CHECK(Same(w.renderer.lines[0].color, w.debugDraw->GetPhysicsColor(ShapeType::Box, MotionType::Static)));
        CHECK(Same(w.renderer.lines[1].color, w.debugDraw->GetPhysicsColor(ShapeType::Box, MotionType::Dynamic)));
        CHECK_FALSE(w.renderer.lines[0].depthTest);

        // The box's corners: centre ± half-extents
        for (const vec3& p : w.renderer.lines[0].points) {
            CHECK(std::fabs(std::fabs(p.x - 1.f) - 1.f) < 1e-4f);
            CHECK(std::fabs(std::fabs(p.y - 2.f) - 0.5f) < 1e-4f);
            CHECK(std::fabs(std::fabs(p.z - 3.f) - 2.f) < 1e-4f);
        }
    }

    TEST_CASE("A sensor is yellow whatever its shape") {
        BodiesWorld         w;
        const DebugBodyInfo trigger = Box(MotionType::Static, true);
        w.debugDraw->DrawBodies(&trigger, 1);
        REQUIRE(w.renderer.lines.size() == 1);
        CHECK(Same(w.renderer.lines[0].color, {1.00f, 0.90f, 0.15f}));
    }

    TEST_CASE("Drawn with debug drawing off and nothing queued") {
        BodiesWorld w;
        w.debugDraw->GetSettings()->enabled = false;
        const DebugBodyInfo body = Box(MotionType::Static);
        w.debugDraw->DrawBodies(&body, 1);
        CHECK(w.renderer.lines.size() == 1);

        // Not queued: a later Draw adds nothing
        w.renderer.lines.clear();
        w.debugDraw->GetSettings()->enabled = true;
        w.debugDraw->Draw();
        CHECK(w.renderer.lines.empty());
    }

    TEST_CASE("Null or empty input draws nothing") {
        BodiesWorld w;
        w.debugDraw->DrawBodies(nullptr, 3);
        const DebugBodyInfo body = Box(MotionType::Static);
        w.debugDraw->DrawBodies(&body, 0);
        CHECK(w.renderer.lines.empty());
    }
}