#include "selection_outline.hpp"

namespace SelectionOutline {

    std::vector<Item> Collect(IScene* scene, const ResolveMeshFn& resolveMesh, const EntityID selected) {
        std::vector<Item> items;
        if (!scene || !resolveMesh || selected == INVALID_ENTITY) return items;

        // Depth-first over the selected subtree (explicit stack: deep hierarchies
        // can't overflow the call stack)
        std::vector<EntityID> stack = {selected};
        std::vector<EntityID> children;
        while (!stack.empty()) {
            const EntityID entity = stack.back();
            stack.pop_back();

            AssetID asset;
            if (scene->GetMesh(entity, &asset)) {
                if (const MeshHandle mesh = resolveMesh(asset); mesh != INVALID_MESH) {
                    Item item{mesh, {}};
                    scene->GetWorldTransform(entity, &item.world);
                    items.push_back(item);
                }
            }

            uint32_t childCount = 0;
            scene->GetChildren(entity, nullptr, 0, &childCount);
            if (childCount == 0) continue;
            children.resize(childCount);
            scene->GetChildren(entity, children.data(), childCount, &childCount);
            stack.insert(stack.end(), children.begin(), children.begin() + childCount);
        }
        return items;
    }

    void Draw(IScene* scene, const ResolveMeshFn& resolveMesh, IRenderer* renderer, const EntityID selected,
              const OutlineStyle& style) {
        if (!renderer) return;
        const std::vector<Item> items = Collect(scene, resolveMesh, selected);
        if (items.empty()) return;

        std::vector<MeshHandle> meshes;
        std::vector<mat4>       worlds;
        meshes.reserve(items.size());
        worlds.reserve(items.size());
        for (const Item& item : items) {
            meshes.push_back(item.mesh);
            worlds.push_back(item.world);
        }
        renderer->DrawOutline(meshes.data(), worlds.data(), static_cast<uint32_t>(meshes.size()), style);
    }

} // namespace SelectionOutline