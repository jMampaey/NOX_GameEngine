#include "render_system.hpp"
#include "math.hpp"

#include <vector>

namespace RenderSystem {

    void Draw(IScene* scene, const MeshRegistry* meshes, const MaterialRegistry* materials,
              const TextureRegistry* textures, IRenderer* renderer) {
        if (!scene || !meshes || !renderer) return;

        // Reused between frames — no allocation once the scene has stopped growing
        static std::vector<EntityID> entities;
        entities.resize(scene->GetAllEntities(nullptr, 0));
        const uint32_t count = entities.empty()
                                   ? 0
                                   : scene->GetAllEntities(entities.data(), static_cast<uint32_t>(entities.size()));

        for (uint32_t i = 0; i < count; ++i) {
            const EntityID entity = entities[i];

            AssetID meshId;
            if (!scene->GetMesh(entity, &meshId)) continue;

            const MeshHandle mesh = meshes->Get(meshId);
            if (mesh == INVALID_MESH) continue; // not loaded (yet) — skip quietly

            MaterialHandle materialHandle = INVALID_MATERIAL;
            uint32_t       tintOverride   = 0xFFFFFFFF;
            scene->GetMaterial(entity, &materialHandle, &tintOverride);

            // Resolve returns the white fallback for no / deleted materials
            Material material = materials ? materials->Resolve(materialHandle, textures) : Material{};
            material.tint     = Math::CombineTint(material.tint, tintOverride);

            mat4 world;
            scene->GetWorldTransform(entity, &world);
            renderer->DrawMesh(mesh, world, material);
        }
    }

} // namespace RenderSystem
