#include "picking.hpp"

#include "math.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

    // Row-vector transforms (p * M), matching the shaders
    vec3 TransformPoint(const vec3& p, const mat4& m, float* outW = nullptr) {
        const float w = p.x * m.m[0][3] + p.y * m.m[1][3] + p.z * m.m[2][3] + m.m[3][3];
        if (outW) *outW = w;
        return {p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
                p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
                p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2]};
    }

    vec3 TransformVector(const vec3& v, const mat4& m) {
        return {v.x * m.m[0][0] + v.y * m.m[1][0] + v.z * m.m[2][0],
                v.x * m.m[0][1] + v.y * m.m[1][1] + v.z * m.m[2][1],
                v.x * m.m[0][2] + v.y * m.m[1][2] + v.z * m.m[2][2]};
    }

    // A scale of 0 on any axis makes the world matrix non-invertible; such an
    // entity is invisible anyway, so it's simply not pickable
    bool IsDegenerate(const mat4& m) {
        constexpr float kEpsilon = 1e-8f;
        for (int r = 0; r < 3; ++r) {
            const float lengthSq = m.m[r][0] * m.m[r][0] + m.m[r][1] * m.m[r][1] + m.m[r][2] * m.m[r][2];
            if (lengthSq < kEpsilon) return true;
        }
        return false;
    }

} // namespace

namespace Picking {

Ray RayFromViewport(const float ndcX, const float ndcY, const mat4& view, const mat4& proj) {
    // Unproject a point on the near plane (depth 0) and one on the far plane (depth 1)
    const mat4 inverseViewProj = Math::Inverse(Math::MatMul(view, proj));

    float      wNear = 1.f, wFar = 1.f;
    const vec3 nearH = TransformPoint({ndcX, ndcY, 0.f}, inverseViewProj, &wNear);
    const vec3 farH  = TransformPoint({ndcX, ndcY, 1.f}, inverseViewProj, &wFar);

    const vec3 nearPoint = nearH / wNear;
    const vec3 farPoint  = farH / wFar;
    return {nearPoint, Math::Normalize(farPoint - nearPoint)};
}

bool IntersectAABB(const vec3& origin, const vec3& direction, const vec3& boxMin, const vec3& boxMax, float* outT) {
    float tMin = 0.f;      // hits behind the origin don't count
    float tMax = INFINITY;

    const float o[3]  = {origin.x, origin.y, origin.z};
    const float d[3]  = {direction.x, direction.y, direction.z};
    const float lo[3] = {boxMin.x, boxMin.y, boxMin.z};
    const float hi[3] = {boxMax.x, boxMax.y, boxMax.z};

    for (int axis = 0; axis < 3; ++axis) {
        if (fabsf(d[axis]) < 1e-12f) {
            // Parallel to this slab: must already be between its planes
            if (o[axis] < lo[axis] || o[axis] > hi[axis]) return false;
            continue;
        }
        const float inv = 1.f / d[axis];
        float t0 = (lo[axis] - o[axis]) * inv;
        float t1 = (hi[axis] - o[axis]) * inv;
        if (t0 > t1) {
            const float swap = t0;
            t0 = t1;
            t1 = swap;
        }
        if (t0 > tMin) tMin = t0;
        if (t1 < tMax) tMax = t1;
        if (tMin > tMax) return false;
    }

    if (outT) *outT = tMin;
    return true;
}

EntityID PickEntity(IScene* scene, const Ray& ray, const BoundsFn& bounds, float* outDistance) {
    if (!scene || !bounds) return INVALID_ENTITY;

    std::vector<EntityID> entities(scene->GetAllEntities(nullptr, 0));
    entities.resize(scene->GetAllEntities(entities.data(), static_cast<uint32_t>(entities.size())));

    EntityID best     = INVALID_ENTITY;
    float    bestDist = INFINITY;

    for (const EntityID entity : entities) {
        AssetID mesh;
        if (!scene->GetMesh(entity, &mesh)) continue;

        vec3 boxMin, boxMax;
        if (!bounds(mesh, &boxMin, &boxMax)) continue;

        mat4 world;
        scene->GetWorldTransform(entity, &world);
        if (IsDegenerate(world)) continue;

        // Into local space. The direction is NOT renormalised: that way the
        // local t is the same number as the world-space distance along the
        // unit world ray, whatever the entity's scale
        const mat4 toLocal = Math::Inverse(world);
        const vec3 localOrigin    = TransformPoint(ray.origin, toLocal);
        const vec3 localDirection = TransformVector(ray.direction, toLocal);

        float t = 0.f;
        if (IntersectAABB(localOrigin, localDirection, boxMin, boxMax, &t) && t < bestDist) {
            bestDist = t;
            best     = entity;
        }
    }

    if (outDistance && best != INVALID_ENTITY) *outDistance = bestDist;
    return best;
}

EntityID SelectInHierarchy(IScene* scene, const EntityID hit, const EntityID selected, const bool direct) {
    if (!scene || hit == INVALID_ENTITY || direct) return hit;

    // root ... hit (bounded, in case a broken hierarchy ever has a cycle)
    std::vector<EntityID> path;
    for (EntityID e = hit; e != INVALID_ENTITY && path.size() < 1024; e = scene->GetParent(e)) path.push_back(e);
    std::reverse(path.begin(), path.end());

    for (size_t i = 0; i + 1 < path.size(); ++i)
        if (path[i] == selected) return path[i + 1]; // one level deeper
    return path.front();                             // start (again) at the root
}

} // namespace Picking