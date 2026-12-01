#include <doctest/doctest.h>
#include "d3d12/d3d12_renderer_internal.hpp"
#include "debug_line_budget.hpp"
#include "d3d12/d3d12_renderer_types.hpp"
#include "i_renderer.hpp"
#include "module_loader.hpp"

// ── DrawDebugLines (review 2026-11-25, fix 6) ──────────────────────────────
// What the real renderer's DrawDebugLines decides, without a GPU:
//   - how many points of a call fit the frame's shared line buffer
//     (DebugLinePointsToDraw, debug_line_budget.hpp)
//   - the depth state of its two PSOs (DebugLineDepthState,
//     d3d12_renderer_internal.hpp)
// and that the real renderer takes bad calls safely before Init.

using nox::render::DebugLinePointsToDraw;

TEST_SUITE("Debug lines - frame budget") {

    TEST_CASE("A call that fits is drawn whole") {
        CHECK(DebugLinePointsToDraw(10, 0, 100) == 10);
        CHECK(DebugLinePointsToDraw(10, 90, 100) == 10); // exactly fills the budget
    }

    TEST_CASE("Whole segments only: a trailing odd point is dropped") {
        CHECK(DebugLinePointsToDraw(3, 0, 100) == 2);
        CHECK(DebugLinePointsToDraw(1, 0, 100) == 0);
    }

    TEST_CASE("A call past the budget is cut to what is left, still whole segments") {
        CHECK(DebugLinePointsToDraw(10, 96, 100) == 4);
        CHECK(DebugLinePointsToDraw(10, 95, 100) == 4); // 5 left: never half a segment
        CHECK(DebugLinePointsToDraw(10, 99, 100) == 0);
    }

    TEST_CASE("A full or overfull budget draws nothing") {
        CHECK(DebugLinePointsToDraw(10, 100, 100) == 0);
        CHECK(DebugLinePointsToDraw(10, 150, 100) == 0); // used past budget: no underflow
        CHECK(DebugLinePointsToDraw(0, 0, 100) == 0);
        CHECK(DebugLinePointsToDraw(10, 0, 0) == 0);
    }

    TEST_CASE("Several calls in a frame never use more than the budget") {
        uint32_t used = 0;
        for (const uint32_t call : {40u, 33u, 50u, 7u, 100u}) {
            const uint32_t drawn = DebugLinePointsToDraw(call, used, 100);
            CHECK(drawn % 2 == 0);
            used += drawn;
            CHECK(used <= 100);
        }
        // 40 + 32 (33, odd point dropped) + 28 (cut to what is left) = 100: full
        CHECK(used == 100);
        CHECK(DebugLinePointsToDraw(2, used, 100) == 0);
    }

    TEST_CASE("The real budget is whole segments") {
        CHECK(MAX_DEBUG_LINE_VERTS % 2 == 0);
    }
}

TEST_SUITE("Debug lines - pipelines") {

    TEST_CASE("Depth off: always visible, writes nothing") {
        const D3D12_DEPTH_STENCIL_DESC d = nox::render::d3d12::DebugLineDepthState(false);
        CHECK(d.DepthEnable == FALSE);
        CHECK(d.DepthWriteMask == D3D12_DEPTH_WRITE_MASK_ZERO);
    }

    TEST_CASE("Depth tested: hidden behind meshes with the mesh PSO's test, writes nothing") {
        const D3D12_DEPTH_STENCIL_DESC d = nox::render::d3d12::DebugLineDepthState(true);
        CHECK(d.DepthEnable == TRUE);
        CHECK(d.DepthFunc == D3D12_COMPARISON_FUNC_LESS_EQUAL);
        CHECK(d.DepthWriteMask == D3D12_DEPTH_WRITE_MASK_ZERO); // lines never hide each other
    }

    TEST_CASE("The two states differ only in the depth test") {
        const auto off = nox::render::d3d12::DebugLineDepthState(false);
        const auto on  = nox::render::d3d12::DebugLineDepthState(true);
        CHECK(off.DepthEnable != on.DepthEnable);
        CHECK(off.StencilEnable == on.StencilEnable);
        CHECK(off.DepthWriteMask == on.DepthWriteMask);
    }
}

TEST_SUITE("Debug lines - real renderer") {

    TEST_CASE("DrawDebugLines before Init does not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        const vec3 points[3] = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {2.f, 0.f, 0.f}}; // odd count too
        for (const bool depth : {false, true}) {
            renderer->DrawDebugLines(points, 3, {1.f, 0.f, 0.f}, depth);
            renderer->DrawDebugLines(points, 0, {1.f, 0.f, 0.f}, depth);
            renderer->DrawDebugLines(nullptr, 2, {1.f, 0.f, 0.f}, depth);
        }
        f.Destroy(renderer);
    }
}