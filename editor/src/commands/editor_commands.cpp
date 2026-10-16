#include "editor_commands.hpp"
#include "component_edit.hpp"
#include "scene_edit.hpp"
#include "scene_serializer.hpp"
#include "math.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <utility>

namespace {

// The info registered for `type` now, if its size is still `size` — after
// a hot reload that changed the layout, the old bytes don't fit any more
const ComponentInfo* CurrentInfo(IScene& scene, const ComponentTypeID type, const size_t size) {
    const ComponentRegistry* registry = scene.GetComponentRegistry();
    const ComponentInfo*     info     = registry ? registry->Find(type) : nullptr;
    return info && info->size == size ? info : nullptr;
}

// Children of `parent` (roots for INVALID_ENTITY), in sibling order
std::vector<EntityID> Siblings(IScene& scene, const EntityID parent) {
    std::vector<EntityID> result;
    if (parent == INVALID_ENTITY) {
        result.resize(scene.GetAllEntities(nullptr, 0));
        if (!result.empty()) result.resize(scene.GetRootEntities(result.data(), static_cast<uint32_t>(result.size())));
    } else {
        uint32_t count = 0;
        scene.GetChildren(parent, nullptr, 0, &count);
        result.resize(count);
        if (count > 0) scene.GetChildren(parent, result.data(), count, &count);
    }
    return result;
}

// Position of `entity` among its siblings
uint32_t RankOf(IScene& scene, const EntityID entity) {
    const std::vector<EntityID> siblings = Siblings(scene, scene.GetParent(entity));
    for (uint32_t i = 0; i < siblings.size(); ++i)
        if (siblings[i] == entity) return i;
    return 0;
}

// The entity for a parent UUID (INVALID_ENTITY_UUID: the roots). False if the
// UUID is valid but its entity no longer exists
bool ResolveParent(IScene& scene, const EntityUUID& uuid, EntityID* out) {
    *out = INVALID_ENTITY;
    if (!uuid.IsValid()) return true;
    *out = scene.FindEntityByUUID(uuid);
    return *out != INVALID_ENTITY;
}

} // namespace

namespace EditCommands {

std::string ShortComponentName(const char* registeredName) {
    if (!registeredName) return {};
    const char* dot = std::strchr(registeredName, '.');
    return dot ? std::string(dot + 1) : std::string(registeredName);
}

std::string EntityName(IScene& scene, const EntityID entity) {
    char name[64] = {};
    scene.GetEntityName(entity, name, sizeof(name));
    return name;
}

// ── SetComponent ───────────────────────────────────────────────────────────

SetComponent::SetComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info,
                           std::vector<unsigned char> before, std::vector<unsigned char> after, std::string label)
    : m_scene(scene), m_entity(entity), m_type(info.id), m_typeName(info.name), m_before(std::move(before)),
      m_after(std::move(after)), m_label(std::move(label)) {}

bool SetComponent::Apply(const std::vector<unsigned char>& value) const {
    const EntityID       entity = m_scene.FindEntityByUUID(m_entity);
    const ComponentInfo* info   = CurrentInfo(m_scene, m_type, value.size());
    if (entity == INVALID_ENTITY || !info) return false;
    ValidationError error;
    return ComponentEdit::Commit(m_scene, entity, *info, value.data(), error);
}

size_t SetComponent::SizeBytes() const {
    return sizeof(*this) + m_before.size() + m_after.size() + m_typeName.size() + m_label.size();
}

bool SetComponent::MergeWith(const ICommand& next) {
    const auto* other = dynamic_cast<const SetComponent*>(&next);
    if (!other || &other->m_scene != &m_scene || other->m_entity != m_entity || other->m_type != m_type ||
        other->m_after.size() != m_after.size())
        return false;
    m_after = other->m_after;
    return true;
}

// ── AddComponent ───────────────────────────────────────────────────────────

AddComponent::AddComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info, std::string label)
    : m_scene(scene), m_entity(entity), m_type(info.id), m_typeName(info.name), m_size(info.size),
      m_label(std::move(label)) {}

bool AddComponent::Execute() {
    const EntityID       entity = m_scene.FindEntityByUUID(m_entity);
    const ComponentInfo* info   = CurrentInfo(m_scene, m_type, m_size);
    if (entity == INVALID_ENTITY || !info || m_scene.HasComponent(entity, m_type)) return false;

    void* value = m_scene.AddComponent(entity, *info);
    if (!value) return false;
    // Redo: exactly what the component held when it was undone
    if (m_value.size() == m_size) std::memcpy(value, m_value.data(), m_size);
    return true;
}

bool AddComponent::Undo() {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    if (entity == INVALID_ENTITY) return false;
    const void* value = m_scene.GetComponentData(entity, m_type, m_size);
    if (!value) return false;
    m_value.assign(static_cast<const unsigned char*>(value), static_cast<const unsigned char*>(value) + m_size);
    return m_scene.RemoveComponent(entity, m_type);
}

size_t AddComponent::SizeBytes() const {
    return sizeof(*this) + m_size + m_typeName.size() + m_label.size();
}

// ── RemoveComponent ────────────────────────────────────────────────────────

RemoveComponent::RemoveComponent(IScene& scene, const EntityUUID& entity, const ComponentInfo& info,
                                 std::vector<unsigned char> value, std::string label)
    : m_scene(scene), m_entity(entity), m_type(info.id), m_typeName(info.name), m_value(std::move(value)),
      m_label(std::move(label)) {}

bool RemoveComponent::Execute() {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    return entity != INVALID_ENTITY && m_scene.RemoveComponent(entity, m_type);
}

bool RemoveComponent::Undo() {
    const EntityID       entity = m_scene.FindEntityByUUID(m_entity);
    const ComponentInfo* info   = CurrentInfo(m_scene, m_type, m_value.size());
    if (entity == INVALID_ENTITY || !info || m_scene.HasComponent(entity, m_type)) return false;
    void* value = m_scene.AddComponent(entity, *info);
    if (!value) return false;
    std::memcpy(value, m_value.data(), m_value.size());
    return true;
}

size_t RemoveComponent::SizeBytes() const {
    return sizeof(*this) + m_value.size() + m_typeName.size() + m_label.size();
}

// ── RemoveUnresolved ───────────────────────────────────────────────────────

RemoveUnresolved::RemoveUnresolved(IScene& scene, const EntityUUID& entity, std::string name, std::string json,
                                   std::string label)
    : m_scene(scene), m_entity(entity), m_name(std::move(name)), m_json(std::move(json)),
      m_label(std::move(label)) {}

bool RemoveUnresolved::Execute() {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    if (entity == INVALID_ENTITY) return false;
    m_scene.SetUnresolvedComponent(entity, m_name.c_str(), nullptr);
    return true;
}

bool RemoveUnresolved::Undo() {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    if (entity == INVALID_ENTITY) return false;
    m_scene.SetUnresolvedComponent(entity, m_name.c_str(), m_json.c_str());
    return true;
}

size_t RemoveUnresolved::SizeBytes() const {
    return sizeof(*this) + m_name.size() + m_json.size() + m_label.size();
}

// ── Subtree ────────────────────────────────────────────────────────────────

Subtree::Subtree(IScene& scene, const EntityID root, const Kind kind, std::string label, const bool alreadyApplied)
    : m_scene(scene), m_kind(kind), m_label(std::move(label)), m_skipExecute(alreadyApplied) {
    m_root = scene.GetEntityUUID(root);
    if (!m_root.IsValid()) return;
    if (const SceneResult saved = SceneSerializer::SaveSubtreeToString(m_text, root, &scene); !saved.ok) {
        Log::Error("Undo: could not capture '{}': {}", EntityName(scene, root), saved.message);
        return;
    }
    const EntityID parent = scene.GetParent(root);
    m_parent              = parent != INVALID_ENTITY ? scene.GetEntityUUID(parent) : INVALID_ENTITY_UUID;
    const std::vector<EntityID> siblings = Siblings(scene, parent);
    for (uint32_t i = 0; i < siblings.size(); ++i)
        if (siblings[i] == root) m_rank = i;
    m_valid = true;
}

bool Subtree::Insert() const {
    EntityID parent = INVALID_ENTITY;
    if (m_parent.IsValid()) {
        parent = m_scene.FindEntityByUUID(m_parent);
        if (parent == INVALID_ENTITY) return false; // the parent is gone
    }
    std::vector<EntityID> siblings = Siblings(m_scene, parent);

    EntityID root = INVALID_ENTITY;
    if (const SceneResult loaded = SceneSerializer::LoadAdditiveFromString(
            m_text.data(), m_text.size(), &m_scene, parent, &root, SceneSerializer::UUIDMode::Keep);
        !loaded.ok || root == INVALID_ENTITY) {
        if (!loaded.ok) Log::Warning("Undo: could not restore '{}': {}", m_label, loaded.message);
        return false;
    }

    // Back at its old place: renumber the siblings 0..n with it inserted.
    // Saved files store the position, not these numbers, so the scene's text
    // is exactly what it was.
    const size_t rank = m_rank < siblings.size() ? m_rank : siblings.size();
    siblings.insert(siblings.begin() + static_cast<std::ptrdiff_t>(rank), root);
    for (uint32_t i = 0; i < siblings.size(); ++i) m_scene.SetSiblingOrder(siblings[i], i);
    return true;
}

bool Subtree::Remove() const {
    const EntityID root = m_scene.FindEntityByUUID(m_root);
    return root != INVALID_ENTITY && SceneEdit::DeleteSubtree(&m_scene, root) > 0;
}

bool Subtree::Execute() {
    if (m_skipExecute) { // the entities were created before the command
        m_skipExecute = false;
        return true;
    }
    return m_kind == Kind::Create ? Insert() : Remove();
}

bool Subtree::Undo() { return m_kind == Kind::Create ? Remove() : Insert(); }

size_t Subtree::SizeBytes() const { return sizeof(*this) + m_text.size() + m_label.size(); }

// ── Rename ─────────────────────────────────────────────────────────────────

Rename::Rename(IScene& scene, const EntityUUID& entity, std::string before, std::string after, std::string label)
    : m_scene(scene), m_entity(entity), m_before(std::move(before)), m_after(std::move(after)),
      m_label(std::move(label)) {}

bool Rename::Apply(const std::string& name) const {
    const EntityID entity = m_scene.FindEntityByUUID(m_entity);
    if (entity == INVALID_ENTITY) return false;
    m_scene.SetEntityName(entity, name.c_str());
    return true;
}

size_t Rename::SizeBytes() const { return sizeof(*this) + m_before.size() + m_after.size() + m_label.size(); }

// ── Reparent (Multi-select, step 4) ────────────────────────────────────────

Reparent::Reparent(IScene& scene, std::vector<Move> moves, std::vector<ChildOrder> beforeOrders, std::string label)
    : m_scene(scene), m_moves(std::move(moves)), m_before(std::move(beforeOrders)), m_label(std::move(label)) {}

bool Reparent::ApplyParents(const bool forward) const {
    for (const Move& move : m_moves) {
        const EntityID entity = m_scene.FindEntityByUUID(move.entity);
        EntityID       parent = INVALID_ENTITY;
        if (entity == INVALID_ENTITY || !ResolveParent(m_scene, forward ? move.newParent : move.oldParent, &parent))
            return false;
        m_scene.SetParent(entity, parent);
        m_scene.SetLocalPosition(entity, forward ? move.newPosition : move.oldPosition);
        m_scene.SetLocalRotation(entity, forward ? move.newRotation : move.oldRotation);
        m_scene.SetLocalScale(entity, forward ? move.newScale : move.oldScale);
    }
    return true;
}

bool Reparent::ApplyOrders(const std::vector<ChildOrder>& orders) const {
    for (const ChildOrder& order : orders) {
        EntityID parent = INVALID_ENTITY;
        if (!ResolveParent(m_scene, order.parent, &parent)) return false;
        uint32_t rank = 0;
        for (const EntityUUID& uuid : order.children) {
            const EntityID child = m_scene.FindEntityByUUID(uuid);
            if (child == INVALID_ENTITY || m_scene.GetParent(child) != parent) continue;
            m_scene.SetSiblingOrder(child, rank++);
        }
    }
    return true;
}

std::vector<Reparent::ChildOrder> Reparent::CaptureOrders() const {
    std::vector<ChildOrder> orders;
    for (const ChildOrder& before : m_before) {
        EntityID parent = INVALID_ENTITY;
        if (!ResolveParent(m_scene, before.parent, &parent)) continue;
        ChildOrder now{before.parent, {}};
        for (const EntityID child : Siblings(m_scene, parent)) now.children.push_back(m_scene.GetEntityUUID(child));
        orders.push_back(std::move(now));
    }
    return orders;
}

bool Reparent::Execute() {
    if (!ApplyParents(true)) {
        ApplyParents(false); // what moved goes back; the step fails
        ApplyOrders(m_before);
        return false;
    }
    if (!m_after.empty()) return ApplyOrders(m_after);

    // First run: the moved entities become the new parents' last children,
    // in the order given; every parent involved is renumbered without gaps.
    // That result is what redo puts back.
    std::vector<ChildOrder> orders = CaptureOrders();
    for (ChildOrder& order : orders) {
        std::vector<EntityUUID> moved;
        for (const Move& move : m_moves)
            if (move.newParent == order.parent) moved.push_back(move.entity);
        if (moved.empty()) continue;
        std::erase_if(order.children, [&](const EntityUUID& uuid) {
            return std::find(moved.begin(), moved.end(), uuid) != moved.end();
        });
        order.children.insert(order.children.end(), moved.begin(), moved.end());
    }
    if (!ApplyOrders(orders)) return false;
    m_after = std::move(orders);
    return true;
}

bool Reparent::Undo() {
    if (!ApplyParents(false)) {
        ApplyParents(true);
        ApplyOrders(m_after);
        return false;
    }
    return ApplyOrders(m_before);
}

size_t Reparent::SizeBytes() const {
    size_t bytes = sizeof(*this) + m_label.size() + m_moves.size() * sizeof(Move);
    for (const ChildOrder& order : m_before) bytes += sizeof(order) + order.children.size() * sizeof(EntityUUID);
    for (const ChildOrder& order : m_after) bytes += sizeof(order) + order.children.size() * sizeof(EntityUUID);
    return bytes;
}

// ── EditMaterial ───────────────────────────────────────────────────────────

EditMaterial::EditMaterial(MaterialEditor& editor, const AssetID& id, const MaterialData& before,
                           const MaterialData& after, std::string label)
    : m_editor(editor), m_id(id), m_before(before), m_after(after), m_label(std::move(label)) {}

bool EditMaterial::MergeWith(const ICommand& next) {
    const auto* other = dynamic_cast<const EditMaterial*>(&next);
    if (!other || &other->m_editor != &m_editor || other->m_id != m_id) return false;
    m_after = other->m_after;
    return true;
}

// ── Composite ──────────────────────────────────────────────────────────────

bool Composite::Execute() {
    for (size_t i = 0; i < m_commands.size(); ++i) {
        if (m_commands[i]->Execute()) continue;
        for (size_t j = i; j-- > 0;) m_commands[j]->Undo(); // roll back what was applied
        return false;
    }
    return true;
}

bool Composite::Undo() {
    for (size_t i = m_commands.size(); i-- > 0;) {
        if (m_commands[i]->Undo()) continue;
        for (size_t j = i + 1; j < m_commands.size(); ++j) m_commands[j]->Execute(); // roll back
        return false;
    }
    return true;
}

size_t Composite::SizeBytes() const {
    size_t bytes = sizeof(*this) + m_label.size();
    for (const auto& command : m_commands) bytes += command->SizeBytes();
    return bytes;
}

} // namespace EditCommands

// ── EditorCommands ─────────────────────────────────────────────────────────

bool EditorCommands::Run(std::unique_ptr<ICommand> command) {
    const bool changesScene = command && command->ChangesScene();
    const bool ok = m_stack ? m_stack->Execute(std::move(command)) : command && command->Execute();
    if (ok && changesScene && onChanged) onChanged();
    return ok;
}

bool EditorCommands::EditMaterial(const AssetID& id, const MaterialData& data, const std::string& name) {
    if (!m_materialEditor || !m_materials || !m_materialEditor->CanEdit(id)) return false;
    const MaterialData* current = m_materials->Get(id);
    if (!current || *current == data) return false;
    return Run(std::make_unique<EditCommands::EditMaterial>(*m_materialEditor, id, *current, data,
                                                            "Edit material \"" + name + "\""));
}

std::vector<unsigned char> EditorCommands::CaptureComponent(const EntityID entity, const ComponentInfo& info) const {
    std::vector<unsigned char> bytes;
    if (!m_scene) return bytes;
    if (const void* value = m_scene->GetComponentData(entity, info.id, info.size))
        bytes.assign(static_cast<const unsigned char*>(value), static_cast<const unsigned char*>(value) + info.size);
    return bytes;
}

const ComponentInfo* EditorCommands::FindInfo(const char* name) const {
    const ComponentRegistry* registry = m_scene ? m_scene->GetComponentRegistry() : nullptr;
    return registry && name ? registry->Find(name) : nullptr;
}

bool EditorCommands::SetComponent(const EntityID entity, const ComponentInfo& info, const void* edited,
                                  ValidationError& error) {
    error = {};
    if (!m_scene || !edited) {
        error.Set("no scene");
        return false;
    }
    std::vector<unsigned char> before = CaptureComponent(entity, info);
    if (before.empty()) {
        error.Set("the entity no longer has this component");
        return false;
    }
    // Rejected values never become a step
    if (!ValidateComponent(info, edited, error)) return false;

    std::vector<unsigned char> after(static_cast<const unsigned char*>(edited),
                                     static_cast<const unsigned char*>(edited) + info.size);
    if (after == before) return true; // nothing to do

    std::string label = "Edit " + EditCommands::ShortComponentName(info.name) + " on \"" +
                        EditCommands::EntityName(*m_scene, entity) + "\"";
    if (!Run(std::make_unique<EditCommands::SetComponent>(*m_scene, m_scene->GetEntityUUID(entity), info,
                                                          std::move(before), std::move(after), std::move(label)))) {
        error.Set("the value could not be applied");
        return false;
    }
    return true;
}

bool EditorCommands::RecordComponentEdit(const EntityID entity, const ComponentInfo& info,
                                         const std::vector<unsigned char>& before, const char* label) {
    if (!m_scene || before.size() != info.size) return false;
    std::vector<unsigned char> after = CaptureComponent(entity, info);
    if (after.empty() || after == before) return false;

    ValidationError error;
    if (!ValidateComponent(info, after.data(), error)) {
        ComponentEdit::Commit(*m_scene, entity, info, before.data(), error); // put the old value back
        return false;
    }

    std::string text = label ? std::string(label)
                             : "Edit " + EditCommands::ShortComponentName(info.name) + " on";
    text += " \"" + EditCommands::EntityName(*m_scene, entity) + "\"";
    // Execute writes `after`, which the scene already holds: harmless
    return Run(std::make_unique<EditCommands::SetComponent>(*m_scene, m_scene->GetEntityUUID(entity), info, before,
                                                            std::move(after), std::move(text)));
}

bool EditorCommands::RecordComponentEdits(const std::vector<ComponentBefore>& befores, const ComponentInfo& info,
                                          const std::string& label) {
    if (!m_scene) return false;

    auto group = std::make_unique<EditCommands::Composite>(label);
    bool valid = true;
    for (const ComponentBefore& before : befores) {
        if (before.value.size() != info.size) continue;
        std::vector<unsigned char> after = CaptureComponent(before.entity, info);
        if (after.empty() || after == before.value) continue;

        ValidationError error;
        if (!ValidateComponent(info, after.data(), error)) valid = false;
        group->Add(std::make_unique<EditCommands::SetComponent>(*m_scene, m_scene->GetEntityUUID(before.entity), info,
                                                                before.value, std::move(after), label));
    }

    if (!valid) { // one rejected value: the whole drag is undone
        ValidationError error;
        for (const ComponentBefore& before : befores)
            if (before.value.size() == info.size)
                ComponentEdit::Commit(*m_scene, before.entity, info, before.value.data(), error);
        return false;
    }
    if (group->Empty()) return false;
    // Execute writes the after values, which the scene already holds: harmless
    return Run(std::move(group));
}

bool EditorCommands::AddComponent(const EntityID entity, const ComponentInfo& info) {
    if (!m_scene || m_scene->HasComponent(entity, info.id)) return false;
    std::string label = "Add " + EditCommands::ShortComponentName(info.name) + " to \"" +
                        EditCommands::EntityName(*m_scene, entity) + "\"";
    return Run(std::make_unique<EditCommands::AddComponent>(*m_scene, m_scene->GetEntityUUID(entity), info,
                                                            std::move(label)));
}

bool EditorCommands::RemoveComponent(const EntityID entity, const ComponentTypeID type) {
    if (!m_scene) return false;
    const ComponentRegistry* registry = m_scene->GetComponentRegistry();
    const ComponentInfo*     info     = registry ? registry->Find(type) : nullptr;
    if (!info) return false;
    std::vector<unsigned char> value = CaptureComponent(entity, *info);
    if (value.empty()) return false;

    std::string label = "Remove " + EditCommands::ShortComponentName(info->name) + " from \"" +
                        EditCommands::EntityName(*m_scene, entity) + "\"";
    return Run(std::make_unique<EditCommands::RemoveComponent>(*m_scene, m_scene->GetEntityUUID(entity), *info,
                                                               std::move(value), std::move(label)));
}

bool EditorCommands::RemoveUnresolvedComponent(const EntityID entity, const char* name) {
    if (!m_scene || !name) return false;
    const uint32_t count = m_scene->GetUnresolvedComponentCount(entity);
    for (uint32_t i = 0; i < count; ++i) {
        const char* entryName = nullptr;
        const char* json      = nullptr;
        if (!m_scene->GetUnresolvedComponent(entity, i, &entryName, &json) || std::strcmp(entryName, name) != 0)
            continue;
        std::string label = "Remove " + std::string(name) + " from \"" + EditCommands::EntityName(*m_scene, entity) +
                            "\"";
        return Run(std::make_unique<EditCommands::RemoveUnresolved>(*m_scene, m_scene->GetEntityUUID(entity),
                                                                    std::string(name), std::string(json),
                                                                    std::move(label)));
    }
    return false;
}

// ── Structure edits (Step 4) ───────────────────────────────────────────────

namespace {
std::string Quoted(IScene& scene, const EntityID entity) {
    return "\"" + EditCommands::EntityName(scene, entity) + "\"";
}

// Entities in a subtree, the root included
uint32_t CountSubtree(IScene& scene, const EntityID root) {
    uint32_t              count   = 0;
    std::vector<EntityID> pending = {root};
    while (!pending.empty()) {
        const EntityID e = pending.back();
        pending.pop_back();
        ++count;
        for (const EntityID child : Siblings(scene, e)) pending.push_back(child);
    }
    return count;
}
} // namespace

EntityID EditorCommands::CreateEntity(const char* name, const EntityID parent) {
    if (!m_scene) return INVALID_ENTITY;
    const EntityID created = SceneEdit::CreateEntity(m_scene, name, parent);
    if (created == INVALID_ENTITY) return INVALID_ENTITY;
    if (!RecordCreated({created}, "Create " + Quoted(*m_scene, created))) {
        SceneEdit::DeleteSubtree(m_scene, created);
        return INVALID_ENTITY;
    }
    return created;
}

EntityID EditorCommands::Duplicate(const EntityID entity) {
    if (!m_scene) return INVALID_ENTITY;
    const EntityID copy = SceneEdit::Duplicate(m_scene, entity); // new UUIDs for the copy
    if (copy == INVALID_ENTITY) return INVALID_ENTITY;
    if (!RecordCreated({copy}, "Duplicate " + Quoted(*m_scene, entity))) {
        SceneEdit::DeleteSubtree(m_scene, copy);
        return INVALID_ENTITY;
    }
    return copy;
}

uint32_t EditorCommands::DeleteSubtree(const EntityID entity) {
    if (!m_scene || !m_scene->GetEntityUUID(entity).IsValid()) return 0;

    // Counted first: the command deletes them
    const uint32_t count = CountSubtree(*m_scene, entity);

    auto command = std::make_unique<EditCommands::Subtree>(*m_scene, entity, EditCommands::Subtree::Kind::Delete,
                                                           "Delete " + Quoted(*m_scene, entity), false);
    if (!command->Valid()) return 0;
    return Run(std::move(command)) ? count : 0;
}

bool EditorCommands::RenameEntity(const EntityID entity, const char* name) {
    if (!m_scene || !name || name[0] == '\0') return false;
    const EntityUUID uuid = m_scene->GetEntityUUID(entity);
    if (!uuid.IsValid()) return false;

    std::string before = EditCommands::EntityName(*m_scene, entity);
    std::string after  = std::string(name).substr(0, 63); // what the scene would store
    if (after == before) return false;

    std::string label = "Rename \"" + before + "\" to \"" + after + "\"";
    return Run(std::make_unique<EditCommands::Rename>(*m_scene, uuid, std::move(before), std::move(after),
                                                      std::move(label)));
}

bool EditorCommands::SetAssetField(const EntityID entity, const char* component, const char* field,
                                   const AssetID& value, std::string label) {
    const ComponentInfo* info = FindInfo(component);
    const FieldInfo*     slot = info ? FindField(*info, field) : nullptr;
    if (!m_scene || !info || !slot || !info->construct || !value.IsValid()) return false;
    const EntityUUID uuid = m_scene->GetEntityUUID(entity);
    if (!uuid.IsValid()) return false;

    std::vector<unsigned char> before = CaptureComponent(entity, *info);
    const bool had = !before.empty();
    if (!had) { // the default value the add will create
        before.assign(info->size, 0);
        info->construct(before.data());
    }
    std::vector<unsigned char> after = before;
    std::memcpy(FieldPtr(*slot, after.data()), &value, sizeof(AssetID));
    if (had && after == before) return false;

    auto set = std::make_unique<EditCommands::SetComponent>(*m_scene, uuid, *info, std::move(before),
                                                            std::move(after), label);
    if (had) return Run(std::move(set));

    // Add, then set the field: one step
    auto both = std::make_unique<EditCommands::Composite>(label);
    both->Add(std::make_unique<EditCommands::AddComponent>(*m_scene, uuid, *info, label));
    both->Add(std::move(set));
    return Run(std::move(both));
}

bool EditorCommands::SetMesh(const EntityID entity, const AssetID& mesh) {
    if (!m_scene) return false;
    return SetAssetField(entity, "nox.Mesh", "mesh", mesh, "Assign mesh to " + Quoted(*m_scene, entity));
}

bool EditorCommands::AssignMaterial(const EntityID entity, const AssetID& material) {
    if (!m_scene) return false;
    return SetAssetField(entity, "nox.Material", "material", material,
                         "Assign material to " + Quoted(*m_scene, entity));
}

bool EditorCommands::RecordCreated(const std::vector<EntityID>& roots, std::string label) {
    if (!m_scene || roots.empty()) return false;
    auto group = std::make_unique<EditCommands::Composite>(label);
    for (const EntityID root : roots) {
        auto created = std::make_unique<EditCommands::Subtree>(*m_scene, root, EditCommands::Subtree::Kind::Create,
                                                               label, true);
        if (!created->Valid()) return false;
        group->Add(std::move(created));
    }
    return Run(std::move(group));
}

// ── Several entities at once (Multi-select, step 4) ────────────────────────

std::vector<EntityID> EditorCommands::TopMostOf(const std::vector<EntityID>& entities) const {
    std::vector<EntityID> result;
    if (!m_scene) return result;
    const auto listed = [&](const EntityID e) { return std::find(entities.begin(), entities.end(), e) != entities.end(); };
    for (const EntityID entity : entities) {
        if (!m_scene->GetEntityUUID(entity).IsValid()) continue;
        if (std::find(result.begin(), result.end(), entity) != result.end()) continue;
        bool covered = false;
        for (EntityID p = m_scene->GetParent(entity); p != INVALID_ENTITY && !covered; p = m_scene->GetParent(p))
            covered = listed(p);
        if (!covered) result.push_back(entity);
    }
    return result;
}

uint32_t EditorCommands::DeleteSubtrees(const std::vector<EntityID>& roots) {
    std::vector<EntityID> top = TopMostOf(roots);
    if (top.empty()) return 0;
    if (top.size() == 1) return DeleteSubtree(top.front());

    uint32_t count = 0;
    for (const EntityID root : top) count += CountSubtree(*m_scene, root);

    // Deleted from the last sibling place to the first, so the undo (which
    // runs the other way) puts each one back at a place that already exists:
    // two siblings at places 1 and 3 come back as 1, then 3
    std::stable_sort(top.begin(), top.end(), [this](const EntityID a, const EntityID b) {
        return RankOf(*m_scene, a) > RankOf(*m_scene, b);
    });

    const std::string label = "Delete " + std::to_string(top.size()) + " entities";
    auto              group = std::make_unique<EditCommands::Composite>(label);
    for (const EntityID root : top) { // all captured before any is deleted
        auto command = std::make_unique<EditCommands::Subtree>(*m_scene, root, EditCommands::Subtree::Kind::Delete,
                                                               label, false);
        if (!command->Valid()) return 0;
        group->Add(std::move(command));
    }
    return Run(std::move(group)) ? count : 0;
}

std::vector<EntityID> EditorCommands::DuplicateAll(const std::vector<EntityID>& roots) {
    const std::vector<EntityID> top = TopMostOf(roots);
    if (top.empty()) return {};
    if (top.size() == 1) {
        const EntityID copy = Duplicate(top.front());
        return copy != INVALID_ENTITY ? std::vector<EntityID>{copy} : std::vector<EntityID>{};
    }

    std::vector<EntityID> copies;
    for (const EntityID original : top) {
        const EntityID copy = SceneEdit::Duplicate(m_scene, original); // new UUIDs
        if (copy == INVALID_ENTITY) {
            for (const EntityID made : copies) SceneEdit::DeleteSubtree(m_scene, made);
            return {};
        }
        copies.push_back(copy);
    }
    if (!RecordCreated(copies, "Duplicate " + std::to_string(top.size()) + " entities")) {
        for (const EntityID made : copies) SceneEdit::DeleteSubtree(m_scene, made);
        return {};
    }
    return copies;
}

uint32_t EditorCommands::Reparent(const std::vector<EntityID>& entities, const EntityID newParent) {
    if (!m_scene) return 0;
    if (newParent != INVALID_ENTITY && !m_scene->GetEntityUUID(newParent).IsValid()) return 0;

    std::vector<EntityID> moving;
    for (const EntityID entity : TopMostOf(entities)) {
        if (entity == newParent) continue;
        if (newParent != INVALID_ENTITY && SceneEdit::IsInSubtree(m_scene, entity, newParent)) continue; // own subtree
        if (m_scene->GetParent(entity) == newParent) continue;                                          // already there
        moving.push_back(entity);
    }
    if (moving.empty()) return 0;

    // World transforms are kept: local = world * inverse(new parent's world)
    mat4 parentWorld = Math::Identity();
    if (newParent != INVALID_ENTITY) m_scene->GetWorldTransform(newParent, &parentWorld);
    const mat4       toLocal         = Math::Inverse(parentWorld);
    const EntityUUID newParentUUID   = newParent != INVALID_ENTITY ? m_scene->GetEntityUUID(newParent)
                                                                   : INVALID_ENTITY_UUID;

    std::vector<EditCommands::Reparent::Move> moves;
    std::vector<EntityUUID>                   parents = {newParentUUID};
    for (const EntityID entity : moving) {
        EditCommands::Reparent::Move move;
        move.entity                = m_scene->GetEntityUUID(entity);
        const EntityID oldParent   = m_scene->GetParent(entity);
        move.oldParent             = oldParent != INVALID_ENTITY ? m_scene->GetEntityUUID(oldParent)
                                                                 : INVALID_ENTITY_UUID;
        move.newParent             = newParentUUID;
        m_scene->GetLocalTransform(entity, &move.oldPosition, &move.oldRotation, &move.oldScale);

        mat4 world;
        m_scene->GetWorldTransform(entity, &world);
        Math::DecomposeTRS(Math::MatMul(world, toLocal), &move.newPosition, &move.newRotation, &move.newScale);

        if (std::find(parents.begin(), parents.end(), move.oldParent) == parents.end())
            parents.push_back(move.oldParent);
        moves.push_back(move);
    }

    // The children of every parent involved, as they are now
    std::vector<EditCommands::Reparent::ChildOrder> before;
    for (const EntityUUID& parentUUID : parents) {
        EditCommands::Reparent::ChildOrder order{parentUUID, {}};
        const EntityID parent = parentUUID.IsValid() ? m_scene->FindEntityByUUID(parentUUID) : INVALID_ENTITY;
        for (const EntityID child : Siblings(*m_scene, parent)) order.children.push_back(m_scene->GetEntityUUID(child));
        before.push_back(std::move(order));
    }

    std::string target = newParent != INVALID_ENTITY ? "under " + Quoted(*m_scene, newParent) : "to the top level";
    std::string label  = moving.size() == 1 ? "Move " + Quoted(*m_scene, moving.front()) + " " + target
                                            : "Move " + std::to_string(moving.size()) + " entities " + target;
    const auto  count  = static_cast<uint32_t>(moving.size());
    return Run(std::make_unique<EditCommands::Reparent>(*m_scene, std::move(moves), std::move(before),
                                                        std::move(label)))
               ? count
               : 0;
}

UndoStack::Result EditorCommands::Undo() {
    if (!m_stack) return {};
    UndoStack::Result result = m_stack->Undo();
    if (result.status != UndoStack::Status::Nothing && result.changesScene && onChanged) onChanged();
    return result;
}

UndoStack::Result EditorCommands::Redo() {
    if (!m_stack) return {};
    UndoStack::Result result = m_stack->Redo();
    if (result.status != UndoStack::Status::Nothing && result.changesScene && onChanged) onChanged();
    return result;
}