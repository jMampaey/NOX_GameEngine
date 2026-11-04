#include <doctest/doctest.h>
#include "billboard_layout.hpp"
#include "i_renderer.hpp"
#include "module_loader.hpp"
#include "support/stub_renderer.hpp"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

// ── Billboards (roadmap: Editor billboards & light gizmos, step 1) ─────────
// The CPU half of DrawBillboards (billboard_layout.hpp: pixel rects, instances,
// the budget), the RecordingRenderer, and the real renderer's safety without
// a window. The GPU path itself is checked by eye in the Scene view.

using namespace nox::render;

namespace {
    Billboard MakeBillboard(const vec3& position, const float size = 32.f) {
        Billboard b;
        b.position   = position;
        b.sizePixels = size;
        return b;
    }
}

TEST_SUITE("Billboards") {

    TEST_CASE("An even size is centred on the anchor") {
        float r[4];
        BillboardPixelRect(32.f, r);
        CHECK(r[0] == -16.f);
        CHECK(r[1] == -16.f);
        CHECK(r[2] == 16.f);
        CHECK(r[3] == 16.f);
    }

    TEST_CASE("An odd size keeps whole pixels and the anchor pixel inside") {
        float r[4];
        BillboardPixelRect(31.f, r);
        CHECK(r[2] - r[0] == 31.f);
        CHECK(r[3] - r[1] == 31.f);
        CHECK(r[0] == std::floor(r[0]));
        CHECK(r[0] <= 0.f);
        CHECK(r[2] > 0.f);
    }

    TEST_CASE("Sizes are rounded and clamped") {
        CHECK(BillboardEdgePixels(31.6f) == 32.f);
        CHECK(BillboardEdgePixels(0.f) == 1.f);
        CHECK(BillboardEdgePixels(-5.f) == 1.f);
        CHECK(BillboardEdgePixels(std::numeric_limits<float>::quiet_NaN()) == 1.f);
        CHECK(BillboardEdgePixels(10000.f) == kMaxBillboardPixels);
    }

    TEST_CASE("Instances copy position, tint, rect and UVs") {
        Billboard b = MakeBillboard({1.f, 2.f, 3.f}, 24.f);
        b.uvRect    = {0.25f, 0.5f, 0.5f, 0.75f};
        b.tint      = {1.f, 0.5f, 0.25f, 0.8f};

        BillboardInstance out[1];
        REQUIRE(BuildBillboardInstances(&b, 1, out, 1) == 1);
        CHECK(out[0].anchor[0] == 1.f);
        CHECK(out[0].anchor[2] == 3.f);
        CHECK(out[0].tint[1] == 0.5f);
        CHECK(out[0].tint[3] == doctest::Approx(0.8f));
        CHECK(out[0].rect[0] == -12.f);
        CHECK(out[0].rect[2] == 12.f);
        CHECK(out[0].uv[0] == 0.25f);
        CHECK(out[0].uv[3] == 0.75f);
    }

    TEST_CASE("Non-finite positions and invisible tints are skipped") {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        std::vector<Billboard> items = {
            MakeBillboard({nan, 0.f, 0.f}),
            MakeBillboard({0.f, inf, 0.f}),
            MakeBillboard({0.f, 0.f, 0.f}),
            MakeBillboard({5.f, 0.f, 0.f}),
        };
        items[2].tint.w = 0.f;

        BillboardInstance out[4];
        REQUIRE(BuildBillboardInstances(items.data(), 4, out, 4) == 1);
        CHECK(out[0].anchor[0] == 5.f);
    }

    TEST_CASE("Tint alpha above 1 is clamped") {
        Billboard b = MakeBillboard({0.f, 0.f, 0.f});
        b.tint.w    = 3.f;
        BillboardInstance out[1];
        REQUIRE(BuildBillboardInstances(&b, 1, out, 1) == 1);
        CHECK(out[0].tint[3] == 1.f);
    }

    TEST_CASE("Items past the budget are dropped") {
        std::vector<Billboard> items(10, MakeBillboard({0.f, 0.f, 0.f}));
        BillboardInstance      out[10];
        CHECK(BuildBillboardInstances(items.data(), 10, out, 4) == 4);
        CHECK(BuildBillboardInstances(items.data(), 10, out, 0) == 0);
        CHECK(BuildBillboardInstances(nullptr, 10, out, 10) == 0);
        CHECK(BuildBillboardInstances(items.data(), 10, nullptr, 10) == 0);
    }

    TEST_CASE("Hidden alpha is clamped to 0-1") {
        CHECK(ClampHiddenAlpha(0.35f) == doctest::Approx(0.35f));
        CHECK(ClampHiddenAlpha(-1.f) == 0.f);
        CHECK(ClampHiddenAlpha(2.f) == 1.f);
        CHECK(ClampHiddenAlpha(std::numeric_limits<float>::quiet_NaN()) == 0.f);
    }

    TEST_CASE("Billboards have their own pass in the timings") {
        CHECK(std::string(RenderPassLabel(RenderPass::Billboards)) == "Billboards");
        CHECK(static_cast<uint32_t>(RenderPass::DepthPrepass) + 1 == kRenderPassCount);
    }

    TEST_CASE("RecordingRenderer records billboard calls with copied items") {
        RecordingRenderer renderer;
        std::vector<Billboard> items = {MakeBillboard({1.f, 0.f, 0.f}), MakeBillboard({2.f, 0.f, 0.f}, 48.f)};
        renderer.DrawBillboards(7, items.data(), 2, 0.35f);
        renderer.DrawBillboards(7, nullptr, 2, 0.35f);      // ignored
        renderer.DrawBillboards(7, items.data(), 0, 0.35f); // ignored
        items.clear(); // the renderer kept its own copy

        REQUIRE(renderer.billboards.size() == 1);
        CHECK(renderer.billboards[0].texture == 7);
        CHECK(renderer.billboards[0].hiddenAlpha == doctest::Approx(0.35f));
        REQUIRE(renderer.billboards[0].items.size() == 2);
        CHECK(renderer.billboards[0].items[1].position.x == 2.f);
        CHECK(renderer.billboards[0].items[1].sizePixels == 48.f);
    }

    TEST_CASE("DrawBillboards before Init does not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        const Billboard b = MakeBillboard({0.f, 1.f, 0.f});
        renderer->DrawBillboards(0, &b, 1, 0.35f);
        renderer->DrawBillboards(INVALID_TEXTURE, &b, 1, 0.35f);
        renderer->DrawBillboards(0, nullptr, 1, 0.35f);

        f.Destroy(renderer);
    }
}