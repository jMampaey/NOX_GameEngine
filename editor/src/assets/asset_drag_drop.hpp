#pragma once

#include "asset_id.hpp"
#include "picking.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

// ── Asset drag and drop (Phase 18, Step 4, Decision 7) ─────────────────────
//
// The ImGui payload "NOX_ASSETS" that Content Browser tiles carry, and the
// rules every drop target applies to it — kept free of ImGui so they can be
// tested. The ImGui side (source / target boilerplate) is in panel_utils.hpp.
//
// The payload is a fixed-size POD (ImGui copies payloads byte for byte):
// each dragged item's kind, AssetID (meshes and textures) and display name.
// Folders and scenes ride along with an invalid ID so a drop target can see
// the drag is mixed and refuse it; moves inside the browser use the browser's
// own list of dragged paths instead.

constexpr const char* kAssetPayloadType = "NOX_ASSETS";
constexpr uint32_t    kMaxDraggedAssets = 64; // a bigger selection drags its first 64

enum class DraggedKind : uint8_t {
    Folder,
    Mesh,
    Texture,
    Scene,
    Material, // same order as BrowserItemKind
};

struct DraggedAsset {
    AssetID     id;                 // meshes and textures; invalid otherwise
    DraggedKind kind = DraggedKind::Folder;
    char        name[47] = {};      // display name ("crate"), for new entities
};

struct AssetDragPayload {
    uint32_t     count = 0;
    DraggedAsset items[kMaxDraggedAssets] = {};
};

namespace AssetDragDrop {

    // Append an item; false (and nothing added) once the payload is full
    bool Add(AssetDragPayload& payload, DraggedKind kind, AssetID id, const char* name);

    // Inspector AssetID field: exactly one asset, of the field's type
    // (mesh, texture or material).
    // *outId receives it.
    bool AcceptsField(const AssetDragPayload& payload, AssetType fieldType, AssetID* outId);

    // Scene view: one or more meshes and NOTHING else (a scene, folder or
    // texture in the selection refuses the whole drop)
    bool AcceptsSceneView(const AssetDragPayload& payload);

    // Scene Tree entity: exactly one mesh. *outId receives it.
    bool AcceptsEntity(const AssetDragPayload& payload, AssetID* outId);

    // A material dropped ONTO an entity (Scene Tree row, or the entity under
    // the cursor in the Scene view): exactly one material. *outId receives it.
    bool AcceptsEntityMaterial(const AssetDragPayload& payload, AssetID* outId);

    // Where a Scene view drop lands, for a ray through the cursor:
    //   - hitDistance >= 0: on what the ray hit (an entity), at that distance
    //   - else on the ground plane y = 0, if the ray reaches it within maxGround
    //   - else fallback metres in front of the camera
    vec3 DropPoint(const Ray& ray, float hitDistance, float maxGround = 500.f, float fallback = 10.f);

    // count positions side by side along `right` (unit), centred on center,
    // spacing apart — several meshes dropped at once don't overlap
    std::vector<vec3> SpreadPositions(const vec3& center, const vec3& right, uint32_t count, float spacing);

    // The camera's horizontal right vector for a ray: perpendicular to the
    // ray's direction in the ground plane. Falls back to +X when looking
    // straight down or up.
    vec3 GroundRight(const Ray& ray);

} // namespace AssetDragDrop