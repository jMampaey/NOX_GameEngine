#include "billboards.hpp"
#include "billboard_icons.hpp"
#include "component_registry.hpp"
#include "editor_icons.hpp"
#include "i_scene.hpp"
#include "math.hpp"

#include <algorithm>
#include <cmath>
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
                             const float sizePixels, const std::vector<EntityID>& selection,
                             std::vector<Billboard>& out) {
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
                const bool selected =
                    b.entity != INVALID_ENTITY && std::find(selection.begin(), selection.end(), b.entity) != selection.end();
                item.position   = b.position;
                item.sizePixels = sizePixels;
                item.tint       = selected ? kSelectedTint : kTint;
                out.push_back(item);
            }
        }

        void ToRendererItems(const std::vector<EntityBillboard>& billboards, const BillboardIconAtlas& atlas,
                             const float sizePixels, const EntityID selected, std::vector<Billboard>& out) {
            static thread_local std::vector<EntityID> one;
            one.clear();
            if (selected != INVALID_ENTITY) one.push_back(selected);
            ToRendererItems(billboards, atlas, sizePixels, one, out);
        }

        bool ProjectToPixel(const vec3& point, const mat4& viewProj, const float viewWidth, const float viewHeight,
                            float* outX, float* outY, float* outDepth) {
            // Row vector times row-major matrix, as the shader's mul(float4(p, 1), viewProj)
            const float(&m)[4][4] = viewProj.m;
            const float x = point.x * m[0][0] + point.y * m[1][0] + point.z * m[2][0] + m[3][0];
            const float y = point.x * m[0][1] + point.y * m[1][1] + point.z * m[2][1] + m[3][1];
            const float w = point.x * m[0][3] + point.y * m[1][3] + point.z * m[2][3] + m[3][3];
            if (!(w > 1e-5f)) return false; // behind the camera (or NaN)

            const float ndcX = x / w;
            const float ndcY = y / w;
            // floor(... + 0.5): the same whole pixel the billboard shader puts the anchor on
            if (outX) *outX = std::floor((ndcX * 0.5f + 0.5f) * viewWidth + 0.5f);
            if (outY) *outY = std::floor((0.5f - ndcY * 0.5f) * viewHeight + 0.5f);
            if (outDepth) *outDepth = w;
            return true;
        }

        EntityID PickAt(const std::vector<EntityBillboard>& billboards, const float mouseX, const float mouseY,
                        const mat4& view, const mat4& proj, const float viewWidth, const float viewHeight,
                        const float sizePixels, float* outDepth) {
            if (billboards.empty() || !(viewWidth > 0.f) || !(viewHeight > 0.f)) return INVALID_ENTITY;

            // The drawn square: billboard_layout.hpp's BillboardPixelRect (renderer
            // side, not on the editor's include path), whole pixels, extra pixel
            // right / below for odd sizes
            float edge = sizePixels >= 1.f ? std::floor(sizePixels + 0.5f) : 1.f;
            if (edge > kMaxBillboardPixels) edge = kMaxBillboardPixels;
            const float lo = -std::floor(edge * 0.5f);
            const float hi = lo + edge;

            const mat4 viewProj = Math::MatMul(view, proj);
            EntityID   best      = INVALID_ENTITY;
            float      bestDepth = 0.f;
            for (const EntityBillboard& b : billboards) {
                float px = 0.f, py = 0.f, depth = 0.f;
                if (!ProjectToPixel(b.position, viewProj, viewWidth, viewHeight, &px, &py, &depth)) continue;
                if (mouseX < px + lo || mouseX >= px + hi || mouseY < py + lo || mouseY >= py + hi) continue;
                if (best == INVALID_ENTITY || depth < bestDepth) {
                    best      = b.entity;
                    bestDepth = depth;
                }
            }
            if (best != INVALID_ENTITY && outDepth) *outDepth = bestDepth;
            return best;
        }

    } // namespace Billboards

} // namespace nox::editor