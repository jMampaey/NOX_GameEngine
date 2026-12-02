#include "group_transform.hpp"
#include "math.hpp"

#include <algorithm>
#include <cmath>

namespace GroupTransform {

    std::vector<EntityID> TopMost(IScene* scene, const std::vector<EntityID>& entities) {
        std::vector<EntityID> result;
        if (!scene) return result;
        const auto listed = [&](const EntityID e) {
            return std::find(entities.begin(), entities.end(), e) != entities.end();
        };
        for (const EntityID entity : entities) {
            if (entity == INVALID_ENTITY || scene->GetEntityUUID(entity) == INVALID_ENTITY_UUID) continue;
            if (std::find(result.begin(), result.end(), entity) != result.end()) continue;
            bool covered = false;
            for (EntityID p = scene->GetParent(entity); p != INVALID_ENTITY && !covered; p = scene->GetParent(p))
                covered = listed(p);
            if (!covered) result.push_back(entity);
        }
        return result;
    }

    vec3 Pivot(IScene* scene, const std::vector<EntityID>& entities) {
        vec3 sum = {0.f, 0.f, 0.f};
        if (!scene || entities.empty()) return sum;
        for (const EntityID entity : entities) {
            mat4 world;
            scene->GetWorldTransform(entity, &world);
            sum.x += world.m[3][0];
            sum.y += world.m[3][1];
            sum.z += world.m[3][2];
        }
        const float n = static_cast<float>(entities.size());
        return {sum.x / n, sum.y / n, sum.z / n};
    }

    mat4 PivotFrame(const vec3& position, const mat4* orientation) {
        mat4 frame = Math::Identity();
        if (orientation) {
            // Rows 0..2 are the axes times the scale: keep only the directions
            for (int r = 0; r < 3; ++r) {
                const float x = orientation->m[r][0], y = orientation->m[r][1], z = orientation->m[r][2];
                const float length = std::sqrt(x * x + y * y + z * z);
                if (length > 1e-8f) {
                    frame.m[r][0] = x / length;
                    frame.m[r][1] = y / length;
                    frame.m[r][2] = z / length;
                }
            }
        }
        frame.m[3][0] = position.x;
        frame.m[3][1] = position.y;
        frame.m[3][2] = position.z;
        return frame;
    }

    mat4 Delta(const mat4& startPivot, const mat4& currentPivot) {
        // Row vectors: into the pivot's start frame, then out of its current one
        return Math::MatMul(Math::Inverse(startPivot), currentPivot);
    }

    std::vector<Start> Capture(IScene* scene, const std::vector<EntityID>& entities) {
        std::vector<Start> starts;
        if (!scene) return starts;
        starts.reserve(entities.size());
        for (const EntityID entity : entities) {
            Start start;
            start.entity = entity;
            scene->GetWorldTransform(entity, &start.world);
            starts.push_back(start);
        }
        return starts;
    }

    void Apply(IScene* scene, const std::vector<Start>& starts, const mat4& delta, const bool writePosition,
               const bool writeRotation, const bool writeScale) {
        if (!scene) return;
        for (const Start& start : starts) {
            if (scene->GetEntityUUID(start.entity) == INVALID_ENTITY_UUID) continue;

            // world = local * parentWorld, so local = world * inverse(parentWorld)
            mat4 local = Math::MatMul(start.world, delta);
            if (const EntityID parent = scene->GetParent(start.entity); parent != INVALID_ENTITY) {
                mat4 parentWorld;
                scene->GetWorldTransform(parent, &parentWorld);
                local = Math::MatMul(local, Math::Inverse(parentWorld));
            }

            vec3 position, rotation, scale;
            Math::DecomposeTRS(local, &position, &rotation, &scale);
            if (writePosition) scene->SetLocalPosition(start.entity, position);
            if (writeRotation) scene->SetLocalRotation(start.entity, rotation);
            if (writeScale) scene->SetLocalScale(start.entity, scale);
        }
    }

} // namespace GroupTransform