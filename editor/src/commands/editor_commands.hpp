#pragma once

#include "i_scene.hpp"
#include "component_registry.hpp"
#include "undo_stack.hpp"
#include "material_editor.hpp"
#include "material_registry.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// ── EditorCommands (Phase 20, Decision C) ──────────────────────────────────
//
// The one way the editor changes the scene. Each call builds a command,
// runs it and records it on the UndoStack, so panels never call IScene
// setters for an edit. Component commands came in Step 3, structure
// commands (create, duplicate, delete, rename, mesh and material drops) in
// Step 4.
//
// Commands keep the entity's EntityUUID, the component's type ID and name,
// and the component bytes before and after — never an EntityID or a
// ComponentInfo pointer. The info is looked up again from the scene's
// registry whenever a command runs, so a game.dll hot reload that changed a
// component's layout makes its old commands fail cleanly (size mismatch)
// instead of writing stale bytes.
//
// Component hooks (component_extensions: onEdited, onAdded) stay with the
// caller; they are editor UI behaviour, not part of the data change. Redo
// still reproduces the exact result: AddComponent's command keeps the value
// the component had when it was undone, which includes what onAdded did.
//
// Main thread only.

class EditorCommands {
public:
    void SetScene(IScene* scene) { m_scene = scene; }
    void SetUndoStack(UndoStack* stack) { m_stack = stack; }

    // Material assets are edited through the MaterialEditor (Step 5)
    void SetMaterialEditor(MaterialEditor* editor, const MaterialRegistry* materials) {
        m_materialEditor = editor;
        m_materials      = materials;
    }

    // Called after every change that reached the scene: an edit, an undo or
    // a redo (EditorUI marks the scene document dirty). Not for material
    // edits — those make the material dirty, not the scene.
    std::function<void()> onChanged;

    // ── Component edits ────────────────────────────────────────────────────

    // Replaces the component with `edited` (a complete copy, info.size bytes)
    // after its Validate accepts it. False and `error` filled when it is
    // rejected or the entity doesn't have the component; nothing changes.
    // While a merge is open, consecutive edits of the same component on the
    // same entity become one step.
    bool SetComponent(EntityID entity, const ComponentInfo& info, const void* edited, ValidationError& error);

    // Records an edit someone already applied directly to the scene (the
    // gizmo writes the transform itself while dragging): `before` is the
    // component's value from before that change, the scene holds the after
    // value. Nothing is recorded if they are equal. If the new value fails
    // Validate, `before` is written back and false is returned.
    // label: the step's label, e.g. "Move" — the entity's name is appended.
    bool RecordComponentEdit(EntityID entity, const ComponentInfo& info, const std::vector<unsigned char>& before,
                             const char* label = nullptr);

    // RecordComponentEdit for several entities at once, as ONE step (the
    // group gizmo, Multi-select step 5): each entry is an entity and its
    // component's value from before the change; the scene holds the after
    // values. Entities whose value didn't change are left out; if none
    // changed, nothing is recorded. If any new value fails Validate, every
    // entity gets its `before` value back and false is returned.
    // label: the whole step's label, e.g. "Move 3 entities".
    struct ComponentBefore {
        EntityID                   entity = INVALID_ENTITY;
        std::vector<unsigned char> value;
    };
    bool RecordComponentEdits(const std::vector<ComponentBefore>& befores, const ComponentInfo& info,
                              const std::string& label);

    // Adds the component with its default value. False if the entity already
    // has it or the scene refuses the layout.
    bool AddComponent(EntityID entity, const ComponentInfo& info);

    // Removes a component; undo puts it back with the value it had
    bool RemoveComponent(EntityID entity, ComponentTypeID type);

    // Removes an unresolved component (kept as JSON); undo puts it back
    bool RemoveUnresolvedComponent(EntityID entity, const char* name);

    // ── Structure edits (Step 4) ───────────────────────────────────────────
    // Each one is a single undo step. The returned entity is valid until the
    // next change of the scene; selection code should keep it, not cache it.

    // A new entity as the last child of parent (INVALID_ENTITY = a root)
    EntityID CreateEntity(const char* name, EntityID parent = INVALID_ENTITY);

    // A copy of the entity and its descendants after the original's siblings.
    // The copy gets new UUIDs; redo brings back those same UUIDs.
    EntityID Duplicate(EntityID entity);

    // Deletes the entity and its descendants; undo puts the subtree back at
    // the same place among its siblings, with the same UUIDs. Returns how
    // many entities were deleted.
    uint32_t DeleteSubtree(EntityID entity);

    // A null, empty or unchanged name records nothing
    bool RenameEntity(EntityID entity, const char* name);

    // Drops from the Content Browser: the mesh / material field of nox.Mesh
    // / nox.Material, adding the component if needed (the tint override is
    // kept). False for an invalid asset or entity.
    bool SetMesh(EntityID entity, const AssetID& mesh);
    bool AssignMaterial(EntityID entity, const AssetID& material);

    // Records entities someone already created (the Scene view's mesh drop
    // creates and positions them itself) as one step. Each entry is the root
    // of a new subtree.
    bool RecordCreated(const std::vector<EntityID>& roots, std::string label);

    // ── Several entities at once (Multi-select, step 4) ────────────────────
    // Each is one undo step. Entries whose ancestor is also in the list are
    // dropped first (they go along with it), as are invalid entries and
    // duplicates. One entity gives the same label as the single-entity call.

    // Deletes every subtree. Undo puts them all back at their places among
    // their siblings, with the same UUIDs. Returns the number of entities deleted.
    uint32_t DeleteSubtrees(const std::vector<EntityID>& roots);

    // Copies every subtree (new UUIDs), each copy after its original's
    // siblings, in the order given. References between the originals become
    // references between the copies. Returns the copies (empty on failure).
    std::vector<EntityID> DuplicateAll(const std::vector<EntityID>& roots);

    // Moves the entities under `newParent` (INVALID_ENTITY: make them roots),
    // as its last children in the order given, keeping their world
    // transforms. Skipped: `newParent` itself, any entity `newParent` is
    // inside of (a drop into its own subtree), and entities already directly
    // under it. Undo puts every one back with its old parent, place among
    // its siblings and local transform. Returns how many moved.
    uint32_t Reparent(const std::vector<EntityID>& entities, EntityID newParent);

    // ── Material assets (Step 5) ───────────────────────────────────────────

    // Applies `data` to the material through the MaterialEditor (live, the
    // material becomes dirty — saving stays separate). One undo step; inside
    // a merge, consecutive edits of the same material are one step.
    // name: shown in the step's label. False if the editor refuses (not
    // editable, not loaded, a reload pending) or nothing changes.
    bool EditMaterial(const AssetID& id, const MaterialData& data, const std::string& name);

    // ── Helpers ────────────────────────────────────────────────────────────

    // The component's current bytes, empty if the entity doesn't have it
    [[nodiscard]] std::vector<unsigned char> CaptureComponent(EntityID entity, const ComponentInfo& info) const;

    // The registered info for a component name, or nullptr
    [[nodiscard]] const ComponentInfo* FindInfo(const char* name) const;

    // ── Undo / redo, forwarded to the stack (onChanged is called) ──────────

    UndoStack::Result Undo();
    UndoStack::Result Redo();
    void BeginMerge(uint64_t key) const { if (m_stack) m_stack->BeginMerge(key); }
    void EndMerge() const { if (m_stack) m_stack->EndMerge(); }

    [[nodiscard]] IScene* Scene() const { return m_scene; }

private:
    // Runs the command through the stack (or directly without one)
    bool Run(std::unique_ptr<ICommand> command);

    // Sets one AssetID field of a component, adding the component first if
    // the entity has none (Add + Set in one step)
    bool SetAssetField(EntityID entity, const char* component, const char* field, const AssetID& value,
                       std::string label);

    // The valid, distinct entries without an ancestor in the list, in the
    // order given
    [[nodiscard]] std::vector<EntityID> TopMostOf(const std::vector<EntityID>& entities) const;

    IScene*    m_scene = nullptr;
    UndoStack* m_stack = nullptr;

    MaterialEditor*         m_materialEditor = nullptr;
    const MaterialRegistry* m_materials      = nullptr;
};

// ── Component commands ─────────────────────────────────────────────────────
// Public so tests can build them directly; the editor goes through
// EditorCommands.

namespace EditCommands {

    // "Transform" from "nox.Transform", "Health" from "game.Health"
    std::string ShortComponentName(const char* registeredName);

    // The entity's current name, for labels
    std::string EntityName(IScene& scene, EntityID entity);

    class SetComponent final : public ICommand {
    public:
        // label: full step label ("Edit Health on \"Enemy\"")
        SetComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info,
                     std::vector<unsigned char> before, std::vector<unsigned char> after, std::string label);

        bool Execute() override { return Apply(m_after); }
        bool Undo() override { return Apply(m_before); }
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override;
        bool MergeWith(const ICommand& next) override;
        [[nodiscard]] bool IsNoOp() const override { return m_before == m_after; }

    private:
        bool Apply(const std::vector<unsigned char>& value) const;

        IScene&                    m_scene;
        EntityUUID                 m_entity;
        ComponentTypeID            m_type;
        std::string                m_typeName;
        std::vector<unsigned char> m_before;
        std::vector<unsigned char> m_after;
        std::string                m_label;
    };

    class AddComponent final : public ICommand {
    public:
        AddComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info, std::string label);

        bool Execute() override;
        bool Undo() override;
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override;

    private:
        IScene&                    m_scene;
        EntityUUID                 m_entity;
        ComponentTypeID            m_type;
        std::string                m_typeName;
        uint32_t                   m_size;
        std::vector<unsigned char> m_value; // set by Undo: what the component held, re-added on redo
        std::string                m_label;
    };

    class RemoveComponent final : public ICommand {
    public:
        // value: the component's bytes now (what undo puts back)
        RemoveComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info,
                        std::vector<unsigned char> value, std::string label);

        bool Execute() override;
        bool Undo() override;
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override;

    private:
        IScene&                    m_scene;
        EntityUUID                 m_entity;
        ComponentTypeID            m_type;
        std::string                m_typeName;
        std::vector<unsigned char> m_value;
        std::string                m_label;
    };

    class RemoveUnresolved final : public ICommand {
    public:
        RemoveUnresolved(IScene& scene, const EntityUUID& entity, std::string name, std::string json,
                         std::string label);

        bool Execute() override;
        bool Undo() override;
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override;

    private:
        IScene&     m_scene;
        EntityUUID  m_entity;
        std::string m_name;
        std::string m_json;
        std::string m_label;
    };

    // A whole subtree, saved as text with its UUIDs (Decision B). Insert
    // loads it back under its parent at its old place among the siblings;
    // Remove deletes it by its root's UUID.
    //   - Kind::Create: Execute inserts, Undo removes (create, duplicate, drops)
    //   - Kind::Delete: Execute removes, Undo inserts
    class Subtree final : public ICommand {
    public:
        enum class Kind : uint32_t { Create, Delete };

        // Captures `root` as it is now. alreadyApplied: the entities exist
        // already (a create that just happened) — the first Execute does
        // nothing. Check Valid() before using it.
        Subtree(IScene& scene, EntityID root, Kind kind, std::string label, bool alreadyApplied);

        [[nodiscard]] bool Valid() const { return m_valid; }

        bool Execute() override;
        bool Undo() override;
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override;

    private:
        bool Insert() const;
        bool Remove() const;

        IScene&     m_scene;
        Kind        m_kind;
        std::string m_text;       // SaveSubtreeToString, UUIDs included
        EntityUUID  m_root;
        EntityUUID  m_parent;     // INVALID_ENTITY_UUID: a root
        uint32_t    m_rank = 0;   // position among its siblings
        std::string m_label;
        bool        m_skipExecute = false;
        bool        m_valid       = false;
    };

    class Rename final : public ICommand {
    public:
        Rename(IScene& scene, const EntityUUID& entity, std::string before, std::string after, std::string label);

        bool Execute() override { return Apply(m_after); }
        bool Undo() override { return Apply(m_before); }
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override;

    private:
        bool Apply(const std::string& name) const;

        IScene&     m_scene;
        EntityUUID  m_entity;
        std::string m_before;
        std::string m_after;
        std::string m_label;
    };

    // Moves entities to new parents (Multi-select, step 4). Each move keeps
    // the entity's local transform before and after; the children order of
    // every parent involved (old and new, INVALID_ENTITY_UUID for the roots)
    // is kept as a list of UUIDs before the move and, after the first
    // Execute, after it. Undo and redo put back the parents, the local
    // transforms and those orders exactly. Fails cleanly when an entity or a
    // parent no longer exists.
    class Reparent final : public ICommand {
    public:
        struct Move {
            EntityUUID entity;
            EntityUUID oldParent; // INVALID_ENTITY_UUID: was a root
            EntityUUID newParent; // INVALID_ENTITY_UUID: becomes a root
            vec3       oldPosition, oldRotation, oldScale; // local
            vec3       newPosition, newRotation, newScale; // local, under the new parent
        };

        struct ChildOrder {
            EntityUUID              parent; // INVALID_ENTITY_UUID: the roots
            std::vector<EntityUUID> children;
        };

        // beforeOrders: the children of every parent involved, as they are now
        Reparent(IScene& scene, std::vector<Move> moves, std::vector<ChildOrder> beforeOrders, std::string label);

        bool Execute() override;
        bool Undo() override;
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override;

    private:
        bool ApplyParents(bool forward) const;
        bool ApplyOrders(const std::vector<ChildOrder>& orders) const;
        [[nodiscard]] std::vector<ChildOrder> CaptureOrders() const;

        IScene&                 m_scene;
        std::vector<Move>       m_moves;
        std::vector<ChildOrder> m_before;
        std::vector<ChildOrder> m_after; // filled by the first Execute
        std::string             m_label;
    };

    // A material asset's data before and after, applied through the
    // MaterialEditor so its dirty tracking stays right: undoing back to what
    // is on disk makes the material clean again, undoing an edit that was
    // saved makes it dirty. Fails cleanly when the material was deleted or
    // can't be edited (Play mode, a reload pending).
    class EditMaterial final : public ICommand {
    public:
        EditMaterial(MaterialEditor& editor, const AssetID& id, const MaterialData& before, const MaterialData& after,
                     std::string label);

        bool Execute() override { return m_editor.Edit(m_id, m_after); }
        bool Undo() override { return m_editor.Edit(m_id, m_before); }
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override { return sizeof(*this) + m_label.size(); }
        bool MergeWith(const ICommand& next) override;
        [[nodiscard]] bool IsNoOp() const override { return m_before == m_after; }
        [[nodiscard]] bool ChangesScene() const override { return false; }

    private:
        MaterialEditor& m_editor;
        AssetID         m_id;
        MaterialData    m_before;
        MaterialData    m_after;
        std::string     m_label;
    };

    // Several commands as one step: run in order, undone in reverse. If one
    // fails, the ones already applied are rolled back and the whole step fails.
    class Composite final : public ICommand {
    public:
        explicit Composite(std::string label) : m_label(std::move(label)) {}

        void Add(std::unique_ptr<ICommand> command) { m_commands.push_back(std::move(command)); }
        [[nodiscard]] bool Empty() const { return m_commands.empty(); }

        bool Execute() override;
        bool Undo() override;
        [[nodiscard]] std::string Label() const override { return m_label; }
        [[nodiscard]] size_t SizeBytes() const override;

    private:
        std::vector<std::unique_ptr<ICommand>> m_commands;
        std::string                            m_label;
    };

} // namespace EditCommands