#include "debug_draw_module.hpp"
#include "math.hpp"

#include <cmath>

namespace {
    // ── Physics colour scheme ──────────────────────────────────────────────
    // Hue identifies the shape, brightness identifies the motion type, so both
    // can be read at a glance from a single wireframe colour.
    vec3 ShapeColor(const ShapeType shape) {
        switch (shape) {
            case ShapeType::Box:     return {0.20f, 1.00f, 0.30f}; // green
            case ShapeType::Sphere:  return {0.25f, 0.65f, 1.00f}; // blue
            case ShapeType::Capsule: return {1.00f, 0.55f, 0.10f}; // orange
            default:                 return {1.00f, 0.20f, 1.00f}; // magenta = unknown
        }
    }

    // Trigger volumes (sensors): one colour for every shape
    const vec3 kTriggerColor = {1.00f, 0.90f, 0.15f}; // yellow

    float MotionBrightness(const MotionType motion) {
        switch (motion) {
            case MotionType::Dynamic:   return 1.00f;
            case MotionType::Kinematic: return 0.65f;
            case MotionType::Static:    return 0.35f;
            default:                    return 1.00f;
        }
    }

    // ── Tessellation budgets (points = 2 per segment) ──────────────────────
    constexpr uint32_t kCircleSegments = 32;
    constexpr uint32_t kArcSegments    = kCircleSegments / 2; // half circle (capsule caps)

    constexpr uint32_t kBoxPoints      = 12 * 2;
    constexpr uint32_t kCirclePoints   = kCircleSegments * 2;
    constexpr uint32_t kSpherePoints   = 3 * kCirclePoints;
    constexpr uint32_t kCapsulePoints  = (2 * kCircleSegments + 4 * kArcSegments + 4) * 2;
    constexpr uint32_t kCylinderSideLines = 8;
    constexpr uint32_t kCylinderPoints = (2 * kCircleSegments + kCylinderSideLines) * 2;
    constexpr uint32_t kConePoints     = kCirclePoints + 4 * 2;
    constexpr uint32_t kArcPoints      = (kCircleSegments + 2) * 2; // worst case: full 360° + 2 radii
    constexpr uint32_t kArrowPoints    = (1 + 4) * 2;

    static_assert(kCircleSegments % kCylinderSideLines == 0,
              "side lines must land on ring vertices");

    // Swept capsule: segments per traced curve between the start and end pose
    constexpr uint32_t kSweepSteps     = 12;

    constexpr float kEpsilon = 1e-6f;

    // ── Math helpers ───────────────────────────────────────────────────────
    // Row-vector transform, identical to the shaders' mul(float4(p, 1), M),
    // so rotated shapes line up with meshes and physics bodies.
    vec3 TransformPoint(const mat4& m, const vec3& p) {
        return {
            p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
            p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
            p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2],
        };
    }

    // Two unit vectors perpendicular to n and to each other (n must be unit length)
    void MakeBasis(const vec3& n, vec3& outU, vec3& outV) {
        const vec3 helper = fabsf(n.y) < 0.99f ? vec3{0.f, 1.f, 0.f} : vec3{1.f, 0.f, 0.f};
        outU = Math::Normalize(Math::Cross(helper, n));
        outV = Math::Cross(n, outU);
    }

    // Normalizes v into out; returns false for (near) zero-length vectors
    bool SafeNormalize(const vec3& v, vec3& out) {
        const float len = Math::Length(v);
        if (len < kEpsilon) return false;
        out = v / len;
        return true;
    }

    void Seg(std::vector<vec3>& out, const vec3& a, const vec3& b) {
        out.push_back(a);
        out.push_back(b);
    }

    void SegXf(std::vector<vec3>& out, const mat4& xf, const vec3& a, const vec3& b) {
        out.push_back(TransformPoint(xf, a));
        out.push_back(TransformPoint(xf, b));
    }

    // ── Shape generators (append world-space line points to out) ───────────

    // 12 edges of the unit cube (±1 per axis) under xf
    void AppendBox(std::vector<vec3>& out, const mat4& xf) {
        static const vec3 c[8] = {
            {-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},
            {-1, -1,  1}, {1, -1,  1}, {1, 1,  1}, {-1, 1,  1},
        };
        static const uint8_t e[24] = {0,1, 1,2, 2,3, 3,0,  4,5, 5,6, 6,7, 7,4,  0,4, 1,5, 2,6, 3,7};
        for (uint32_t i = 0; i < 24; i += 2) SegXf(out, xf, c[e[i]], c[e[i + 1]]);
    }

    // Ring in the plane spanned by u and v
    void AppendCircle(std::vector<vec3>& out, const vec3& center, const vec3& u, const vec3& v, const float r) {
        constexpr float step = 2.f * Math::PI / static_cast<float>(kCircleSegments);
        vec3 prev = center + u * r;
        for (uint32_t i = 1; i <= kCircleSegments; ++i) {
            const float a = step * static_cast<float>(i);
            const vec3 next = center + (u * cosf(a) + v * sinf(a)) * r;
            Seg(out, prev, next);
            prev = next;
        }
    }

    // Three great circles in the local frame of xf
    void AppendSphere(std::vector<vec3>& out, const mat4& xf, const float r) {
        const vec3 o = TransformPoint(xf, {0.f, 0.f, 0.f});
        const vec3 x = TransformPoint(xf, {1.f, 0.f, 0.f}) - o;
        const vec3 y = TransformPoint(xf, {0.f, 1.f, 0.f}) - o;
        const vec3 z = TransformPoint(xf, {0.f, 0.f, 1.f}) - o;
        AppendCircle(out, o, x, y, r); // XY
        AppendCircle(out, o, x, z, r); // XZ
        AppendCircle(out, o, y, z, r); // YZ
    }

    // Capsule along local Y: rings where caps meet the cylinder, four side
    // lines, and two half-circle arcs over each cap (XY and ZY planes)
    void AppendCapsule(std::vector<vec3>& out, const mat4& xf, const float r, const float h) {
        constexpr float ringStep = 2.f * Math::PI / static_cast<float>(kCircleSegments);
        for (uint32_t i = 0; i < kCircleSegments; ++i) {
            const float a0 = ringStep * static_cast<float>(i);
            const float a1 = ringStep * static_cast<float>(i + 1);
            const float c0 = cosf(a0) * r, s0 = sinf(a0) * r;
            const float c1 = cosf(a1) * r, s1 = sinf(a1) * r;
            SegXf(out, xf, {c0,  h, s0}, {c1,  h, s1});
            SegXf(out, xf, {c0, -h, s0}, {c1, -h, s1});
        }

        SegXf(out, xf, { r, -h, 0.f}, { r, h, 0.f});
        SegXf(out, xf, {-r, -h, 0.f}, {-r, h, 0.f});
        SegXf(out, xf, {0.f, -h,  r}, {0.f, h,  r});
        SegXf(out, xf, {0.f, -h, -r}, {0.f, h, -r});

        constexpr float arcStep = Math::PI / static_cast<float>(kArcSegments);
        for (uint32_t i = 0; i < kArcSegments; ++i) {
            const float a0 = arcStep * static_cast<float>(i);
            const float a1 = arcStep * static_cast<float>(i + 1);
            const float c0 = cosf(a0) * r, s0 = sinf(a0) * r;
            const float c1 = cosf(a1) * r, s1 = sinf(a1) * r;
            SegXf(out, xf, {c0,  h + s0, 0.f}, {c1,  h + s1, 0.f}); // top, XY
            SegXf(out, xf, {0.f, h + s0, c0},  {0.f, h + s1, c1});  // top, ZY
            SegXf(out, xf, {c0, -h - s0, 0.f}, {c1, -h - s1, 0.f}); // bottom, XY
            SegXf(out, xf, {0.f, -h - s0, c0}, {0.f, -h - s1, c1}); // bottom, ZY
        }
    }

    // Cylinder along local Y: top/bottom rings, evenly spaced side lines that sit
    // on ring vertices, and a cross on each cap so the flat ends read as discs.
    void AppendCylinder(std::vector<vec3>& out, const mat4& xf, const float r, const float h) {
        // Transform each ring vertex once; segments below index into these
        vec3 top[kCircleSegments];
        vec3 bot[kCircleSegments];
        constexpr float step = 2.f * Math::PI / static_cast<float>(kCircleSegments);
        for (uint32_t i = 0; i < kCircleSegments; ++i) {
            const float a = step * static_cast<float>(i);
            const float c = cosf(a) * r, s = sinf(a) * r;
            top[i] = TransformPoint(xf, {c,  h, s});
            bot[i] = TransformPoint(xf, {c, -h, s});
        }

        // Rings
        for (uint32_t i = 0; i < kCircleSegments; ++i) {
            const uint32_t n = (i + 1) % kCircleSegments;
            Seg(out, top[i], top[n]);
            Seg(out, bot[i], bot[n]);
        }

        // Side lines, snapped to ring vertices
        constexpr uint32_t sideStride = kCircleSegments / kCylinderSideLines;
        for (uint32_t i = 0; i < kCircleSegments; i += sideStride) {
            Seg(out, bot[i], top[i]);
        }
    }

    mat4 RotationOnly(const vec3& position, const vec3& eulerDegrees) {
        return Math::TRS(position, eulerDegrees, {1.f, 1.f, 1.f});
    }
}

// ── Lifecycle ──────────────────────────────────────────────────────────────

bool DebugDrawModule::Init(IRenderer* renderer, IPhysics* physics) {
    if (!renderer) return false;

    m_renderer = renderer;
    m_physics  = physics;

    m_bodyScratch.resize(kMaxPhysicsBodies);
    m_lineScratch.reserve(kCapsulePoints);

    m_points.reserve(kMaxPoints);
    m_pointsNext.reserve(kMaxPoints);
    m_records.reserve(4096);
    m_recordsNext.reserve(4096);
    m_labels.reserve(kMaxLabels);
    m_labelsNext.reserve(kMaxLabels);
    m_visibleLabels.reserve(kMaxLabels);
    return true;
}

void DebugDrawModule::Shutdown() {
    Clear();
    m_lineScratch.clear();
    m_bodyScratch.clear();
    m_renderer = nullptr;
    m_physics  = nullptr;
}

// ── Queue plumbing ─────────────────────────────────────────────────────────

uint32_t DebugDrawModule::BeginShape(const uint32_t maxPoints) const {
    if (m_points.size() + maxPoints > kMaxPoints) return kNoSpace;
    return static_cast<uint32_t>(m_points.size());
}

void DebugDrawModule::EndShape(const uint32_t first, const vec3& color, const DebugDrawOptions& options) {
    const uint32_t count = static_cast<uint32_t>(m_points.size()) - first;
    if (count < 2) return;

    ShapeRecord record;
    record.color     = color;
    record.timeLeft  = options.duration;
    record.first     = first;
    record.count     = count;
    record.depthTest = options.depthTest;
    m_records.push_back(record);
}

// ── Lines and markers ──────────────────────────────────────────────────────

void DebugDrawModule::DrawLine(const vec3& from, const vec3& to, const vec3& color, const DebugDrawOptions options) {
    const uint32_t first = BeginShape(2);
    if (first == kNoSpace) return;
    Seg(m_points, from, to);
    EndShape(first, color, options);
}

void DebugDrawModule::DrawArrow(const vec3& from, const vec3& to, const vec3& color, const DebugDrawOptions options) {
    const uint32_t first = BeginShape(kArrowPoints);
    if (first == kNoSpace) return;

    Seg(m_points, from, to);

    vec3 dir;
    const float length = Math::Length(to - from);
    if (SafeNormalize(to - from, dir)) {
        vec3 u, v;
        MakeBasis(dir, u, v);
        const float headLength = length * 0.2f;
        const float headWidth  = headLength * 0.4f;
        const vec3  base       = to - dir * headLength;
        Seg(m_points, to, base + u * headWidth);
        Seg(m_points, to, base - u * headWidth);
        Seg(m_points, to, base + v * headWidth);
        Seg(m_points, to, base - v * headWidth);
    }
    EndShape(first, color, options);
}

void DebugDrawModule::DrawPoint(const vec3& position, const float size, const vec3& color,
                                const DebugDrawOptions options) {
    const uint32_t first = BeginShape(6);
    if (first == kNoSpace) return;
    Seg(m_points, position - vec3{size, 0.f, 0.f}, position + vec3{size, 0.f, 0.f});
    Seg(m_points, position - vec3{0.f, size, 0.f}, position + vec3{0.f, size, 0.f});
    Seg(m_points, position - vec3{0.f, 0.f, size}, position + vec3{0.f, 0.f, size});
    EndShape(first, color, options);
}

void DebugDrawModule::DrawPolyline(const vec3* points, const uint32_t count, const bool closed, const vec3& color,
                                   const DebugDrawOptions options) {
    if (!points || count < 2) return;

    const uint32_t segments = count - 1 + (closed && count > 2 ? 1 : 0);
    const uint32_t first = BeginShape(segments * 2);
    if (first == kNoSpace) return;

    for (uint32_t i = 0; i + 1 < count; ++i) Seg(m_points, points[i], points[i + 1]);
    if (closed && count > 2) Seg(m_points, points[count - 1], points[0]);
    EndShape(first, color, options);
}

void DebugDrawModule::DrawAxes(const mat4& transform, const float size, const DebugDrawOptions options) {
    const vec3 o = TransformPoint(transform, {0.f, 0.f, 0.f});
    DrawLine(o, TransformPoint(transform, {size, 0.f, 0.f}), {1.f, 0.2f, 0.2f}, options); // X red
    DrawLine(o, TransformPoint(transform, {0.f, size, 0.f}), {0.2f, 1.f, 0.2f}, options); // Y green
    DrawLine(o, TransformPoint(transform, {0.f, 0.f, size}), {0.3f, 0.5f, 1.f}, options); // Z blue
}

// ── Boxes ──────────────────────────────────────────────────────────────────

void DebugDrawModule::DrawBox(const mat4& world, const vec3& color, const DebugDrawOptions options) {
    const uint32_t first = BeginShape(kBoxPoints);
    if (first == kNoSpace) return;
    AppendBox(m_points, world);
    EndShape(first, color, options);
}

void DebugDrawModule::DrawAABB(const vec3& min, const vec3& max, const vec3& color, const DebugDrawOptions options) {
    const vec3 center      = (min + max) * 0.5f;
    const vec3 halfExtents = (max - min) * 0.5f;
    DrawBox(Math::TRS(center, {0.f, 0.f, 0.f}, halfExtents), color, options);
}

// ── Round shapes ───────────────────────────────────────────────────────────

void DebugDrawModule::DrawSphere(const vec3& center, const float radius, const vec3& color,
                                 const DebugDrawOptions options) {
    const uint32_t first = BeginShape(kSpherePoints);
    if (first == kNoSpace) return;
    AppendSphere(m_points, Math::Translate(center), radius);
    EndShape(first, color, options);
}

void DebugDrawModule::DrawCircle(const vec3& center, const vec3& normal, const float radius, const vec3& color,
                                 const DebugDrawOptions options) {
    vec3 n;
    if (!SafeNormalize(normal, n)) return;

    const uint32_t first = BeginShape(kCirclePoints);
    if (first == kNoSpace) return;

    vec3 u, v;
    MakeBasis(n, u, v);
    AppendCircle(m_points, center, u, v, radius);
    EndShape(first, color, options);
}

void DebugDrawModule::DrawArc(const vec3& center, const vec3& normal, const vec3& forward, const float radius,
                              const float arcDegrees, const vec3& color, const DebugDrawOptions options) {
    vec3 n, f;
    if (!SafeNormalize(normal, n)) return;
    // Project forward onto the arc's plane; fall back to any in-plane direction
    if (!SafeNormalize(forward - n * Math::Dot(forward, n), f)) {
        vec3 unused;
        MakeBasis(n, f, unused);
    }
    const vec3 side = Math::Cross(n, f);

    const float arc = fminf(fabsf(arcDegrees), 360.f) * Math::TO_RAD;
    uint32_t segments = static_cast<uint32_t>(ceilf(static_cast<float>(kCircleSegments) * arc / (2.f * Math::PI)));
    if (segments < 2) segments = 2;

    const uint32_t first = BeginShape(kArcPoints);
    if (first == kNoSpace) return;

    const float start = -arc * 0.5f;
    const float step  = arc / static_cast<float>(segments);
    auto pointAt = [&](const float a) { return center + (f * cosf(a) + side * sinf(a)) * radius; };

    vec3 prev = pointAt(start);
    Seg(m_points, center, prev); // first radius
    for (uint32_t i = 1; i <= segments; ++i) {
        const vec3 next = pointAt(start + step * static_cast<float>(i));
        Seg(m_points, prev, next);
        prev = next;
    }
    Seg(m_points, prev, center); // last radius
    EndShape(first, color, options);
}

void DebugDrawModule::DrawCone(const vec3& apex, const vec3& direction, const float length,
                               const float halfAngleDegrees, const vec3& color, const DebugDrawOptions options) {
    vec3 d;
    if (!SafeNormalize(direction, d)) return;

    const uint32_t first = BeginShape(kConePoints);
    if (first == kNoSpace) return;

    vec3 u, v;
    MakeBasis(d, u, v);
    const float halfAngle  = fminf(fabsf(halfAngleDegrees), 89.f) * Math::TO_RAD;
    const float baseRadius = length * tanf(halfAngle);
    const vec3  baseCenter = apex + d * length;

    AppendCircle(m_points, baseCenter, u, v, baseRadius);
    Seg(m_points, apex, baseCenter + u * baseRadius);
    Seg(m_points, apex, baseCenter - u * baseRadius);
    Seg(m_points, apex, baseCenter + v * baseRadius);
    Seg(m_points, apex, baseCenter - v * baseRadius);
    EndShape(first, color, options);
}

void DebugDrawModule::DrawCylinder(const vec3& center, const vec3& eulerDegrees, const float radius,
                                   const float halfHeight, const vec3& color, const DebugDrawOptions options) {
    const uint32_t first = BeginShape(kCylinderPoints);
    if (first == kNoSpace) return;
    AppendCylinder(m_points, RotationOnly(center, eulerDegrees), radius, halfHeight);
    EndShape(first, color, options);
}

void DebugDrawModule::DrawCapsule(const vec3& center, const vec3& eulerDegrees, const float radius,
                                  const float halfHeight, const vec3& color, const DebugDrawOptions options) {
    const uint32_t first = BeginShape(kCapsulePoints);
    if (first == kNoSpace) return;
    AppendCapsule(m_points, RotationOnly(center, eulerDegrees), radius, halfHeight);
    EndShape(first, color, options);
}

// ── Sweeps ─────────────────────────────────────────────────────────────────

void DebugDrawModule::DrawSweptSphere(const vec3& from, const vec3& to, const float radius, const vec3& color,
                                      const DebugDrawOptions options) {
    const uint32_t first = BeginShape(2 * kSpherePoints + 4 * 2);
    if (first == kNoSpace) return;

    AppendSphere(m_points, Math::Translate(from), radius);
    AppendSphere(m_points, Math::Translate(to),   radius);

    // Silhouette lines perpendicular to the sweep direction
    vec3 d;
    if (SafeNormalize(to - from, d)) {
        vec3 u, v;
        MakeBasis(d, u, v);
        Seg(m_points, from + u * radius, to + u * radius);
        Seg(m_points, from - u * radius, to - u * radius);
        Seg(m_points, from + v * radius, to + v * radius);
        Seg(m_points, from - v * radius, to - v * radius);
    }
    EndShape(first, color, options);
}

void DebugDrawModule::DrawSweptCapsule(const vec3& from, const vec3& fromEuler, const vec3& to,
                                       const vec3& toEuler, const float radius, const float halfHeight,
                                       const vec3& color, const DebugDrawOptions options) {
    // Local-space extreme points traced along the sweep: both tips and the four sides
    const float r = radius, h = halfHeight;
    const vec3 extremes[6] = {
        {0.f, h + r, 0.f}, {0.f, -h - r, 0.f},
        { r, 0.f, 0.f}, {-r, 0.f, 0.f},
        {0.f, 0.f,  r}, {0.f, 0.f, -r},
    };
    constexpr uint32_t kExtremes = 6;

    const uint32_t first = BeginShape(2 * kCapsulePoints + kExtremes * kSweepSteps * 2);
    if (first == kNoSpace) return;

    // Capsules at the start and end pose
    AppendCapsule(m_points, RotationOnly(from, fromEuler), r, h);
    AppendCapsule(m_points, RotationOnly(to,   toEuler),   r, h);

    // Sample intermediate poses once, then trace each extreme point through them.
    // With no rotation the traces are straight lines; with rotation they curve.
    vec3 prev[kExtremes];
    for (uint32_t e = 0; e < kExtremes; ++e) prev[e] = TransformPoint(RotationOnly(from, fromEuler), extremes[e]);

    for (uint32_t step = 1; step <= kSweepSteps; ++step) {
        const float t     = static_cast<float>(step) / static_cast<float>(kSweepSteps);
        const vec3  pos   = Math::Lerp(from, to, t);
        const vec3  euler = Math::Lerp(fromEuler, toEuler, t);
        const mat4  xf    = RotationOnly(pos, euler);

        for (uint32_t e = 0; e < kExtremes; ++e) {
            const vec3 next = TransformPoint(xf, extremes[e]);
            Seg(m_points, prev[e], next);
            prev[e] = next;
        }
    }
    EndShape(first, color, options);
}

// ── Spatial helpers ────────────────────────────────────────────────────────

void DebugDrawModule::DrawFrustum(const mat4& viewProj, const vec3& color, const DebugDrawOptions options) {
    const uint32_t first = BeginShape(kBoxPoints);
    if (first == kNoSpace) return;

    // Unproject the 8 NDC corners (x, y in [-1, 1], z in [0, 1]) back to world space
    const mat4 inv = Math::Inverse(viewProj);
    vec3 corners[8];
    for (uint32_t i = 0; i < 8; ++i) {
        const float x = (i & 1) ? 1.f : -1.f;
        const float y = (i & 2) ? 1.f : -1.f;
        const float z = (i & 4) ? 1.f :  0.f;
        const float wx = x * inv.m[0][0] + y * inv.m[1][0] + z * inv.m[2][0] + inv.m[3][0];
        const float wy = x * inv.m[0][1] + y * inv.m[1][1] + z * inv.m[2][1] + inv.m[3][1];
        const float wz = x * inv.m[0][2] + y * inv.m[1][2] + z * inv.m[2][2] + inv.m[3][2];
        const float ww = x * inv.m[0][3] + y * inv.m[1][3] + z * inv.m[2][3] + inv.m[3][3];
        const float s  = fabsf(ww) > kEpsilon ? 1.f / ww : 1.f;
        corners[i] = {wx * s, wy * s, wz * s};
    }

    // Near face (0-3), far face (4-7), connecting edges
    static const uint8_t e[24] = {0,1, 1,3, 3,2, 2,0,  4,5, 5,7, 7,6, 6,4,  0,4, 1,5, 2,6, 3,7};
    for (uint32_t i = 0; i < 24; i += 2) Seg(m_points, corners[e[i]], corners[e[i + 1]]);
    EndShape(first, color, options);
}

void DebugDrawModule::DrawGrid(const vec3& center, const float cellSize, uint32_t halfCells, const vec3& color,
                               const DebugDrawOptions options) {
    if (cellSize <= 0.f || halfCells == 0) return;
    if (halfCells > 512) halfCells = 512;

    const uint32_t lines = 2 * halfCells + 1; // per direction
    const uint32_t first = BeginShape(lines * 2 * 2);
    if (first == kNoSpace) return;

    const float extent = cellSize * static_cast<float>(halfCells);
    for (uint32_t i = 0; i < lines; ++i) {
        const float offset = -extent + cellSize * static_cast<float>(i);
        Seg(m_points, center + vec3{offset, 0.f, -extent}, center + vec3{offset, 0.f, extent}); // along Z
        Seg(m_points, center + vec3{-extent, 0.f, offset}, center + vec3{extent, 0.f, offset}); // along X
    }
    EndShape(first, color, options);
}

// ── Text ───────────────────────────────────────────────────────────────────

void DebugDrawModule::DrawLabel(const vec3& position, const char* text, const vec3& color,
                                const DebugDrawOptions options) {
    if (!text || m_labels.size() >= kMaxLabels) return;

    LabelRecord record = {};
    record.label.position = position;
    record.label.color    = color;
    record.timeLeft       = options.duration;
    record.depthTest      = options.depthTest;

    // Bounded copy (strncpy would trip C4996 under /WX)
    uint32_t i = 0;
    for (; i + 1 < DebugLabel::MAX_TEXT && text[i] != '\0'; ++i) record.label.text[i] = text[i];
    record.label.text[i] = '\0';

    m_labels.push_back(record);
}

// ── Frame ──────────────────────────────────────────────────────────────────

void DebugDrawModule::Draw() {
    // The master switch gates every category; the category toggles keep their
    // own state underneath it
    const bool showLabels = m_settings.enabled && m_settings.labels;
    if (m_renderer && m_settings.enabled) {
        if (m_settings.physics)      RenderPhysics();
        if (m_settings.customShapes) RenderShapes();
        if (showLabels)              RenderLabels(); // last: text on top of the lines
    }

    // Snapshot for GetLabels(). Every Draw in a frame takes the same snapshot
    // (nothing ages in between)
    m_visibleLabels.clear();
    if (showLabels)
        for (const LabelRecord& record : m_labels) m_visibleLabels.push_back(record.label);
}

void DebugDrawModule::Advance(const float deltaTime) {
    // Age even when a category is hidden, so timed shapes still expire on schedule.
    // Runs after the frame's last Draw, which is why one-frame shapes still
    // reach every view
    AgeAndCompact(deltaTime);
}

void DebugDrawModule::Render(const float deltaTime) {
    Draw();
    Advance(deltaTime);
}

void DebugDrawModule::Clear() {
    m_points.clear();
    m_records.clear();
    m_labels.clear();
    m_visibleLabels.clear();
}

const DebugLabel* DebugDrawModule::GetLabels(uint32_t* outCount) const {
    if (outCount) *outCount = static_cast<uint32_t>(m_visibleLabels.size());
    return m_visibleLabels.empty() ? nullptr : m_visibleLabels.data();
}

void DebugDrawModule::RenderShapes() {
    // Merge adjacent records that share colour and depth mode into one draw.
    // Records are stored in queue order with contiguous point ranges, so
    // neighbouring records are always adjacent in m_points too.
    size_t i = 0;
    while (i < m_records.size()) {
        const ShapeRecord& head  = m_records[i];
        const bool         depth = head.depthTest && !m_settings.customXRay;
        uint32_t           count = head.count;

        size_t j = i + 1;
        while (j < m_records.size()) {
            const ShapeRecord& next = m_records[j];
            const bool sameColor = next.color.x == head.color.x && next.color.y == head.color.y &&
                                   next.color.z == head.color.z;
            const bool sameDepth = (next.depthTest && !m_settings.customXRay) == depth;
            if (!sameColor || !sameDepth || next.first != head.first + count) break;
            count += next.count;
            ++j;
        }

        m_renderer->DrawDebugLines(m_points.data() + head.first, count, head.color, depth);
        i = j;
    }
}

void DebugDrawModule::RenderLabels() {
    // One call per label: the renderer lays the text out and keeps the glyph
    // budget. X-ray shows labels through walls, like the custom shapes
    for (const LabelRecord& record : m_labels)
        m_renderer->DrawDebugText(record.label.position, record.label.text, record.label.color,
                                  record.depthTest && !m_settings.customXRay);
}

void DebugDrawModule::AgeAndCompact(const float deltaTime) {
    // Shapes: keep only those with time left, copying their points to the
    // swap buffer so the survivors stay contiguous and in order
    m_pointsNext.clear();
    m_recordsNext.clear();
    for (const ShapeRecord& record : m_records) {
        const float timeLeft = record.timeLeft - deltaTime;
        if (timeLeft <= 0.f) continue;

        ShapeRecord kept = record;
        kept.timeLeft = timeLeft;
        kept.first    = static_cast<uint32_t>(m_pointsNext.size());
        m_pointsNext.insert(m_pointsNext.end(), m_points.begin() + record.first,
                            m_points.begin() + record.first + record.count);
        m_recordsNext.push_back(kept);
    }
    m_points.swap(m_pointsNext);
    m_records.swap(m_recordsNext);

    // Labels
    m_labelsNext.clear();
    for (const LabelRecord& record : m_labels) {
        const float timeLeft = record.timeLeft - deltaTime;
        if (timeLeft <= 0.f) continue;
        LabelRecord kept = record;
        kept.timeLeft = timeLeft;
        m_labelsNext.push_back(kept);
    }
    m_labels.swap(m_labelsNext);
}

void DebugDrawModule::RenderPhysics() {
    if (!m_physics) return;
    if (!m_settings.physicsDynamic && !m_settings.physicsStatic && !m_settings.physicsKinematic) return;

    const uint32_t count = m_physics->GetDebugBodies(m_bodyScratch.data(),
                                                     static_cast<uint32_t>(m_bodyScratch.size()));

    for (uint32_t i = 0; i < count; ++i) {
        const DebugBodyInfo& body = m_bodyScratch[i];

        bool visible = true;
        switch (body.motionType) {
            case MotionType::Dynamic:   visible = m_settings.physicsDynamic;   break;
            case MotionType::Static:    visible = m_settings.physicsStatic;    break;
            case MotionType::Kinematic: visible = m_settings.physicsKinematic; break;
        }
        if (!visible) continue;
        DrawBody(body);
    }
}

void DebugDrawModule::DrawBodies(const DebugBodyInfo* bodies, const uint32_t count) {
    if (!m_renderer || !bodies) return;
    for (uint32_t i = 0; i < count; ++i) DrawBody(bodies[i]);
}

void DebugDrawModule::DrawBody(const DebugBodyInfo& body) {
    m_lineScratch.clear();
    switch (body.shape) {
        case ShapeType::Sphere:
            // halfExtents = (r, r, r). Rotation is applied so rolling is visible.
            AppendSphere(m_lineScratch, RotationOnly(body.position, body.eulerDegrees), body.halfExtents.x);
            break;
        case ShapeType::Capsule: {
            // halfExtents = (r, halfHeightOfCylinder + r, r)
            const float r = body.halfExtents.x;
            AppendCapsule(m_lineScratch, RotationOnly(body.position, body.eulerDegrees), r,
                          body.halfExtents.y - r);
            break;
        }
        case ShapeType::Box:
        default:
            // Unit cube (±1 per axis) scaled by half-extents
            AppendBox(m_lineScratch, Math::TRS(body.position, body.eulerDegrees, body.halfExtents));
            break;
    }

    // Colliders always show through geometry. Trigger volumes are yellow
    // whatever their shape: they push nothing, so they shouldn't read as solid.
    const vec3 color = body.sensor ? kTriggerColor : GetPhysicsColor(body.shape, body.motionType);
    m_renderer->DrawDebugLines(m_lineScratch.data(), static_cast<uint32_t>(m_lineScratch.size()), color,
                               false);
}

// ── Colours ────────────────────────────────────────────────────────────────

vec3 DebugDrawModule::GetPhysicsColor(const ShapeType shape, const MotionType motion) const {
    const vec3  c = ShapeColor(shape);
    const float b = MotionBrightness(motion);
    return {c.x * b, c.y * b, c.z * b};
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IDebugDraw* CreateDebugDraw() { return new DebugDrawModule(); }

extern "C" __declspec(dllexport) void DestroyDebugDraw(const IDebugDraw* debugDraw) { delete debugDraw; }