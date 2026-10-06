#include "asset_drag_drop.hpp"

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

    bool AcceptsField(const AssetDragPayload& payload, const AssetType fieldType, AssetID* outId) {
        if (payload.count != 1) return false;
        const DraggedAsset& item   = payload.items[0];
        DraggedKind wanted = DraggedKind::Mesh;
        switch (fieldType) {
            case AssetType::Mesh:     wanted = DraggedKind::Mesh;     break;
            case AssetType::Texture:  wanted = DraggedKind::Texture;  break;
            case AssetType::Material: wanted = DraggedKind::Material; break;
        }
        if (item.kind != wanted || !item.id.IsValid()) return false;
        if (outId) *outId = item.id;
        return true;
    }

    bool AcceptsSceneView(const AssetDragPayload& payload) {
        if (payload.count == 0 || payload.count > kMaxDraggedAssets) return false;
        for (uint32_t i = 0; i < payload.count; ++i)
            if (payload.items[i].kind != DraggedKind::Mesh || !payload.items[i].id.IsValid()) return false;
        return true;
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