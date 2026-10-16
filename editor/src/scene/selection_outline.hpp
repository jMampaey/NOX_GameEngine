#pragma once

#include <functional>
#include <vector>

#include "asset_id.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "types.hpp"

// ── SelectionOutline ───────────────────────────────────────────────────────
// The outline around the selected entities in the Scene view: each one's
// own mesh plus every descendant's mesh, outlined as one shape (a selected
// parent outlines its whole hierarchy, like Unreal and Unity).
//
// Per frame, inside the Scene view (after the scene, before debug lines):
//
//   SelectionOutline::Draw(scene, resolveMesh, renderer, selection, style);
//
// The Game view never calls it.
//
// Multi-select (step 3): every selected entity is covered by one DrawOutline,
// and an entity reached twice (a selected parent and a selected child) is
// outlined once.
namespace SelectionOutline {

    // Mesh asset → live mesh handle; INVALID_MESH if it isn't loaded
    using ResolveMeshFn = std::function<MeshHandle(const AssetID& mesh)>;

    struct Item {
        MeshHandle mesh;
        mat4       world;
    };

    // The meshes to outline for the selection (each entity + all its
    // descendants, depth first, every entity once), skipping entities
    // without a mesh or whose mesh isn't loaded, and INVALID_ENTITY entries.
    std::vector<Item> Collect(IScene* scene, const ResolveMeshFn& resolveMesh, const std::vector<EntityID>& selection);

    // One entity: Collect(scene, resolveMesh, {selected}). Empty for INVALID_ENTITY.
    std::vector<Item> Collect(IScene* scene, const ResolveMeshFn& resolveMesh, EntityID selected);

    // Collect + IRenderer::DrawOutline (one call for the whole selection).
    // Does nothing when there is nothing to outline. Call between BeginView
    // and EndView of the Scene view.
    void Draw(IScene* scene, const ResolveMeshFn& resolveMesh, IRenderer* renderer,
              const std::vector<EntityID>& selection, const OutlineStyle& style);

    // One entity
    void Draw(IScene* scene, const ResolveMeshFn& resolveMesh, IRenderer* renderer, EntityID selected,
              const OutlineStyle& style);

} // namespace SelectionOutline