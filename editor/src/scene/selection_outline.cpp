#include "selection_outline.hpp"

#include <algorithm>

namespace SelectionOutline {

    std::vector<Item> Collect(IScene* scene, const ResolveMeshFn& resolveMesh,
                              const std::vector<EntityID>& selection) {
        std::vector<Item> items;
        if (!scene || !resolveMesh) return items;

        // Depth-first over each selected subtree (explicit stack: deep
        // hierarchies can't overflow the call stack). `visited` keeps an
        // entity under two selected ancestors from being outlined twice;
        // selections are small, so a sorted vector beats a hash set
        std::vector<EntityID> visited;
        std::vector<EntityID> stack;
        std::vector<EntityID> children;
        for (const EntityID root : selection) {
            if (root == INVALID_ENTITY) continue;
            stack.assign(1, root);
            while (!stack.empty()) {
                const EntityID entity = stack.back();
                stack.pop_back();

                const auto at = std::lower_bound(visited.begin(), visited.end(), entity);
                if (at != visited.end() && *at == entity) continue; // covered by an earlier selected entity
                visited.insert(at, entity);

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
        }
        return items;
    }

    std::vector<Item> Collect(IScene* scene, const ResolveMeshFn& resolveMesh, const EntityID selected) {
        if (selected == INVALID_ENTITY) return {};
        return Collect(scene, resolveMesh, std::vector<EntityID>{selected});
    }

    void Draw(IScene* scene, const ResolveMeshFn& resolveMesh, IRenderer* renderer,
              const std::vector<EntityID>& selection, const OutlineStyle& style) {
        if (!renderer) return;
        const std::vector<Item> items = Collect(scene, resolveMesh, selection);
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

    void Draw(IScene* scene, const ResolveMeshFn& resolveMesh, IRenderer* renderer, const EntityID selected,
              const OutlineStyle& style) {
        if (selected == INVALID_ENTITY) return;
        Draw(scene, resolveMesh, renderer, std::vector<EntityID>{selected}, style);
    }

} // namespace SelectionOutline