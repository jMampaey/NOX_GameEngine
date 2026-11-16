#include "scene_assets.hpp"
#include "component_registry.hpp"
#include "reflection.hpp"

#include <cstring>
#include <vector>

namespace SceneAssets {

    void EnsureLoaded(IScene* scene, MaterialRegistry* materials, MeshRegistry* meshes, TextureRegistry* textures,
                      EnvironmentRegistry* environments) {
        if (!scene) return;
        const ComponentRegistry* registry = scene->GetComponentRegistry();
        if (!registry) return;

        const uint32_t total = scene->GetAllEntities(nullptr, 0);
        std::vector<EntityID> entities(total);
        const uint32_t count = total > 0 ? scene->GetAllEntities(entities.data(), total) : 0;

        std::vector<ComponentTypeID> types;
        for (uint32_t e = 0; e < count; ++e) {
            types.resize(scene->GetComponentTypes(entities[e], nullptr, 0));
            const uint32_t typeCount =
                scene->GetComponentTypes(entities[e], types.data(), static_cast<uint32_t>(types.size()));

            for (uint32_t t = 0; t < typeCount; ++t) {
                const ComponentInfo* info = registry->Find(types[t]);
                if (!info) continue;
                const void* value = scene->GetComponentData(entities[e], types[t], info->size);
                if (!value) continue;

                // Every asset field of every component — nox.Mesh, nox.Material and
                // game components alike. Request is a no-op for loaded assets.
                for (uint32_t f = 0; f < info->fieldCount; ++f) {
                    const FieldInfo& field = info->fields[f];
                    if (field.type != FieldType::AssetID) continue;
                    AssetID id;
                    std::memcpy(&id, FieldPtr(field, value), sizeof(AssetID));
                    if (!id.IsValid()) continue;

                    switch (field.assetType) {
                        case AssetType::Mesh:        if (meshes) meshes->Request(id);             break;
                        case AssetType::Texture:     if (textures) textures->Request(id);         break;
                        case AssetType::Material:    if (materials) materials->Request(id);       break;
                        case AssetType::Environment: if (environments) environments->Request(id); break;
                        default: break; // skeletons and clips: AnimationSystem requests them
                    }
                }
            }
        }
        // A material's texture is requested when the material loads
        // (MaterialRegistry::FlushPending), so it needn't be done here
    }

} // namespace SceneAssets