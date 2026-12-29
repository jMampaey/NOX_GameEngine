#include "scene_edit.hpp"
#include "log.hpp"

#include <vector>

namespace {

std::vector<EntityID> ChildrenOf(IScene* scene, const EntityID entity) {
    uint32_t count = 0;
    scene->GetChildren(entity, nullptr, 0, &count);
    std::vector<EntityID> children(count);
    if (count > 0) scene->GetChildren(entity, children.data(), count, &count);
    return children;
}

std::vector<EntityID> AllEntities(IScene* scene) {
    std::vector<EntityID> all(scene->GetAllEntities(nullptr, 0));
    if (!all.empty()) all.resize(scene->GetAllEntities(all.data(), static_cast<uint32_t>(all.size())));
    return all;
}

// How many children (or roots) `parent` has — the order for a new last one
uint32_t SiblingCount(IScene* scene, const EntityID parent) {
    if (parent == INVALID_ENTITY) return scene->GetRootEntities(nullptr, scene->GetAllEntities(nullptr, 0));
    uint32_t count = 0;
    scene->GetChildren(parent, nullptr, 0, &count);
    return count;
}

bool Exists(IScene* scene, const EntityID entity) {
    if (entity == INVALID_ENTITY) return false;
    for (const EntityID e : AllEntities(scene))
        if (e == entity) return true;
    return false;
}

} // namespace

namespace SceneEdit {

EntityID CreateEntity(IScene* scene, const char* name, const EntityID parent) {
    if (!scene) return INVALID_ENTITY;
    const uint32_t order  = SiblingCount(scene, parent);
    const EntityID entity = scene->CreateEntity(name);
    if (parent != INVALID_ENTITY) scene->SetParent(entity, parent);
    scene->SetSiblingOrder(entity, order);
    return entity;
}

namespace {

// Children first, so no child is ever moved up to a parent that is about to
// be deleted anyway
uint32_t DeleteRecursive(IScene* scene, const EntityID root) {
    uint32_t deleted = 0;
    for (const EntityID child : ChildrenOf(scene, root)) deleted += DeleteRecursive(scene, child);
    scene->DestroyEntity(root);
    return deleted + 1;
}

} // namespace

uint32_t DeleteSubtree(IScene* scene, const EntityID root) {
    if (!scene || !Exists(scene, root)) return 0;

    const EntityID parent  = scene->GetParent(root);
    const uint32_t deleted = DeleteRecursive(scene, root);

    // Close the gap: the remaining siblings are numbered 0..n-1 again. A new
    // entity takes order n (the sibling count); with a gap left behind, that
    // number could already belong to a sibling, and two siblings with the
    // same order sort in no fixed order — the saved file would change
    // between runs (Phase 20: undo relies on exact scene text).
    std::vector<EntityID> siblings;
    if (parent != INVALID_ENTITY) {
        siblings = ChildrenOf(scene, parent);
    } else {
        siblings.resize(scene->GetAllEntities(nullptr, 0));
        if (!siblings.empty())
            siblings.resize(scene->GetRootEntities(siblings.data(), static_cast<uint32_t>(siblings.size())));
    }
    for (uint32_t i = 0; i < siblings.size(); ++i) scene->SetSiblingOrder(siblings[i], i);
    return deleted;
}

bool IsInSubtree(IScene* scene, const EntityID root, const EntityID entity) {
    if (!scene || root == INVALID_ENTITY || entity == INVALID_ENTITY) return false;
    for (EntityID current = entity; current != INVALID_ENTITY; current = scene->GetParent(current))
        if (current == root) return true;
    return false;
}

EntityID Duplicate(IScene* scene, const EntityID entity, SceneSerializer::EntityUUIDMap* copies) {
    if (!scene) return INVALID_ENTITY;

    std::string text;
    if (const SceneResult saved = SceneSerializer::SaveSubtreeToString(text, entity, scene); !saved.ok) {
        Log::Error("Duplicate: {}", saved.message);
        return INVALID_ENTITY;
    }

    EntityID copy = INVALID_ENTITY;
    if (const SceneResult loaded = SceneSerializer::LoadAdditiveFromString(text.data(), text.size(), scene,
                                                                         scene->GetParent(entity), &copy,
                                                                         SceneSerializer::UUIDMode::Regenerate, copies);
        !loaded.ok) {
        Log::Error("Duplicate: {}", loaded.message);
        return INVALID_ENTITY;
    }
    return copy;
}

std::vector<EntityID> DuplicateAll(IScene* scene, const std::vector<EntityID>& roots) {
    std::vector<EntityID>          result;
    SceneSerializer::EntityUUIDMap copies;
    for (const EntityID original : roots) {
        const EntityID copy = Duplicate(scene, original, &copies);
        if (copy == INVALID_ENTITY) {
            for (const EntityID made : result) DeleteSubtree(scene, made);
            return {};
        }
        result.push_back(copy);
    }
    // Each copy already refers to its own entities; this does the references
    // from one copy to another, which needs all of them to exist
    if (result.size() > 1) SceneSerializer::RemapEntityReferences(scene, copies);
    return result;
}

bool AssignMaterial(IScene* scene, const EntityID entity, const AssetID& material) {
    if (!scene || entity == INVALID_ENTITY || !material.IsValid()) return false;

    AssetID  current;
    uint32_t tint = 0xFFFFFFFF;
    scene->GetMaterial(entity, &current, &tint); // an entity without the component reports white

    scene->SetMaterial(entity, material, tint);

    // SetMaterial ignores an entity that doesn't exist: read it back to know
    AssetID applied;
    scene->GetMaterial(entity, &applied, nullptr);
    return applied == material;
}

} // namespace SceneEdit