#include <doctest/doctest.h>
#include "i_debug_draw.hpp"
#include "module_loader.hpp"
#include "support/stub_renderer.hpp"

#include <string>

// ── Debug draw labels (roadmap: Debug labels in the 3D view, step 3) ───────
// engine.debugdraw.dll against the RecordingRenderer: every visible label
// becomes one IRenderer::DrawDebugText call with its text, colour and depth
// flag, in every view of a frame, and ages once per Advance.

namespace {

// The real module, initialised with a fresh RecordingRenderer and enabled
struct LabelWorld {
    ScopedModule<IDebugDraw> module;
    RecordingRenderer        renderer;
    IDebugDraw*              debugDraw = nullptr;

    LabelWorld() {
        REQUIRE(module.Load("engine.debugdraw.dll", "CreateDebugDraw", "DestroyDebugDraw"));
        debugDraw = module.Create();
        REQUIRE(debugDraw != nullptr);
        REQUIRE(debugDraw->Init(&renderer, nullptr));
        debugDraw->GetSettings()->enabled = true;
    }
    ~LabelWorld() {
        if (debugDraw) {
            debugDraw->Shutdown();
            module.Destroy(debugDraw);
        }
    }
};

} // namespace

TEST_SUITE("DebugDrawLabels") {

    TEST_CASE("A label becomes one DrawDebugText with its text and colour") {
        LabelWorld w;
        w.debugDraw->DrawLabel({1.f, 2.f, 3.f}, "Speed: 4.2", {1.f, 0.5f, 0.f});
        w.debugDraw->Draw();

        REQUIRE(w.renderer.texts.size() == 1);
        const RecordingRenderer::TextCall& call = w.renderer.texts[0];
        CHECK(call.text == "Speed: 4.2");
        CHECK(call.anchor.x == 1.f);
        CHECK(call.anchor.y == 2.f);
        CHECK(call.anchor.z == 3.f);
        CHECK(call.color.x == 1.f);
        CHECK(call.color.y == 0.5f);
        CHECK(call.color.z == 0.f);
        CHECK_FALSE(call.depthTest); // the default: always visible
    }

    TEST_CASE("depthTest reaches the renderer") {
        LabelWorld w;
        w.debugDraw->DrawLabel({0.f, 0.f, 0.f}, "hidden behind walls", {1.f, 1.f, 1.f}, {.depthTest = true});
        w.debugDraw->DrawLabel({0.f, 0.f, 0.f}, "always on top", {1.f, 1.f, 1.f});
        w.debugDraw->Draw();

        REQUIRE(w.renderer.texts.size() == 2);
        CHECK(w.renderer.texts[0].depthTest);
        CHECK_FALSE(w.renderer.texts[1].depthTest);
    }

    TEST_CASE("X-ray draws depth-tested labels through geometry") {
        LabelWorld w;
        w.debugDraw->GetSettings()->customXRay = true;
        w.debugDraw->DrawLabel({0.f, 0.f, 0.f}, "x-ray", {1.f, 1.f, 1.f}, {.depthTest = true});
        w.debugDraw->Draw();

        REQUIRE(w.renderer.texts.size() == 1);
        CHECK_FALSE(w.renderer.texts[0].depthTest);
    }

    TEST_CASE("Labels off or debug draw off emits no text") {
        LabelWorld w;
        w.debugDraw->DrawLabel({0.f, 0.f, 0.f}, "a", {1.f, 1.f, 1.f}, {.duration = 10.f});

        w.debugDraw->GetSettings()->labels = false;
        w.debugDraw->Draw();
        CHECK(w.renderer.texts.empty());
        uint32_t count = 99;
        w.debugDraw->GetLabels(&count);
        CHECK(count == 0);

        w.debugDraw->GetSettings()->labels  = true;
        w.debugDraw->GetSettings()->enabled = false;
        w.debugDraw->Draw();
        CHECK(w.renderer.texts.empty());

        w.debugDraw->GetSettings()->enabled = true; // still queued: shown again
        w.debugDraw->Draw();
        CHECK(w.renderer.texts.size() == 1);
    }

    TEST_CASE("A one-frame label is drawn in every view, then expires") {
        LabelWorld w;
        w.debugDraw->DrawLabel({0.f, 0.f, 0.f}, "once", {1.f, 1.f, 1.f});

        w.debugDraw->Draw(); // Scene view
        w.debugDraw->Draw(); // Game view
        CHECK(w.renderer.texts.size() == 2);

        w.debugDraw->Advance(0.016f);
        w.renderer.texts.clear();
        w.debugDraw->Draw();
        CHECK(w.renderer.texts.empty());
    }

    TEST_CASE("A timed label ages once per Advance, not per view") {
        LabelWorld w;
        w.debugDraw->DrawLabel({0.f, 0.f, 0.f}, "timed", {1.f, 1.f, 1.f}, {.duration = 1.0f});

        for (int frame = 0; frame < 3; ++frame) { // 0.9 s over three frames, two views each
            w.debugDraw->Draw();
            w.debugDraw->Draw();
            w.debugDraw->Advance(0.3f);
        }
        w.renderer.texts.clear();
        w.debugDraw->Draw();
        CHECK(w.renderer.texts.size() == 1); // 0.1 s left

        w.debugDraw->Advance(0.2f);
        w.renderer.texts.clear();
        w.debugDraw->Draw();
        CHECK(w.renderer.texts.empty());
    }

    TEST_CASE("Long label text is cut to the label limit") {
        LabelWorld w;
        const std::string longText(DebugLabel::MAX_TEXT + 30, 'x');
        w.debugDraw->DrawLabel({0.f, 0.f, 0.f}, longText.c_str(), {1.f, 1.f, 1.f});
        w.debugDraw->Draw();

        REQUIRE(w.renderer.texts.size() == 1);
        CHECK(w.renderer.texts[0].text.size() == DebugLabel::MAX_TEXT - 1);
    }

    TEST_CASE("Clear removes queued labels") {
        LabelWorld w;
        w.debugDraw->DrawLabel({0.f, 0.f, 0.f}, "gone", {1.f, 1.f, 1.f}, {.duration = 5.f});
        w.debugDraw->Clear();
        w.debugDraw->Draw();
        CHECK(w.renderer.texts.empty());
    }
}