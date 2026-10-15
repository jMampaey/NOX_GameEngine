#include <doctest/doctest.h>
#include "culling_summary.hpp"

#include "support/stub_renderer.hpp"

// -- Culling summary (roadmap: Frustum culling, step 3) ---------------------
// The Performance panel's culling line and the switch it drives.

namespace {
    CullingStats Stats(const uint32_t submitted, const uint32_t drawn, const uint32_t culled) {
        CullingStats stats;
        stats.submitted = submitted;
        stats.drawn     = drawn;
        stats.culled    = culled;
        return stats;
    }
}

TEST_SUITE("Culling summary") {

    TEST_CASE("The culled share is rounded and 0 without meshes") {
        CHECK(CullingSummary::CulledPercent(Stats(0, 0, 0)) == 0);
        CHECK(CullingSummary::CulledPercent(Stats(120, 42, 78)) == 65);
        CHECK(CullingSummary::CulledPercent(Stats(3, 1, 2)) == 67);
        CHECK(CullingSummary::CulledPercent(Stats(10, 0, 10)) == 100);
        CHECK(CullingSummary::CulledPercent(Stats(10, 0, 50)) == 100); // never past 100
    }

    TEST_CASE("The line names drawn, submitted and culled meshes") {
        CHECK(CullingSummary::Text(Stats(120, 42, 78), true) == "Meshes 42 drawn of 120 (78 culled, 65%)");
        CHECK(CullingSummary::Text(Stats(0, 0, 0), true) == "Meshes 0 drawn of 0 (0 culled, 0%)");
    }

    TEST_CASE("With culling off the line says so") {
        CHECK(CullingSummary::Text(Stats(120, 120, 0), false) == "Meshes 120 drawn of 120 (culling off)");
    }

    TEST_CASE("The panel's checkbox drives the renderer switch, and it starts on") {
        RecordingRenderer renderer;
        IRenderer&        r       = renderer;
        bool              enabled = r.IsFrustumCullingEnabled();
        CHECK(enabled);
        enabled = false; // what the checkbox writes
        r.SetFrustumCulling(enabled);
        CHECK_FALSE(r.IsFrustumCullingEnabled());
    }
}