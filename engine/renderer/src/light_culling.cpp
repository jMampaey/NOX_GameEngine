#include "light_culling.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace nox::render {

    bool SphereInFrustum(const mat4& m, const vec3& center, const float radius) {
        // Row vectors: clip = (x, y, z, 1) * M, so clip.k = dot(p, column k).
        // The six planes, as columns combined (Gribb/Hartmann, D3D depth 0..w):
        //   left  w + x >= 0     right  w - x >= 0
        //   bottom w + y >= 0    top    w - y >= 0
        //   near  z >= 0         far    w - z >= 0
        auto column = [&m](const int k, float out[4]) {
            for (int r = 0; r < 4; ++r) out[r] = m.m[r][k];
        };
        float cx[4], cy[4], cz[4], cw[4];
        column(0, cx);
        column(1, cy);
        column(2, cz);
        column(3, cw);

        float planes[6][4];
        for (int i = 0; i < 4; ++i) {
            planes[0][i] = cw[i] + cx[i];
            planes[1][i] = cw[i] - cx[i];
            planes[2][i] = cw[i] + cy[i];
            planes[3][i] = cw[i] - cy[i];
            planes[4][i] = cz[i];
            planes[5][i] = cw[i] - cz[i];
        }

        for (const auto& p : planes) {
            const float length = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            if (length < 1e-12f) continue; // degenerate plane: no information
            const float distance = (p[0] * center.x + p[1] * center.y + p[2] * center.z + p[3]) / length;
            if (distance < -radius) return false; // wholly outside this plane
        }
        return true;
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

        for (uint32_t i = 0; i < count; ++i) {
            const PointLight& light = lights[i];
            if (!(light.range > 0.f) || !(light.intensity > 0.f)) continue; // NaN too
            if (!SphereInFrustum(viewProj, light.position, light.range)) continue;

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