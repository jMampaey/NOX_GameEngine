#include <doctest/doctest.h>
#include "gpu_constants.hpp"

// -- Depth prepass pipelines (roadmap: Depth prepass, step 2) ---------------
// Which depth-only and which shading pipeline each material takes, with the
// prepass on and off. The renderer picks its PSOs with exactly these
// functions (D3D12Renderer::RecordMeshPass).

using nox::render::DepthPipeline;
using nox::render::DepthPipelineFor;
using nox::render::MeshPipeline;
using nox::render::MeshPipelineFor;
using nox::render::ShadingPipeline;
using nox::render::ShadingPipelineFor;

namespace {
    const MaterialAlphaMode kBadMode = static_cast<MaterialAlphaMode>(7);
}

TEST_SUITE("Depth prepass pipelines") {

    TEST_CASE("In the prepass Mask materials clip and everything else has no pixel shader") {
        CHECK(DepthPipelineFor(MaterialAlphaMode::Mask) == DepthPipeline::Masked);
        CHECK(DepthPipelineFor(MaterialAlphaMode::Opaque) == DepthPipeline::Opaque);
        CHECK(DepthPipelineFor(Material{}.alphaMode) == DepthPipeline::Opaque); // the default material
    }

    TEST_CASE("A bad alpha mode is Opaque in the prepass too") {
        CHECK(DepthPipelineFor(kBadMode) == DepthPipeline::Opaque);
    }

    TEST_CASE("With the prepass every material shades with EQUAL, Mask included") {
        // Mask needs no clip: its cut-out pixels wrote no depth and fail EQUAL
        CHECK(ShadingPipelineFor(MaterialAlphaMode::Opaque, true) == ShadingPipeline::Equal);
        CHECK(ShadingPipelineFor(MaterialAlphaMode::Mask, true) == ShadingPipeline::Equal);
        CHECK(ShadingPipelineFor(kBadMode, true) == ShadingPipeline::Equal);
    }

    TEST_CASE("Without the prepass shading is exactly the single pass from before") {
        CHECK(ShadingPipelineFor(MaterialAlphaMode::Opaque, false) == ShadingPipeline::Opaque);
        CHECK(ShadingPipelineFor(MaterialAlphaMode::Mask, false) == ShadingPipeline::Masked);
        CHECK(ShadingPipelineFor(kBadMode, false) == ShadingPipeline::Opaque);
    }

    TEST_CASE("Without the prepass ShadingPipelineFor agrees with MeshPipelineFor for every mode") {
        for (uint32_t m = 0; m < 8; ++m) {
            const auto mode = static_cast<MaterialAlphaMode>(m);
            CAPTURE(m);
            const bool masked = MeshPipelineFor(mode) == MeshPipeline::Masked;
            CHECK(ShadingPipelineFor(mode, false) == (masked ? ShadingPipeline::Masked : ShadingPipeline::Opaque));
            // The prepass clips exactly the materials the single pass clips
            CHECK((DepthPipelineFor(mode) == DepthPipeline::Masked) == masked);
        }
    }
}