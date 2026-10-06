#include "scene_edit.hpp"
#include "scene_serializer.hpp"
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

uint32_t DeleteSubtree(IScene* scene, const EntityID root) {
    if (!scene || !Exists(scene, root)) return 0;

    // Children first, so no child is ever moved up to a parent that is
    // about to be deleted anyway
    uint32_t deleted = 0;
    for (const EntityID child : ChildrenOf(scene, root)) deleted += DeleteSubtree(scene, child);
    scene->DestroyEntity(root);
    return deleted + 1;
}

bool IsInSubtree(IScene* scene, const EntityID root, const EntityID entity) {
    if (!scene || root == INVALID_ENTITY || entity == INVALID_ENTITY) return false;
    for (EntityID current = entity; current != INVALID_ENTITY; current = scene->GetParent(current))
        if (current == root) return true;
    return false;
}

EntityID Duplicate(IScene* scene, const EntityID entity) {
    if (!scene) return INVALID_ENTITY;

    std::string text;
    if (const SceneResult saved = SceneSerializer::SaveSubtreeToString(text, entity, scene); !saved.ok) {
        Log::Error("Duplicate: {}", saved.message);
        return INVALID_ENTITY;
    }

    EntityID copy = INVALID_ENTITY;
    if (const SceneResult loaded = SceneSerializer::LoadAdditiveFromString(text.data(), text.size(), scene,
                                                                         scene->GetParent(entity), &copy);
        !loaded.ok) {
        Log::Error("Duplicate: {}", loaded.message);
        return INVALID_ENTITY;
    }
    return copy;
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