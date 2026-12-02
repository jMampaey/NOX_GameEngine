#include "light_culling.hpp"
#include "frustum.hpp"

#include <algorithm>
#include <vector>

namespace nox::render {

    bool SphereInFrustum(const mat4& viewProj, const vec3& center, const float radius) {
        return Frustum::FromViewProj(viewProj).IntersectsSphere(center, radius);
    }

    uint32_t SelectPointLights(const PointLight* lights, const uint32_t count, const mat4& viewProj,
                               const vec3& cameraPosition, const uint32_t maxLights, PointLight* out) {
        if (!lights || !out || maxLights == 0) return 0;

        struct Candidate {
            uint32_t index;
            float    distanceSq;
        };
        // Reused between calls: one per view per frame, no allocation once grown
        thread_local std::vector<Candidate> visible;
        visible.clear();

        const Frustum frustum = Frustum::FromViewProj(viewProj); // once per view, not per light
        for (uint32_t i = 0; i < count; ++i) {
            const PointLight& light = lights[i];
            if (!(light.range > 0.f) || !(light.intensity > 0.f)) continue; // NaN too
            if (!frustum.IntersectsSphere(light.position, light.range)) continue;

            const vec3 d = light.position - cameraPosition;
            visible.push_back({i, d.x * d.x + d.y * d.y + d.z * d.z});
        }

        if (visible.size() > maxLights) {
            // Nearest first; stable, so equal distances keep the scene's order
            std::stable_sort(visible.begin(), visible.end(),
                             [](const Candidate& a, const Candidate& b) { return a.distanceSq < b.distanceSq; });
            visible.resize(maxLights);
        }

        for (size_t i = 0; i < visible.size(); ++i) out[i] = lights[visible[i].index];
        return static_cast<uint32_t>(visible.size());
    }

} // namespace nox::render