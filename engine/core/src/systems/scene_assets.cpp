#include "scene_assets.hpp"

#include <vector>

namespace SceneAssets {

    void EnsureLoaded(IScene* scene, const MaterialRegistry* materials, MeshRegistry* meshes, TextureRegistry* textures) {
        if (scene && meshes) {
            const uint32_t total = scene->GetAllEntities(nullptr, 0);
            std::vector<EntityID> entities(total);
            const uint32_t count = total > 0 ? scene->GetAllEntities(entities.data(), total) : 0;

            for (uint32_t i = 0; i < count; ++i) {
                AssetID mesh;
                if (scene->GetMesh(entities[i], &mesh)) meshes->Request(mesh); // no-op if already loaded
            }
        }

        if (materials && textures) {
            materials->ForEach([&](MaterialHandle, const MaterialAsset& asset) {
                if (asset.texture.IsValid()) textures->Request(asset.texture);
            });
        }
    }

} // namespace SceneAssets
