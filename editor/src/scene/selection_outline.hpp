#pragma once

#include <functional>
#include <vector>

#include "asset_id.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "types.hpp"

// ── SelectionOutline ───────────────────────────────────────────────────────
// The outline around the selected entity in the Scene view: the entity's own
// mesh plus every descendant's mesh, outlined as one shape (a selected parent
// outlines its whole hierarchy, like Unreal and Unity).
//
// Per frame, inside the Scene view (after the scene, before debug lines):
//
//   SelectionOutline::Draw(scene, resolveMesh, renderer, selected, style);
//
// The Game view never calls it.
namespace SelectionOutline {

    // Mesh asset → live mesh handle; INVALID_MESH if it isn't loaded
    using ResolveMeshFn = std::function<MeshHandle(const AssetID& mesh)>;

    struct Item {
        MeshHandle mesh;
        mat4       world;
    };

    // The meshes to outline for `selected` (itself + all descendants, depth
    // first), skipping entities without a mesh or whose mesh isn't loaded.
    // Empty for INVALID_ENTITY.
    std::vector<Item> Collect(IScene* scene, const ResolveMeshFn& resolveMesh, EntityID selected);

    // Collect + IRenderer::DrawOutline. Does nothing when there is nothing to
    // outline. Call between BeginView and EndView of the Scene view.
    void Draw(IScene* scene, const ResolveMeshFn& resolveMesh, IRenderer* renderer, EntityID selected,
              const OutlineStyle& style);

} // namespace SelectionOutline