#include "cascade_math.hpp"

#include "math.hpp"

#include <cmath>
#include <initializer_list>
#include <limits>

namespace nox::render {

    namespace {
        bool Finite(const float v) { return std::isfinite(v); }
        bool Finite(const vec3& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }

        // p * M for a point (w = 1), row vectors
        vec3 TransformPoint(const vec3& p, const mat4& m) {
            return {p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
                    p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
                    p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2]};
        }

        // p * transpose(R) for the rotation in the upper 3x3: light space back to world
        vec3 InverseRotate(const vec3& p, const mat4& r) {
            return {p.x * r.m[0][0] + p.y * r.m[0][1] + p.z * r.m[0][2],
                    p.x * r.m[1][0] + p.y * r.m[1][1] + p.z * r.m[1][2],
                    p.x * r.m[2][0] + p.y * r.m[2][1] + p.z * r.m[2][2]};
        }

        // D3D orthographic projection (row vectors, depth 0..1) of the light-space box
        mat4 OrthoOffCenter(const float left, const float right, const float bottom, const float top,
                            const float zNear, const float zFar) {
            mat4 m    = {};
            m.m[0][0] = 2.f / (right - left);
            m.m[1][1] = 2.f / (top - bottom);
            m.m[2][2] = 1.f / (zFar - zNear);
            m.m[3][0] = -(right + left) / (right - left);
            m.m[3][1] = -(top + bottom) / (top - bottom);
            m.m[3][2] = -zNear / (zFar - zNear);
            m.m[3][3] = 1.f;
            return m;
        }

        uint32_t ClampU(const uint32_t v, const uint32_t lo, const uint32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

        // Where the last cascade's blend band starts
        float BandStart(const ShadowCascade& c) { return c.splitFar - kCascadeBlendBand * (c.splitFar - c.splitNear); }
    } // namespace

    void ComputeCascadeSplits(const float nearPlane, const float maxDistance, const uint32_t count,
                              const float lambda, float* outFar) {
        if (!outFar || count == 0) return;
        const float n = nearPlane > 1e-4f ? nearPlane : 1e-4f;
        const float f = maxDistance > n ? maxDistance : n;
        const float l = Math::Saturate(lambda);

        for (uint32_t i = 1; i <= count; ++i) {
            const float t       = static_cast<float>(i) / static_cast<float>(count);
            const float logSplit = n * std::pow(f / n, t);
            const float even     = n + (f - n) * t;
            outFar[i - 1]        = l * logSplit + (1.f - l) * even;
        }
        outFar[count - 1] = f; // exactly, whatever pow rounded to
    }

    mat4 LightViewMatrix(const vec3& direction) {
        if (!Finite(direction)) return Math::Identity();
        const vec3 f = Math::Normalize(direction);
        if (Math::LengthSquared(f) < 0.5f) return Math::Identity();

        // Any up that isn't parallel to the light: world Y, or Z for a light
        // (almost) straight up or down
        const vec3 up = std::fabs(f.y) > 0.99f ? vec3{0.f, 0.f, 1.f} : vec3{0.f, 1.f, 0.f};
        const vec3 r  = Math::Normalize(Math::Cross(up, f));
        const vec3 u  = Math::Cross(f, r);

        mat4 view    = Math::Identity();
        view.m[0][0] = r.x; view.m[0][1] = u.x; view.m[0][2] = f.x;
        view.m[1][0] = r.y; view.m[1][1] = u.y; view.m[1][2] = f.y;
        view.m[2][0] = r.z; view.m[2][1] = u.z; view.m[2][2] = f.z;
        return view;
    }

    ShadowCascades BuildShadowCascades(const mat4& view, const mat4& proj, const vec3& direction,
                                       const CascadeSettings& settings) {
        ShadowCascades result;

        // A perspective projection (CameraMath::Perspective): w = view z,
        // depth = z * m22 + m32. Anything else has no near / far to split
        const float m00 = proj.m[0][0], m11 = proj.m[1][1], m22 = proj.m[2][2], m32 = proj.m[3][2];
        if (!Finite(m00) || !Finite(m11) || !Finite(m22) || !Finite(m32)) return result;
        if (std::fabs(proj.m[2][3] - 1.f) > 1e-4f || std::fabs(proj.m[3][3]) > 1e-4f) return result;
        if (m00 <= 0.f || m11 <= 0.f || std::fabs(m22) < 1e-8f) return result;

        const float cameraNear = -m32 / m22;
        const float cameraFar  = std::fabs(1.f - m22) < 1e-8f ? std::numeric_limits<float>::infinity() : m32 / (1.f - m22);
        if (!Finite(cameraNear) || cameraNear <= 0.f || !(cameraFar > cameraNear)) return result;

        const float maxDistance = settings.maxDistance < cameraFar ? settings.maxDistance : cameraFar;
        if (!(maxDistance > cameraNear) || !Finite(maxDistance)) return result;

        if (!Finite(direction) || Math::LengthSquared(direction) < 1e-12f) return result;

        const uint32_t count      = ClampU(settings.cascadeCount, 1, kMaxShadowCascades);
        const uint32_t resolution = ClampU(settings.resolution, 64, 8192);
        const float    lambda     = Finite(settings.splitLambda) ? settings.splitLambda : 0.7f;

        float splitFar[kMaxShadowCascades] = {};
        ComputeCascadeSplits(cameraNear, maxDistance, count, lambda, splitFar);

        const mat4 invView   = Math::Inverse(view);
        const mat4 lightView = LightViewMatrix(direction);

        for (uint32_t i = 0; i < count; ++i) {
            ShadowCascade& c = result.cascades[i];
            c.splitNear      = i == 0 ? cameraNear : splitFar[i - 1];
            c.splitFar       = splitFar[i];

            // The slice's eight corners in view space: at depth z the view
            // reaches z / m00 to the sides and z / m11 up and down. The frustum
            // is symmetric, so the corners' average lies on the view axis and
            // the sphere around it has the same radius wherever the camera looks
            vec3  cornersView[8];
            int   k = 0;
            for (const float z : {c.splitNear, c.splitFar})
                for (const float sy : {-1.f, 1.f})
                    for (const float sx : {-1.f, 1.f}) cornersView[k++] = {sx * z / m00, sy * z / m11, z};

            const vec3 centerView = {0.f, 0.f, (c.splitNear + c.splitFar) * 0.5f};
            float      radius     = 0.f;
            for (const vec3& corner : cornersView) {
                const float d = Math::Length(corner - centerView);
                if (d > radius) radius = d;
            }
            // Rounded up to 1/16 m: float noise in the corners can't change the map's size
            radius = std::ceil(radius * 16.f) / 16.f;

            // Into light space, snapped to whole texels across the light
            const float texel       = 2.f * radius / static_cast<float>(resolution);
            const vec3  centerWorld = TransformPoint(centerView, invView);
            vec3        centerLight = TransformPoint(centerWorld, lightView);
            centerLight.x           = std::round(centerLight.x / texel) * texel;
            centerLight.y           = std::round(centerLight.y / texel) * texel;

            const float left = centerLight.x - radius, right = centerLight.x + radius;
            const float bottom = centerLight.y - radius, top = centerLight.y + radius;
            const float zNear = centerLight.z - radius, zFar = centerLight.z + radius;

            c.viewProj  = Math::MatMul(lightView, OrthoOffCenter(left, right, bottom, top, zNear, zFar));
            c.casterVolume = Frustum::FromViewProj(
                Math::MatMul(lightView, OrthoOffCenter(left, right, bottom, top, zNear - kCasterReach, zFar)));
            c.center    = InverseRotate(centerLight, lightView);
            c.radius    = radius;
            c.texelSize = texel;
        }

        result.lightView = lightView;
        result.count     = count;
        result.valid     = true;
        return result;
    }

    uint32_t CascadeCasterMask(const ShadowCascades& cascades, const vec3& localMin, const vec3& localMax,
                               const mat4& world) {
        if (!cascades.valid) return 0;
        uint32_t mask = 0;
        for (uint32_t i = 0; i < cascades.count; ++i)
            if (cascades.cascades[i].casterVolume.IntersectsBox(localMin, localMax, world)) mask |= 1u << i;
        return mask;
    }

    int SelectCascade(const ShadowCascades& cascades, const float viewDepth) {
        if (!cascades.valid || !Finite(viewDepth)) return -1;
        for (uint32_t i = 0; i < cascades.count; ++i)
            if (viewDepth <= cascades.cascades[i].splitFar) return static_cast<int>(i);
        return -1;
    }

    float CascadeBlendWeight(const ShadowCascades& cascades, const int index, const float viewDepth) {
        if (!cascades.valid || index < 0 || static_cast<uint32_t>(index) + 1 >= cascades.count) return 0.f;
        const ShadowCascade& c     = cascades.cascades[index];
        const float          start = BandStart(c);
        if (c.splitFar <= start) return 0.f;
        return Math::Saturate((viewDepth - start) / (c.splitFar - start));
    }

    float ShadowFadeOut(const ShadowCascades& cascades, const float viewDepth) {
        if (!cascades.valid || cascades.count == 0) return 0.f;
        const ShadowCascade& last  = cascades.cascades[cascades.count - 1];
        const float          start = BandStart(last);
        if (last.splitFar <= start) return viewDepth <= last.splitFar ? 1.f : 0.f;
        return 1.f - Math::Saturate((viewDepth - start) / (last.splitFar - start));
    }

} // namespace nox::render