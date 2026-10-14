#include <doctest/doctest.h>
#include "i_renderer.hpp"
#include "module_loader.hpp"
#include "support/stub_renderer.hpp"

// ── Debug text through IRenderer (roadmap: Debug labels in the 3D view, step 2)
// The real renderer without a window: the new calls must be safe before Init
// and outside a view, like the other draw calls. The GPU path itself is
// checked by eye (Scene view, Game view, nox_game.exe --debug-draw).

TEST_SUITE("Renderer - debug text") {

    TEST_CASE("DrawDebugText before Init does not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        renderer->DrawDebugText({0.f, 1.f, 0.f}, "hello", {1.f, 1.f, 1.f}, false);
        renderer->DrawDebugText({0.f, 1.f, 0.f}, "hello", {1.f, 1.f, 1.f}, true);
        renderer->DrawDebugText({0.f, 1.f, 0.f}, nullptr, {1.f, 1.f, 1.f}, false);

        f.Destroy(renderer);
    }

    TEST_CASE("SetDebugTextScale before Init does not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        renderer->SetDebugTextScale(2.0f);
        renderer->SetDebugTextScale(0.0f);   // clamped
        renderer->SetDebugTextScale(100.0f); // clamped
        renderer->SetDebugTextScale(1.0f);

        f.Destroy(renderer);
    }

    TEST_CASE("RecordingRenderer records debug text calls") {
        RecordingRenderer renderer;
        renderer.DrawDebugText({1.f, 2.f, 3.f}, "Speed: 4.2", {1.f, 0.5f, 0.f}, true);
        renderer.DrawDebugText({0.f, 0.f, 0.f}, nullptr, {1.f, 1.f, 1.f}, false); // ignored
        renderer.SetDebugTextScale(1.5f);

        REQUIRE(renderer.texts.size() == 1);
        CHECK(renderer.texts[0].text == "Speed: 4.2");
        CHECK(renderer.texts[0].anchor.y == 2.f);
        CHECK(renderer.texts[0].color.y == 0.5f);
        CHECK(renderer.texts[0].depthTest);
        CHECK(renderer.debugTextScale == 1.5f);
    }
}