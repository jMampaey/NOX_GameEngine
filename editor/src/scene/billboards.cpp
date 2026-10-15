#include "billboards.hpp"
#include "billboard_icons.hpp"
#include "component_registry.hpp"
#include "editor_icons.hpp"
#include "i_scene.hpp"

#include <algorithm>
#include <cstring>

namespace nox::editor {

    bool BillboardFilter::Shows(const BillboardCategory category) const {
        switch (category) {
            case BillboardCategory::Light:  return lights;
            case BillboardCategory::Camera: return cameras;
            case BillboardCategory::Other:  return other;
        }
        return false;
    }

    namespace Billboards {

        namespace {
            bool Is(const ComponentInfo* info, const char* name) {
                return info && info->name && std::strcmp(info->name, name) == 0;
            }

            constexpr const char* kLightComponents[]  = {"nox.DirectionalLight", "nox.PointLight", "nox.Environment"};
            constexpr const char* kCameraComponents[] = {"nox.Camera", "nox.ThirdPersonCamera"};
        }

        bool Classify(const ComponentInfo* const* components, const uint32_t count, const char** outIcon,
                      BillboardCategory* outCategory) {
            if (!components) return false;

            bool anyBesidesTransform = false;
            bool light = false, camera = false;
            for (uint32_t i = 0; i < count; ++i) {
                const ComponentInfo* info = components[i];
                if (!info) continue;
                if (Is(info, "nox.Mesh")) return false; // visible already
                if (Is(info, "nox.Transform")) continue;
                anyBesidesTransform = true;
                for (const char* name : kLightComponents) light = light || Is(info, name);
                for (const char* name : kCameraComponents) camera = camera || Is(info, name);
            }
            if (!anyBesidesTransform) return false; // a plain empty

            // A camera wins, as in the Scene Tree (kMainComponentPriority)
            if (outCategory)
                *outCategory = camera ? BillboardCategory::Camera
                             : light  ? BillboardCategory::Light
                                      : BillboardCategory::Other;
            if (outIcon) *outIcon = EditorIcons::ForEntity(components, count);
            return true;
        }

        void Collect(IScene* scene, const BillboardFilter& filter, std::vector<EntityBillboard>& out) {
            out.clear();
            if (!scene) return;
            const ComponentRegistry* registry = scene->GetComponentRegistry();
            if (!registry) return;

            // Reused between frames: no allocation once the scene stops growing
            static std::vector<EntityID>             entities;
            static std::vector<ComponentTypeID>      types;
            static std::vector<const ComponentInfo*> infos;

            entities.resize(scene->GetAllEntities(nullptr, 0));
            entities.resize(entities.empty()
                                ? 0
                                : scene->GetAllEntities(entities.data(), static_cast<uint32_t>(entities.size())));
            std::sort(entities.begin(), entities.end()); // stable order: EntityID

            for (const EntityID entity : entities) {
                types.resize(scene->GetComponentTypes(entity, nullptr, 0));
                if (types.empty()) continue;
                types.resize(scene->GetComponentTypes(entity, types.data(), static_cast<uint32_t>(types.size())));

                infos.clear();
                for (const ComponentTypeID type : types) infos.push_back(registry->Find(type));

                EntityBillboard billboard;
                if (!Classify(infos.data(), static_cast<uint32_t>(infos.size()), &billboard.icon, &billboard.category))
                    continue;
                if (!filter.Shows(billboard.category)) continue;

                mat4 world;
                scene->GetWorldTransform(entity, &world);
                billboard.entity   = entity;
                billboard.position = {world.m[3][0], world.m[3][1], world.m[3][2]};
                out.push_back(billboard);
            }
        }

        void ToRendererItems(const std::vector<EntityBillboard>& billboards, const BillboardIconAtlas& atlas,
                             const float sizePixels, const EntityID selected, std::vector<Billboard>& out) {
            out.clear();
            if (!atlas.IsReady()) return;

            vec4       fallback;
            const bool hasFallback = atlas.UvFor(EditorIcons::Entity, &fallback);

            out.reserve(billboards.size());
            for (const EntityBillboard& b : billboards) {
                Billboard item;
                if (!atlas.UvFor(b.icon, &item.uvRect)) {
                    if (!hasFallback) continue;
                    item.uvRect = fallback;
                }
                item.position   = b.position;
                item.sizePixels = sizePixels;
                item.tint       = b.entity == selected ? kSelectedTint : kTint;
                out.push_back(item);
            }
        }

    } // namespace Billboards

} // namespace nox::editor