#pragma once

#include "billboard.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

struct ComponentInfo;
struct IScene;

namespace nox::editor {
    class BillboardIconAtlas;

    // ── Scene view billboards (roadmap: Editor billboards & light gizmos, step 3)
    //
    // Which entities get a camera-facing icon in the Scene view, where, and
    // which icon. An entity qualifies when it has no nox.Mesh (a mesh is
    // visible already) and at least one component besides nox.Transform (a
    // plain empty gets no icon, like Unreal). The icon is the Scene Tree's
    // (EditorIcons::ForEntity), so lights and cameras come first.
    //
    // Scene view only: the Game view and nox_game.exe never draw these.

    enum class BillboardCategory : uint8_t {
        Light,  // nox.DirectionalLight, nox.PointLight, nox.Environment
        Camera, // nox.Camera, nox.ThirdPersonCamera
        Other,  // anything else, e.g. a game component on an empty
    };

    // Which categories are shown (the Scene view's Show menu, step 6)
    struct BillboardFilter {
        bool lights  = true;
        bool cameras = true;
        bool other   = true;

        [[nodiscard]] bool Shows(BillboardCategory category) const;
    };

    // One entity's billboard, before it becomes a renderer item
    struct EntityBillboard {
        EntityID          entity   = INVALID_ENTITY;
        vec3              position;                         // world space
        const char*       icon     = nullptr;               // an EditorIcons glyph, never null
        BillboardCategory category = BillboardCategory::Other;
    };

    namespace Billboards {

        // Whether an entity with these components gets a billboard, and which
        // icon and category. Null entries (a type mid-reload) are skipped.
        bool Classify(const ComponentInfo* const* components, uint32_t count, const char** outIcon,
                      BillboardCategory* outCategory);

        // Every qualifying entity the filter shows, at its world position, in
        // EntityID order. Children are placed through their parents. Clears `out`.
        void Collect(IScene* scene, const BillboardFilter& filter, std::vector<EntityBillboard>& out);

        // Turns them into DrawBillboards items: the icon's cell from the
        // atlas (an icon the atlas lacks uses the Entity fallback's; neither:
        // skipped), `sizePixels` square, white, every selected entity in the
        // accent colour (Multi-select, step 3). Clears `out`.
        void ToRendererItems(const std::vector<EntityBillboard>& billboards, const BillboardIconAtlas& atlas,
                             float sizePixels, const std::vector<EntityID>& selection, std::vector<Billboard>& out);

        // One selected entity (or INVALID_ENTITY for none)
        void ToRendererItems(const std::vector<EntityBillboard>& billboards, const BillboardIconAtlas& atlas,
                             float sizePixels, EntityID selected, std::vector<Billboard>& out);

        // ── Picking (step 4) ───────────────────────────────────────────────
        // A click on an icon selects its entity, before the mesh bounds are
        // tried: an icon is drawn on top of whatever is behind it, so it is
        // what the user clicked. The square is the one the renderer draws
        // (same projection, same whole-pixel snapping), so what you see is
        // what you can click; the faded part behind geometry counts too.

        // Where a world point lands in a view of viewWidth x viewHeight
        // pixels (x right, y down, the anchor's pixel as the billboard shader
        // snaps it), and its view depth (clip w). False behind the camera.
        bool ProjectToPixel(const vec3& point, const mat4& viewProj, float viewWidth, float viewHeight, float* outX,
                            float* outY, float* outDepth);

        // The billboard under a pixel of the view, the one nearest to the
        // camera when several overlap, or INVALID_ENTITY. mouseX / mouseY are
        // pixels from the view's top-left corner; sizePixels is the size they
        // were drawn at. *outDepth (optional) receives the hit's view depth.
        EntityID PickAt(const std::vector<EntityBillboard>& billboards, float mouseX, float mouseY,
                        const mat4& view, const mat4& proj, float viewWidth, float viewHeight, float sizePixels,
                        float* outDepth = nullptr);

        // Tints: icons are white, selected entities' in the editor accent
        inline const vec4 kTint         = {1.f, 1.f, 1.f, 0.9f};
        inline const vec4 kSelectedTint = {86.f / 255.f, 156.f / 255.f, 1.f, 1.f};

    } // namespace Billboards

} // namespace nox::editor