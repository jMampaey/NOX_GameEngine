#include "asset_drag_drop.hpp"
#include "scene_edit.hpp"

#include <cmath>
#include <cstdio>

namespace AssetDragDrop {

    bool Add(AssetDragPayload& payload, const DraggedKind kind, const AssetID id, const char* name) {
        if (payload.count >= kMaxDraggedAssets) return false;
        DraggedAsset& item = payload.items[payload.count++];
        item.id   = id;
        item.kind = kind;
        std::snprintf(item.name, sizeof(item.name), "%s", name ? name : "");
        return true;
    }

    bool AddModel(AssetDragPayload& payload, const AssetID model, const char* name, const std::vector<AssetID>& meshes,
                  const std::vector<const char*>& meshNames) {
        if (meshes.empty() || payload.count + 1 + meshes.size() > kMaxDraggedAssets) return false;
        Add(payload, DraggedKind::Model, model, name);
        for (size_t i = 0; i < meshes.size(); ++i)
            Add(payload, DraggedKind::ModelMesh, meshes[i], i < meshNames.size() ? meshNames[i] : "");
        return true;
    }

    bool AcceptsField(const AssetDragPayload& payload, const AssetType fieldType, AssetID* outId) {
        if (payload.count != 1) return false;
        const DraggedAsset& item   = payload.items[0];
        DraggedKind wanted = DraggedKind::Mesh;
        switch (fieldType) {
            case AssetType::Mesh:     wanted = DraggedKind::Mesh;     break;
            case AssetType::Texture:  wanted = DraggedKind::Texture;  break;
            case AssetType::Material: wanted = DraggedKind::Material; break;
            case AssetType::Model:    return false; // no field holds a model
            case AssetType::Skeleton:
            case AssetType::AnimationClip: return false; // not draggable yet (step 3)
            case AssetType::Environment: return false; // nox.Environment's field: HDR step 5
        }
        if (item.kind != wanted || !item.id.IsValid()) return false;
        if (outId) *outId = item.id;
        return true;
    }

    bool AcceptsSceneView(const AssetDragPayload& payload) {
        if (payload.count == 0 || payload.count > kMaxDraggedAssets) return false;
        for (uint32_t i = 0; i < payload.count; ++i) {
            const DraggedAsset& item = payload.items[i];
            if (!item.id.IsValid()) return false;
            switch (item.kind) {
                case DraggedKind::Mesh: break;
                case DraggedKind::Model: // needs a mesh right after it
                    if (i + 1 >= payload.count || payload.items[i + 1].kind != DraggedKind::ModelMesh) return false;
                    break;
                case DraggedKind::ModelMesh: // only after its model (or the model's previous mesh)
                    if (i == 0 || (payload.items[i - 1].kind != DraggedKind::Model &&
                                   payload.items[i - 1].kind != DraggedKind::ModelMesh))
                        return false;
                    break;
                default: return false;
            }
        }
        return true;
    }

    uint32_t TopLevelCount(const AssetDragPayload& payload) {
        uint32_t count = 0;
        for (uint32_t i = 0; i < payload.count && i < kMaxDraggedAssets; ++i)
            if (payload.items[i].kind != DraggedKind::ModelMesh) ++count;
        return count;
    }

    std::vector<EntityID> CreateDropped(IScene* scene, const AssetDragPayload& payload,
                                        const std::vector<vec3>& positions, std::vector<AssetID>* meshes) {
        std::vector<EntityID> roots;
        if (!scene || !AcceptsSceneView(payload) || positions.size() < TopLevelCount(payload)) return roots;

        size_t   next   = 0;              // the next position
        EntityID parent = INVALID_ENTITY; // the model the ModelMesh items go under
        for (uint32_t i = 0; i < payload.count; ++i) {
            const DraggedAsset& item = payload.items[i];
            const char*         name = item.name[0] ? item.name : "Mesh";

            if (item.kind == DraggedKind::ModelMesh) {
                if (parent == INVALID_ENTITY) continue; // the model's entity couldn't be made
                const EntityID child = SceneEdit::CreateEntity(scene, name, parent); // at the parent's origin
                if (child == INVALID_ENTITY) continue;
                scene->SetMesh(child, item.id);
                if (meshes) meshes->push_back(item.id);
                continue;
            }

            const vec3     position = positions[next++];
            const EntityID entity   = SceneEdit::CreateEntity(scene, item.kind == DraggedKind::Model && !item.name[0]
                                                                         ? "Model" : name);
            parent = INVALID_ENTITY;
            if (entity == INVALID_ENTITY) continue;
            scene->SetLocalPosition(entity, position);
            if (item.kind == DraggedKind::Mesh) {
                scene->SetMesh(entity, item.id);
                if (meshes) meshes->push_back(item.id);
            } else {
                parent = entity; // a model: its meshes follow
            }
            roots.push_back(entity);
        }
        return roots;
    }

    bool AcceptsEntity(const AssetDragPayload& payload, AssetID* outId) {
        return AcceptsField(payload, AssetType::Mesh, outId);
    }

    bool AcceptsEntityMaterial(const AssetDragPayload& payload, AssetID* outId) {
        return AcceptsField(payload, AssetType::Material, outId);
    }

    vec3 DropPoint(const Ray& ray, const float hitDistance, const float maxGround, const float fallback) {
        const vec3& o = ray.origin;
        const vec3& d = ray.direction;
        if (hitDistance >= 0.f) return {o.x + d.x * hitDistance, o.y + d.y * hitDistance, o.z + d.z * hitDistance};

        // Ground plane: o.y + t * d.y = 0, in front of the camera only
        if (std::fabs(d.y) > 1e-6f) {
            const float t = -o.y / d.y;
            if (t > 0.f && t <= maxGround) return {o.x + d.x * t, 0.f, o.z + d.z * t};
        }
        return {o.x + d.x * fallback, o.y + d.y * fallback, o.z + d.z * fallback};
    }

    std::vector<vec3> SpreadPositions(const vec3& center, const vec3& right, const uint32_t count,
                                      const float spacing) {
        std::vector<vec3> positions;
        positions.reserve(count);
        const float first = -0.5f * spacing * static_cast<float>(count > 0 ? count - 1 : 0);
        for (uint32_t i = 0; i < count; ++i) {
            const float offset = first + spacing * static_cast<float>(i);
            positions.push_back({center.x + right.x * offset, center.y + right.y * offset,
                                 center.z + right.z * offset});
        }
        return positions;
    }

    vec3 GroundRight(const Ray& ray) {
        // right = up x forward, flattened (left-handed, +Y up: forward +Z → right +X)
        const float x = ray.direction.z;
        const float z = -ray.direction.x;
        const float length = std::sqrt(x * x + z * z);
        if (length < 1e-4f) return {1.f, 0.f, 0.f};
        return {x / length, 0.f, z / length};
    }

} // namespace AssetDragDrop