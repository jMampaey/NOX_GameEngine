#pragma once

#include "culling_stats.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

// -- Culling summary (Frustum culling, step 3) ------------------------------
// The Performance panel's "Culling" line, without ImGui, so engine.tests
// checks it (test_culling_summary.cpp).

namespace CullingSummary {

    /// The culled share of the submitted meshes, rounded, 0-100 (0 with none).
    inline uint32_t CulledPercent(const CullingStats& stats) {
        if (stats.submitted == 0) return 0;
        const uint64_t culled = stats.culled > stats.submitted ? stats.submitted : stats.culled;
        return static_cast<uint32_t>((culled * 100 + stats.submitted / 2) / stats.submitted);
    }

    /// "Meshes 42 drawn of 120 (78 culled, 65%)", or with culling off
    /// "Meshes 120 drawn of 120 (culling off)".
    inline std::string Text(const CullingStats& stats, const bool enabled) {
        char text[96];
        if (enabled)
            std::snprintf(text, sizeof(text), "Meshes %u drawn of %u (%u culled, %u%%)", stats.drawn, stats.submitted,
                          stats.culled, CulledPercent(stats));
        else
            std::snprintf(text, sizeof(text), "Meshes %u drawn of %u (culling off)", stats.drawn, stats.submitted);
        return text;
    }

} // namespace CullingSummary