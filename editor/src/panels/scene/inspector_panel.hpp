#pragma once

#include "editor_panel.hpp"
#include "i_scene.hpp"
#include "scene_tree_panel.hpp"
#include "material_registry.hpp"
#include "play_controller.hpp"
#include "scene_document.hpp"
#include "asset_database.hpp"
#include "mesh_registry.hpp"
#include "component_registry.hpp"
#include "editor_commands.hpp"

#include <string>

#include "environment_registry.hpp"

struct ComponentExtensionContext;
#include <vector>

// ── InspectorPanel ─────────────────────────────────────────────────────────
// Displays and edits the entity selected in the SceneTreePanel: name is shown,
// then Transform, Mesh, Material and Rigidbody sections.
//
// Mesh section: every mesh asset in the AssetDatabase by name, plus "None".
// Picking one sets the MeshComponent and asks the MeshRegistry to load it at
// the next safe point (Request). A mesh reference whose asset no longer exists
// shows a warning (the entity simply isn't drawn).
//
// Rigidbody section: Add / Remove, shape, the size fields that apply to the
// shape, motion type, and mass (not for static bodies). Disabled while
// playing — bodies are created from these settings when Play starts.
//
// Material (nox.Material, Phase 19): an AssetID field like the mesh — a combo
// of every material asset in the AssetDatabase; picking one asks the
// MaterialRegistry to load it (and it requests its texture). The per-entity
// tint override is a separate colour field. Materials themselves are .noxmat
// assets, shown in MaterialsPanel and the Content Browser.
//
// Component sections (Phase 17, Step 4b): every generic component on the
// entity (game.dll's and, after Step 5, the engine's), drawn from reflection
// — one widget per field, chosen by FieldType and metadata. The close button
// on a section's header removes the component; "Add Component" lists every
// registered component the entity doesn't have. Edits go through
// ComponentEdit::Commit: a value its Validate rejects is not applied, and the
// reason is shown under the section. Editable in Play mode (Stop restores).
// Unresolved components (type not registered) are listed read-only.
//
// Entity fields (EntityRef, Phase 29): drop an entity from the Scene Tree on
// the field, or press its "use selection" button. The lock button next to the
// entity's name keeps the Inspector on that entity while another one is
// selected in the Scene Tree — by UUID, so it survives Play / Stop and undo.
//
// Undo (Phase 20, Step 3): every edit, add and remove goes through
// EditorCommands, so it is one undo step. A drag on a field (slider, drag
// number, typing in a text field) stays one step for as long as the widget
// is active: the merge is keyed on ImGui's active ID and closed when it
// changes.

class InspectorPanel : public EditorPanel {
public:
    InspectorPanel() : EditorPanel("Inspector") {
    }

    void SetScene(IScene *scene) { m_scene = scene; }
    void SetSceneTree(SceneTreePanel *tree) { m_treePanel = tree; }
    void SetMaterialRegistry(MaterialRegistry *r) { m_materialRegistry = r; }
    void SetMeshRegistry(MeshRegistry *r) { m_meshRegistry = r; }
    void SetAssetDatabase(const AssetDatabase *d) { m_assetDatabase = d; }
    // Optional: nox.Environment shows whether its map is loaded (HDR environment maps, step 5)
    void SetEnvironmentRegistry(const EnvironmentRegistry *r) { m_environments = r; }

    // Optional: transform edits made while playing are forwarded to it, so the
    // entity's physics body is teleported along (PlayController::OnTransformEdited,
    // through the nox.Transform editor extension)
    void SetPlayController(PlayController *play) { m_play = play; }

    // Optional: every edit marks the scene document dirty
    void SetSceneDocument(SceneDocument *document) { m_document = document; }

    // Every edit goes through these (Phase 20). Without them (tests of
    // other panels), edits are applied directly and can't be undone.
    void SetCommands(EditorCommands *commands) { m_commands = commands; }

    void Draw() override;

private:
    // The generic sections of one owner's components (Engine at the top,
    // Game at the bottom), in the scene's component order
    void DrawComponentSections(EntityID selected, ComponentOwner owner);

    void DrawUnresolvedComponents(EntityID selected);

    void DrawAddComponent(EntityID selected);

    // One field's widget, editing the value at `fieldData` (inside a copy of
    // the component on `selected`). True if the user changed it this frame.
    bool DrawField(const FieldInfo &field, void *fieldData, EntityID selected) const;

    // The entity shown: the Scene Tree's selection, or the locked one
    [[nodiscard]] EntityID Shown();

    // What the component extensions' hooks get (component_extensions.hpp)
    [[nodiscard]] ComponentExtensionContext ExtensionContext() const;

    // "Name" of an asset, or a short UUID when the database doesn't know it
    [[nodiscard]] std::string AssetName(const AssetID &id) const;

    IScene *m_scene = nullptr;
    SceneTreePanel *m_treePanel = nullptr;
    MaterialRegistry *m_materialRegistry = nullptr;

    // Ask the right registry to load an asset picked in an AssetID field (at
    // its next FlushPending). Textures and unknown types: nothing to do here.
    void RequestAsset(AssetType type, const AssetID &id) const {
        if (type == AssetType::Mesh && m_meshRegistry) m_meshRegistry->Request(id);
        if (type == AssetType::Material && m_materialRegistry) m_materialRegistry->Request(id);
    }

    MeshRegistry *m_meshRegistry = nullptr;
    const AssetDatabase *m_assetDatabase = nullptr;
    const EnvironmentRegistry *m_environments = nullptr;
    PlayController *m_play = nullptr;
    SceneDocument *m_document = nullptr;
    EditorCommands *m_commands = nullptr;

    // The ImGui active ID whose drag is merged into one undo step; 0 = none
    uint32_t m_mergeId = 0;

    // The last rejected edit, shown under its component until the next
    // accepted edit of that component or another selection
    struct RejectedEdit {
        EntityID entity = INVALID_ENTITY;
        ComponentTypeID type = INVALID_COMPONENT_TYPE;
        std::string message;
    };

    RejectedEdit m_rejected;

    // Lock (Phase 29): the entity kept on screen, whatever the Scene Tree selects
    bool m_locked = false;
    EntityUUID m_lockedEntity;

    // Scratch copy of the component being drawn (reused every frame)
    std::vector<unsigned char> m_scratch;

    void MarkDirty() const { if (m_document) m_document->MarkDirty(); }
};
