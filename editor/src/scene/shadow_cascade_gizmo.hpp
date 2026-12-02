#pragma once

#include "camera_gizmos.hpp"
#include "camera_math.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "lighting.hpp"
#include "render_system.hpp"

#include <cstdint>
#include <vector>

namespace nox::editor::Gizmos {

    // ── Shadow cascade bounds (roadmap: Shadows, step 5) ───────────────────
    // The boxes the Game camera's shadow cascades cover, drawn in the Scene
    // view when its Show menu asks for them: where each cascade starts and
    // ends and how wide it is, seen from outside. The renderer computes them
    // (IRenderer::GetShadowCascadeBounds) with the project's shadow settings,
    // so they are the cascades the Game view renders. Colours match the
    // Shadow Cascades view mode: red, green, blue, yellow.
    //
    // Header-only: a few lines around the renderer call.

    // inline const, not constexpr: vec3's constructor is not constexpr
    inline const vec3 kShadowCascadeColors[ShadowCascadeBounds::kMaxCascades] = {
        {1.f, 0.25f, 0.25f}, // 0: red
        {0.3f, 1.f, 0.3f},   // 1: green
        {0.3f, 0.5f, 1.f},   // 2: blue
        {1.f, 0.9f, 0.25f},  // 3: yellow
    };

    // Fills one line list per cascade (pairs of points) for the scene's
    // primary camera at `aspect` (the Game view's width / height; see
    // FrustumAspect) and its directional light.
    // Returns the number of cascades: 0 without a primary camera, a
    // directional light that casts shadows, or shadows in the project.
    inline uint32_t BuildShadowCascadeLines(IScene* scene, const IRenderer* renderer, const float aspect,
                                            std::vector<vec3> (&out)[ShadowCascadeBounds::kMaxCascades]) {
        for (auto& lines : out) lines.clear();
        if (!scene || !renderer) return 0;

        const EntityID camera = scene->GetPrimaryCamera();
        CameraDesc     desc;
        if (camera == INVALID_ENTITY || !scene->GetCamera(camera, &desc)) return 0;

        SceneLighting lighting;
        RenderSystem::CollectLighting(scene, nullptr, &lighting);
        if (!lighting.hasDirectional || !lighting.directionalCastShadows) return 0;

        mat4 world;
        scene->GetWorldTransform(camera, &world);
        ShadowCascadeBounds bounds;
        if (!renderer->GetShadowCascadeBounds(CameraMath::ViewFromWorld(world),
                                              CameraMath::Projection(desc, FrustumAspect(aspect)),
                                              lighting.directionalDirection, &bounds))
            return 0;

        for (uint32_t c = 0; c < bounds.count; ++c) {
            vec3 edges[24];
            const uint32_t n = bounds.BoxEdges(c, edges);
            out[c].assign(edges, edges + n);
        }
        return bounds.count;
    }

} // namespace nox::editor::Gizmos