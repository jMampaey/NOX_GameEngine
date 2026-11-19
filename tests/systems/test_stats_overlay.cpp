#include <doctest/doctest.h>
#include "play_session.hpp"
#include "scene_manager.hpp"
#include "stats_overlay.hpp"

#include <cstring>
#include <string>
#include <vector>

// ── Stats overlay (nox_game.exe --stats / F3) ───────────────────────────────
// StatsOverlay on its own (the window and refresh run on the pushed frame
// times, so no clock is involved), then PlaySession's physics timing with a
// fake physics world.

namespace {

FrameStats Frame(const float cpuMs, const float gpuMs = 0.f) {
    FrameStats f;
    f.cpuMs = cpuMs;
    f.gpuMs = gpuMs;
    return f;
}

void PushFrames(StatsOverlay& overlay, const int count, const float cpuMs, const float gpuMs = 0.f) {
    for (int i = 0; i < count; ++i) overlay.Push(Frame(cpuMs, gpuMs));
}

struct StepPhysics : IPhysics {
    int      steps = 0;
    bool     Init(const vec3&) override { return true; }
    void     Shutdown() override {}
    void     Step(float) override { ++steps; }
    BodyID   CreateBody(const BodyDesc&) override { return INVALID_BODY; }
    void     DestroyBody(BodyID) override {}
    void     SetVelocity(BodyID, const vec3&) override {}
    void     GetTransform(BodyID, vec3*, vec3*) override {}
    void     SetTransform(BodyID, const vec3&, const vec3&) override {}
    void     SetGravity(const vec3&) override {}
    uint32_t GetDebugBodies(DebugBodyInfo*, uint32_t) override { return 0; }
    bool     RayCast(const vec3&, const vec3&, float, LayerMask, RayHit*) override { return false; }
    bool     SphereCast(const vec3&, const vec3&, float, float, LayerMask, RayHit*) override { return false; }
    CharacterID CreateCharacter(const CharacterDesc&) override { return INVALID_CHARACTER; }
    void     DestroyCharacter(CharacterID) override {}
    void     MoveCharacter(CharacterID, const vec3&, float) override {}
    void     GetCharacterState(CharacterID, CharacterState*) override {}
    void     SetCharacterPosition(CharacterID, const vec3&) override {}
};

} // namespace

TEST_SUITE("StatsOverlay") {
    TEST_CASE("Nothing shows before the first frame, and the first frame shows at once") {
        StatsOverlay overlay;
        for (uint32_t i = 0; i < StatsOverlay::kLineCount; ++i) CHECK(std::string(overlay.Line(i)).empty());
        CHECK(std::string(overlay.Line(StatsOverlay::kLineCount)).empty()); // out of range: empty, no crash

        overlay.Push(Frame(10.f, 4.f));
        CHECK(overlay.Shown().frames == 1);
        CHECK(overlay.Shown().fps == doctest::Approx(100.f));
        CHECK(std::string(overlay.Line(0)).find("FPS 100") == 0);
        CHECK(std::string(overlay.Line(1)).find("GPU 4.00 ms") == 0);
    }

    TEST_CASE("Steady frames give steady numbers over a half-second window") {
        StatsOverlay overlay;
        PushFrames(overlay, 200, 10.f, 5.f); // 2 s at 100 fps
        const StatsOverlay::Summary& s = overlay.Shown();
        CHECK(s.fps == doctest::Approx(100.f));
        CHECK(s.cpuMs == doctest::Approx(10.f));
        CHECK(s.cpuWorstMs == doctest::Approx(10.f));
        CHECK(s.gpuMs == doctest::Approx(5.f));
        CHECK(s.frames >= 49);
        CHECK(s.frames <= 51);
    }

    TEST_CASE("A spike shows as worst, barely moves the average, and leaves after the window") {
        StatsOverlay overlay;
        PushFrames(overlay, 100, 10.f);
        overlay.Push(Frame(40.f));
        PushFrames(overlay, 25, 10.f); // past the next refresh
        CHECK(overlay.Shown().cpuWorstMs == doctest::Approx(40.f));
        CHECK(overlay.Shown().cpuMs < 11.f);

        PushFrames(overlay, 100, 10.f); // a second later
        CHECK(overlay.Shown().cpuWorstMs == doctest::Approx(10.f));
    }

    TEST_CASE("The text only changes every quarter of a second") {
        StatsOverlay overlay;
        PushFrames(overlay, 26, 10.f); // refreshed at the 1st frame and again at 250 ms (the 26th)
        const std::string before = overlay.Line(0);
        const float       shown  = overlay.Shown().cpuMs;

        PushFrames(overlay, 5, 20.f); // 100 ms: no refresh yet
        CHECK(overlay.Shown().cpuMs == shown);
        CHECK(std::string(overlay.Line(0)) == before);

        PushFrames(overlay, 10, 20.f); // 300 ms in total: refreshed
        CHECK(overlay.Shown().cpuMs > shown);
    }

    TEST_CASE("Counts are the newest frame's; physics is averaged") {
        StatsOverlay overlay;
        FrameStats   f = Frame(10.f);
        f.physicsMs    = 2.f;
        f.physicsSteps = 1;
        f.drawCalls    = 300;
        f.culling      = {240, 180, 60};
        f.entities     = 166;
        f.bodies       = 38;
        for (int i = 0; i < 49; ++i) overlay.Push(f);
        f.physicsMs    = 4.f;
        f.physicsSteps = 2;
        f.drawCalls    = 312;
        for (int i = 0; i < 26; ++i) overlay.Push(f); // half of the window, and a refresh

        const StatsOverlay::Summary& s = overlay.Shown();
        CHECK(s.newest.drawCalls == 312);
        CHECK(s.physicsWorstMs == doctest::Approx(4.f));
        CHECK(s.physicsMs > 2.f);
        CHECK(s.physicsMs < 4.f);
        CHECK(s.stepsPerFrame > 1.f);
        CHECK(std::string(overlay.Line(3)) == "Draws 312   Meshes 180 / 240 (60 culled)");
        CHECK(std::string(overlay.Line(4)) == "Entities 166   Bodies 38");
    }

    TEST_CASE("No GPU time reads as a dash, and huge numbers still fit a line of debug text") {
        StatsOverlay overlay;
        FrameStats   f = Frame(1234.5f);
        f.physicsMs    = 999.99f;
        f.physicsSteps = 8;
        f.drawCalls    = 4000000000u;
        f.culling      = {4000000000u, 4000000000u, 4000000000u};
        f.entities     = 4000000000u;
        f.bodies       = 4000000000u;
        overlay.Push(f);
        CHECK(std::string(overlay.Line(1)) == "GPU -");
        for (uint32_t i = 0; i < StatsOverlay::kLineCount; ++i) CHECK(std::strlen(overlay.Line(i)) <= 63);
    }

    TEST_CASE("Reset forgets everything") {
        StatsOverlay overlay;
        PushFrames(overlay, 50, 40.f);
        overlay.Reset();
        CHECK(overlay.Shown().frames == 0);
        CHECK(std::string(overlay.Line(0)).empty());
        overlay.Push(Frame(10.f));
        CHECK(overlay.Shown().fps == doctest::Approx(100.f)); // nothing left of the 40 ms frames
    }
}

TEST_SUITE("PlaySession - physics time") {
    TEST_CASE("Each frame reports its own physics steps and time") {
        StepPhysics  physics;
        SceneManager scene;
        PlaySession  session;
        session.SetPhysicsSettings({0.f, -9.8f, 0.f}, 120);

        session.Tick(1.f / 60.f, nullptr);
        CHECK(session.LastPhysicsSteps() == 0); // not active yet
        CHECK(session.LastPhysicsMs() == 0.f);

        session.Begin(&scene, &physics);
        session.Tick(1.f / 60.f, nullptr);
        CHECK(session.LastPhysicsSteps() == 2); // 120 Hz at 60 fps
        CHECK(session.LastPhysicsMs() >= 0.f);
        CHECK(physics.steps == 2);

        session.Tick(0.f, nullptr); // a frame without a step
        CHECK(session.LastPhysicsSteps() == 0);
        CHECK(session.LastPhysicsMs() == 0.f);

        session.StepOnce(nullptr);
        CHECK(session.LastPhysicsSteps() == 1);
    }
}