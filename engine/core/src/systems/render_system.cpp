#include "render_system.hpp"
#include "math.hpp"
#include "mesh_component.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace RenderSystem {

    namespace {
        // Every entity with component T, in EntityID order. Reuses `out`
        template <typename T>
        void EntitiesWith(IScene* scene, std::vector<EntityID>& out) {
            out.resize(scene->GetEntitiesWith(ComponentID<T>(), nullptr, 0));
            const uint32_t count =
                out.empty() ? 0 : scene->GetEntitiesWith(ComponentID<T>(), out.data(), static_cast<uint32_t>(out.size()));
            out.resize(count);
            std::sort(out.begin(), out.end()); // "the lowest EntityID" must not depend on storage order
        }

        // A multiplier as the lighting may use it: NaN and negative become 0
        float SafeScale(const float value) { return value > 0.f ? value : 0.f; }
    }

    LightingCounts CollectLighting(IScene* scene, std::vector<PointLight>* pointLights, SceneLighting* out) {
        LightingCounts counts;
        if (!out) return counts;
        *out = SceneLighting{};
        if (pointLights) pointLights->clear();
        if (!scene) return counts;

        static std::vector<EntityID> entities; // reused between frames

        // -- Directional light: the lowest EntityID ---------------------------
        EntitiesWith<DirectionalLightComponent>(scene, entities);
        counts.directionalLights = static_cast<uint32_t>(entities.size());
        for (const EntityID entity : entities) {
            const DirectionalLightComponent* light = scene->Get<DirectionalLightComponent>(entity);
            if (!light) continue;

            mat4 world;
            scene->GetWorldTransform(entity, &world);
            // Row 2 is the local Z axis in world space (times scale): the light
            // travels along -Z, like a camera on the same entity looks
            const vec3 direction = Math::Normalize(vec3{-world.m[2][0], -world.m[2][1], -world.m[2][2]});

            out->hasDirectional       = true;
            out->directionalDirection = direction.x == 0.f && direction.y == 0.f && direction.z == 0.f
                                            ? vec3{0.f, -1.f, 0.f} // zero scale: straight down
                                            : direction;
            out->directionalColor     = light->color;
            out->directionalIntensity = light->intensity;

            // Shadows (roadmap: Shadows, step 2): whether it casts them is the
            // light's; whether shadows are on at all is the project's (the renderer)
            out->directionalCastShadows = light->castShadows;
            out->shadowDepthBias        = light->depthBias;
            out->shadowNormalBias       = light->normalBias;
            break;
        }

        // -- Environment: the lowest EntityID, else the defaults --------------
        EntitiesWith<EnvironmentComponent>(scene, entities);
        counts.environments = static_cast<uint32_t>(entities.size());
        for (const EntityID entity : entities) {
            const EnvironmentComponent* environment = scene->Get<EnvironmentComponent>(entity);
            if (!environment) continue;
            out->skyColor         = environment->skyColor;
            out->groundColor      = environment->groundColor;
            out->ambientIntensity = environment->ambientIntensity;
            out->exposure         = environment->exposure;

            // The map by AssetID; Draw looks its handle up (HDR environment maps, step 3)
            out->environmentMap      = environment->environmentMap;
            out->iblIntensity        = SafeScale(environment->iblIntensity);
            out->skyIntensity        = SafeScale(environment->skyIntensity);
            out->environmentRotation = std::isfinite(environment->rotation) ? environment->rotation * Math::TO_RAD : 0.f;
            out->showSky             = environment->showSky;
            break;
        }

        // -- Point lights: all of them; the renderer culls per view -----------
        EntitiesWith<PointLightComponent>(scene, entities);
        counts.pointLights = static_cast<uint32_t>(entities.size());
        if (pointLights) {
            pointLights->reserve(entities.size());
            for (const EntityID entity : entities) {
                const PointLightComponent* light = scene->Get<PointLightComponent>(entity);
                if (!light) continue;

                mat4 world;
                scene->GetWorldTransform(entity, &world);

                PointLight point;
                point.position  = {world.m[3][0], world.m[3][1], world.m[3][2]};
                point.range     = light->range;
                point.color     = light->color;
                point.intensity = light->intensity;
                pointLights->push_back(point);
            }
            out->pointLights     = pointLights->empty() ? nullptr : pointLights->data();
            out->pointLightCount = static_cast<uint32_t>(pointLights->size());
        }
        return counts;
    }

    AssetID EnvironmentMapOf(IScene* scene) {
        if (!scene) return INVALID_ASSET;
        std::vector<EntityID> entities;
        EntitiesWith<EnvironmentComponent>(scene, entities);
        for (const EntityID entity : entities)
            if (const EnvironmentComponent* environment = scene->Get<EnvironmentComponent>(entity))
                return environment->environmentMap;
        return INVALID_ASSET;
    }

    void Draw(IScene* scene, const MeshRegistry* meshes, const MaterialRegistry* materials,
              const TextureRegistry* textures, IRenderer* renderer, const AnimationPoses* poses,
              const EnvironmentRegistry* environments) {
        if (!scene || !meshes || !renderer) return;

        // Lighting first: the renderer writes it into the view's frame
        // constants at the view's first draw
        static std::vector<PointLight> pointLights; // reused between frames
        SceneLighting                  lighting;
        CollectLighting(scene, &pointLights, &lighting);
        // The map's current handle, looked up every frame: a hot reload issues
        // a new one. Not loaded (or no registry): the hemisphere lights the frame
        lighting.environment = environments && lighting.environmentMap.IsValid()
                                   ? environments->Get(lighting.environmentMap)
                                   : INVALID_ENVIRONMENT;
        renderer->SetLighting(lighting);

        // Reused between frames — no allocation once the scene has stopped growing
        static std::vector<EntityID> entities;
        entities.resize(scene->GetAllEntities(nullptr, 0));
        const uint32_t count = entities.empty()
                                   ? 0
                                   : scene->GetAllEntities(entities.data(), static_cast<uint32_t>(entities.size()));

        // Resolve returns the white fallback for no, unloaded or deleted materials
        auto resolve = [&](const AssetID& id, const uint32_t tintOverride) {
            Material material = materials ? materials->Resolve(id, textures) : Material{};
            material.tint     = Math::CombineTint(material.tint, tintOverride);
            return material;
        };

        for (uint32_t i = 0; i < count; ++i) {
            const EntityID entity = entities[i];

            AssetID meshId;
            if (!scene->GetMesh(entity, &meshId)) continue;

            const MeshHandle mesh = meshes->Get(meshId);
            if (mesh == INVALID_MESH) continue; // not loaded (yet) — skip quietly

            // nox.Mesh's castShadows; GetMesh found the component, so this only
            // falls back to "casts" if the generic lookup somehow can't see it
            const MeshComponent* meshComponent = scene->Get<MeshComponent>(entity);
            const bool           castShadows   = !meshComponent || meshComponent->castShadows;

            AssetID  materialId;
            uint32_t tintOverride = 0xFFFFFFFF;
            scene->GetMaterial(entity, &materialId, &tintOverride);

            mat4 world;
            scene->GetWorldTransform(entity, &world);

            // Skinning matrices, when this entity is animated with its mesh's
            // skeleton (Skeletal animation step 4); otherwise the bind pose
            const mat4* joints     = nullptr;
            uint32_t    jointCount = 0;
            if (poses) {
                const EntityPose* pose = poses->Find(entity);
                if (pose && !pose->skinning.empty() && pose->skeleton == meshes->GetSkeleton(meshId)) {
                    joints     = pose->skinning.data();
                    jointCount = static_cast<uint32_t>(pose->skinning.size());
                }
            }

            // One draw per submesh (glTF import, D3). The entity's own material
            // overrides every submesh; without one, each submesh is drawn with
            // its default material. The tint override applies either way
            uint32_t          submeshCount = 0;
            const NoxSubmesh* submeshes    = meshes->GetSubmeshes(meshId, &submeshCount);
            if (!submeshes || submeshCount == 0) {
                // No table: the whole mesh
                renderer->DrawMesh(mesh, world, resolve(materialId, tintOverride), MeshRange{}, castShadows, joints,
                                   jointCount);
                continue;
            }

            const bool     overridden = materialId.IsValid();
            const Material entityMaterial = overridden ? resolve(materialId, tintOverride) : Material{};
            for (uint32_t s = 0; s < submeshCount; ++s) {
                const NoxSubmesh& submesh = submeshes[s];
                const MeshRange   range{submesh.firstIndex, submesh.indexCount};
                renderer->DrawMesh(mesh, world, overridden ? entityMaterial : resolve(submesh.defaultMaterial, tintOverride),
                                   range, castShadows, joints, jointCount);
            }
        }
    }

    uint32_t LightingWarningTracker::Update(const LightingCounts& counts) {
        uint32_t now = kNoLightingWarning;
        if (counts.directionalLights > 1) now |= kSeveralDirectionalLights;
        if (counts.environments > 1) now |= kSeveralEnvironments;

        const uint32_t started = now & ~m_active;
        m_active               = now;
        return started;
    }

} // namespace RenderSystem