#include <doctest/doctest.h>
#include "cascade_math.hpp"
#include "camera_math.hpp"
#include "i_renderer.hpp"
#include "math.hpp"
#include "mesh_draw_queue.hpp"
#include "module_loader.hpp"
#include "render_passes.hpp"
#include "d3d12/d3d12_renderer_internal.hpp"

#include <initializer_list>
#include <string>

// ── Shadow pass (roadmap: Shadows, step 3) ─────────────────────────────────
// The CPU half of the shadow pass: what DrawMesh queues (visible, shadow-only
// or nothing), the queue's per-cascade caster bookkeeping, the Shadows timing
// pass, and the real renderer's safety without a window. The GPU pass itself
// is checked in PIX / RenderDoc and the Performance panel until step 4 makes
// the shadows visible.

using nox::render::ClassifyDraw;
using nox::render::Frustum;
using nox::render::DrawQueueing;
using nox::render::MeshDrawItem;
using nox::render::MeshDrawQueue;

namespace {

    // An item the queue accepts: every address set
    MeshDrawItem Item(const MeshHandle mesh, const bool visible, const uint32_t cascades) {
        MeshDrawItem item;
        item.mesh           = mesh;
        item.indexCount     = 3;
        item.frameConstants = 0x1000;
        item.pointLights    = 0x2000;
        item.drawConstants  = 0x3000;
        item.visible        = visible;
        item.shadowCascades = cascades;
        return item;
    }

} // namespace

TEST_SUITE("Shadow pass - queuing") {

    TEST_CASE("ClassifyDraw: visible wins, otherwise a cascade bit makes it shadow-only") {
        CHECK(ClassifyDraw(true, 0) == DrawQueueing::Visible);
        CHECK(ClassifyDraw(true, 0b101) == DrawQueueing::Visible);
        CHECK(ClassifyDraw(false, 0b010) == DrawQueueing::ShadowOnly);
        CHECK(ClassifyDraw(false, 0) == DrawQueueing::Skip);
    }

    TEST_CASE("Items default to visible and casting nothing, as before shadows") {
        const MeshDrawItem item;
        CHECK(item.visible);
        CHECK(item.shadowCascades == 0);
    }

    TEST_CASE("An item neither visible nor casting is refused") {
        MeshDrawQueue queue;
        CHECK_FALSE(queue.Push(Item(1, false, 0)));
        CHECK(queue.Empty());
        CHECK(queue.Push(Item(1, false, 0b1)));
        CHECK(queue.Push(Item(2, true, 0)));
        CHECK(queue.Count() == 2);
    }

    TEST_CASE("Visible and caster counts, per cascade") {
        MeshDrawQueue queue;
        queue.Push(Item(1, true, 0b011));  // visible, casts into 0 and 1
        queue.Push(Item(2, false, 0b100)); // shadow-only, cascade 2
        queue.Push(Item(3, true, 0));      // visible, casts nothing (castShadows off)
        queue.Push(Item(4, false, 0b001)); // shadow-only, cascade 0

        CHECK(queue.VisibleCount() == 2);
        CHECK(queue.CasterCount(0) == 2);
        CHECK(queue.CasterCount(1) == 1);
        CHECK(queue.CasterCount(2) == 1);
        CHECK(queue.CasterCount(3) == 0);
        CHECK(queue.CasterCount(40) == 0); // out of range: nothing, no UB
        CHECK(queue.ShadowCascades() == 0b111);
    }

    TEST_CASE("Clear forgets the casters too") {
        MeshDrawQueue queue;
        queue.Push(Item(1, false, 0b1000));
        REQUIRE(queue.ShadowCascades() == 0b1000);
        queue.Clear();
        CHECK(queue.ShadowCascades() == 0);
        CHECK(queue.VisibleCount() == 0);
    }

    TEST_CASE("A refused item adds no cascade bits") {
        MeshDrawQueue queue;
        MeshDrawItem  broken = Item(1, true, 0b10);
        broken.drawConstants = 0; // ring was full
        CHECK_FALSE(queue.Push(broken));
        CHECK(queue.ShadowCascades() == 0);
    }
}

TEST_SUITE("Shadow pass - casters outside the camera") {
    // What DrawMesh does, end to end on the CPU: the camera frustum, the
    // cascades' caster volumes, ClassifyDraw

    struct Setup {
        mat4                         view;
        mat4                         proj;
        Frustum                      camera;
        nox::render::ShadowCascades  cascades;

        Setup() {
            // Camera at the origin, unrotated (looking down -Z); the sun straight down
            view     = CameraMath::ViewFromWorld(Math::TRS({0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}));
            proj     = CameraMath::Perspective(16.f / 9.f, 60.f, 0.1f, 1000.f);
            camera   = Frustum::FromViewProj(Math::MatMul(view, proj));
            cascades = nox::render::BuildShadowCascades(view, proj, {0.f, -1.f, 0.f}, {});
            REQUIRE(cascades.valid);
        }

        DrawQueueing Classify(const vec3& position, const bool castShadows = true) const {
            const vec3 lo{-0.5f, -0.5f, -0.5f}, hi{0.5f, 0.5f, 0.5f};
            const mat4 world   = Math::TRS(position, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
            const bool visible = camera.IntersectsBox(lo, hi, world);
            const uint32_t mask =
                castShadows ? nox::render::CascadeCasterMask(cascades, lo, hi, world) : 0u;
            return ClassifyDraw(visible, mask);
        }
    };

    TEST_CASE("In front of the camera: visible") {
        const Setup s;
        CHECK(s.Classify({0.f, 0.f, -10.f}) == DrawQueueing::Visible);
    }

    TEST_CASE("High above the view, out of sight, under the sun: shadow-only") {
        // Above the camera's top plane but between the sun and the ground in view
        const Setup s;
        CHECK(s.Classify({0.f, 40.f, -5.f}) == DrawQueueing::ShadowOnly);
    }

    TEST_CASE("castShadows off never queues shadow-only") {
        const Setup s;
        CHECK(s.Classify({0.f, 40.f, -5.f}, false) == DrawQueueing::Skip);
        CHECK(s.Classify({0.f, 0.f, -10.f}, false) == DrawQueueing::Visible); // still drawn
    }

    TEST_CASE("Far away to the side: skipped") {
        const Setup s;
        CHECK(s.Classify({500.f, 0.f, 0.f}) == DrawQueueing::Skip);
    }
}

TEST_SUITE("Shadow pass - timing") {

    TEST_CASE("Shadows is a new pass at the end, first in frame order") {
        CHECK(static_cast<uint32_t>(RenderPass::Shadows) == 8);
        CHECK(static_cast<uint32_t>(RenderPass::Shadows) + 1 == kRenderPassCount);
        CHECK(std::string(RenderPassLabel(RenderPass::Shadows)) == "Shadows");
        CHECK(kRenderPassFrameOrder[0] == RenderPass::Shadows);
        CHECK(kRenderPassFrameOrder[1] == RenderPass::DepthPrepass);
    }
}

TEST_SUITE("Shadow pass - renderer without a window") {

    TEST_CASE("Shadow settings and casters before Init do not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        ShadowSettings settings;
        settings.cascadeCount = 9; // clamped
        settings.resolution   = 3000;
        renderer->SetShadowSettings(settings);
        CHECK(renderer->GetShadowSettings().cascadeCount == 4);
        CHECK(renderer->GetShadowSettings().resolution == 2048);

        settings.enabled = false;
        renderer->SetShadowSettings(settings);
        CHECK_FALSE(renderer->GetShadowSettings().enabled);

        renderer->DrawMesh(0, Math::Identity(), {}, {}, true);
        renderer->DrawMesh(0, Math::Identity(), {}, {}, false);

        f.Destroy(renderer);
    }
}

TEST_SUITE("Shadow pass - rasterizer state (shadow-gap fix, 442d937)") {

    TEST_CASE("Casters draw both faces, so a box's far wall fills its silhouette") {
        const D3D12_RASTERIZER_DESC r = nox::render::d3d12::ShadowRasterizerState();
        CHECK(r.CullMode == D3D12_CULL_MODE_NONE);
        CHECK(r.FillMode == D3D12_FILL_MODE_SOLID);
    }

    TEST_CASE("The slope-scaled bias is clamped, so steep faces aren't pushed out of the map") {
        const D3D12_RASTERIZER_DESC r = nox::render::d3d12::ShadowRasterizerState();
        CHECK(r.SlopeScaledDepthBias == doctest::Approx(1.0f));
        CHECK(r.DepthBiasClamp == doctest::Approx(1.0e-4f));
        CHECK(r.DepthBiasClamp > 0.f); // 0 means "no clamp" in D3D12: the bug, back
        CHECK(r.DepthBias == 0);       // the constant part lives on the receiver, in texels
    }

    TEST_CASE("Depth clip is off, so casters between the light and the near plane still cast") {
        CHECK(nox::render::d3d12::ShadowRasterizerState().DepthClipEnable == FALSE);
    }
}