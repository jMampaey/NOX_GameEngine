#pragma once

#include "i_scene.hpp"
#include "component_registry.hpp"
#include "undo_stack.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// ── EditorCommands (Phase 20, Decision C) ──────────────────────────────────
//
// The one way the editor changes the scene. Each call builds a command,
// runs it and records it on the UndoStack, so panels never call IScene
// setters for an edit. This file holds the component commands (Step 3);
// structure commands (create / delete / duplicate) follow in Step 4.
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

    // Called after every change that reached the scene: an edit, an undo or
    // a redo (EditorUI marks the scene document dirty)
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

    // Adds the component with its default value. False if the entity already
    // has it or the scene refuses the layout.
    bool AddComponent(EntityID entity, const ComponentInfo& info);

    // Removes a component; undo puts it back with the value it had
    bool RemoveComponent(EntityID entity, ComponentTypeID type);

    // Removes an unresolved component (kept as JSON); undo puts it back
    bool RemoveUnresolvedComponent(EntityID entity, const char* name);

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

    IScene*    m_scene = nullptr;
    UndoStack* m_stack = nullptr;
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

} // namespace EditCommands