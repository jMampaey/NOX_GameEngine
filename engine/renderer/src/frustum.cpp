#include "frustum.hpp"

#include <cmath>

namespace nox::render {

    namespace {
        bool Finite(const float v) { return std::isfinite(v); }
        bool Finite(const vec3& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }

        float Dot(const vec3& a, const vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

        // Signed distance of a point to a plane (positive inside)
        float Distance(const FrustumPlane& plane, const vec3& p) { return Dot(plane.normal, p) + plane.distance; }
    } // namespace

    Frustum Frustum::FromViewProj(const mat4& m) {
        // Row vectors: clip = (x, y, z, 1) * M, so clip.k = dot(p, column k).
        // The six planes, as columns combined (D3D depth 0..w):
        //   left   w + x >= 0     right  w - x >= 0
        //   bottom w + y >= 0     top    w - y >= 0
        //   near   z >= 0         far    w - z >= 0
        float column[4][4];
        for (int k = 0; k < 4; ++k)
            for (int r = 0; r < 4; ++r) column[k][r] = m.m[r][k];
        const float* cx = column[0];
        const float* cy = column[1];
        const float* cz = column[2];
        const float* cw = column[3];

        float raw[PlaneCount][4];
        for (int i = 0; i < 4; ++i) {
            raw[Left][i]   = cw[i] + cx[i];
            raw[Right][i]  = cw[i] - cx[i];
            raw[Bottom][i] = cw[i] + cy[i];
            raw[Top][i]    = cw[i] - cy[i];
            raw[Near][i]   = cz[i];
            raw[Far][i]    = cw[i] - cz[i];
        }

        Frustum frustum;
        for (int p = 0; p < PlaneCount; ++p) {
            const float length = std::sqrt(raw[p][0] * raw[p][0] + raw[p][1] * raw[p][1] + raw[p][2] * raw[p][2]);
            if (!Finite(length) || length < 1e-12f || !Finite(raw[p][3])) continue; // degenerate: no information
            FrustumPlane& plane = frustum.m_planes[p];
            plane.normal        = {raw[p][0] / length, raw[p][1] / length, raw[p][2] / length};
            plane.distance      = raw[p][3] / length;
            plane.valid         = true;
        }
        return frustum;
    }

    bool Frustum::IntersectsSphere(const vec3& center, const float radius) const {
        if (!Finite(center) || !Finite(radius)) return true;
        for (const FrustumPlane& plane : m_planes) {
            if (!plane.valid) continue;
            if (Distance(plane, center) < -radius) return false; // wholly outside this plane
        }
        return true;
    }

    bool Frustum::IntersectsBox(const vec3& localMin, const vec3& localMax, const mat4& world) const {
        if (!Finite(localMin) || !Finite(localMax)) return true;
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                if (!Finite(world.m[r][c])) return true;

        // The box as a centre and three half-axes in world space: row k of the
        // matrix is where local axis k goes (p' = p * M)
        const vec3  localCenter = {(localMin.x + localMax.x) * 0.5f, (localMin.y + localMax.y) * 0.5f,
                                   (localMin.z + localMax.z) * 0.5f};
        const vec3  half        = {std::fabs(localMax.x - localMin.x) * 0.5f, std::fabs(localMax.y - localMin.y) * 0.5f,
                                   std::fabs(localMax.z - localMin.z) * 0.5f};
        const vec3  axisX       = {world.m[0][0], world.m[0][1], world.m[0][2]};
        const vec3  axisY       = {world.m[1][0], world.m[1][1], world.m[1][2]};
        const vec3  axisZ       = {world.m[2][0], world.m[2][1], world.m[2][2]};
        const vec3  center      = {
            localCenter.x * axisX.x + localCenter.y * axisY.x + localCenter.z * axisZ.x + world.m[3][0],
            localCenter.x * axisX.y + localCenter.y * axisY.y + localCenter.z * axisZ.y + world.m[3][1],
            localCenter.x * axisX.z + localCenter.y * axisY.z + localCenter.z * axisZ.z + world.m[3][2],
        };

        for (const FrustumPlane& plane : m_planes) {
            if (!plane.valid) continue;
            // How far the box reaches towards the plane's inside from its centre
            const float reach = half.x * std::fabs(Dot(plane.normal, axisX)) +
                                half.y * std::fabs(Dot(plane.normal, axisY)) +
                                half.z * std::fabs(Dot(plane.normal, axisZ));
            if (Distance(plane, center) < -reach) return false; // wholly outside this plane
        }
        return true;
    }

} // namespace nox::render