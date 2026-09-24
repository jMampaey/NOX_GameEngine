#include "debug_draw_module.hpp"
#include "math.hpp"

#include <cmath>

// ── Physics colour scheme ──────────────────────────────────────────────────
// Hue identifies the shape, brightness identifies the motion type, so both
// can be read at a glance from a single wireframe colour.
namespace {
    vec3 ShapeColor(const ShapeType shape) {
        switch (shape) {
            case ShapeType::Box:     return {0.20f, 1.00f, 0.30f}; // green
            case ShapeType::Sphere:  return {0.25f, 0.65f, 1.00f}; // blue
            case ShapeType::Capsule: return {1.00f, 0.55f, 0.10f}; // orange
            default:                 return {1.00f, 0.20f, 1.00f}; // magenta = unknown
        }
    }

    float MotionBrightness(const MotionType motion) {
        switch (motion) {
            case MotionType::Dynamic:   return 1.00f;
            case MotionType::Kinematic: return 0.65f;
            case MotionType::Static:    return 0.35f;
            default:                    return 1.00f;
        }
    }

    // ── Shape tessellation ─────────────────────────────────────────────────
    constexpr uint32_t kCircleSegments = 32;                 // full circle
    constexpr uint32_t kArcSegments    = kCircleSegments / 2; // half circle (capsule caps)

    // Points each shape expands to (2 per segment)
    constexpr uint32_t kSpherePoints  = 3 * kCircleSegments * 2;
    constexpr uint32_t kCapsulePoints = (2 * kCircleSegments + 4 * kArcSegments + 4) * 2;

    // Row-vector transform, identical to the shaders' mul(float4(p, 1), M),
    // so rotated shapes line up with meshes and debug boxes.
    vec3 TransformPoint(const mat4& m, const vec3& p) {
        return {
            p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
            p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
            p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2],
        };
    }

    void AppendSegment(std::vector<vec3>& out, const mat4& xf, const vec3& a, const vec3& b) {
        out.push_back(TransformPoint(xf, a));
        out.push_back(TransformPoint(xf, b));
    }

    // Three great circles around the local origin
    void AppendSphere(std::vector<vec3>& out, const mat4& xf, const float r) {
        constexpr float step = 2.f * Math::PI / static_cast<float>(kCircleSegments);
        for (uint32_t i = 0; i < kCircleSegments; ++i) {
            const float a0 = step * static_cast<float>(i);
            const float a1 = step * static_cast<float>(i + 1);
            const float c0 = cosf(a0) * r, s0 = sinf(a0) * r;
            const float c1 = cosf(a1) * r, s1 = sinf(a1) * r;

            AppendSegment(out, xf, {c0, s0, 0.f}, {c1, s1, 0.f}); // XY
            AppendSegment(out, xf, {c0, 0.f, s0}, {c1, 0.f, s1}); // XZ
            AppendSegment(out, xf, {0.f, c0, s0}, {0.f, c1, s1}); // YZ
        }
    }

    // Capsule along local Y: two rings where the caps meet the cylinder,
    // four side lines, and two half-circle arcs per cap (XY and ZY planes)
    void AppendCapsule(std::vector<vec3>& out, const mat4& xf, const float r, const float h) {
        // Rings at ±h
        constexpr float ringStep = 2.f * Math::PI / static_cast<float>(kCircleSegments);
        for (uint32_t i = 0; i < kCircleSegments; ++i) {
            const float a0 = ringStep * static_cast<float>(i);
            const float a1 = ringStep * static_cast<float>(i + 1);
            const float c0 = cosf(a0) * r, s0 = sinf(a0) * r;
            const float c1 = cosf(a1) * r, s1 = sinf(a1) * r;

            AppendSegment(out, xf, {c0,  h, s0}, {c1,  h, s1});
            AppendSegment(out, xf, {c0, -h, s0}, {c1, -h, s1});
        }

        // Side lines
        AppendSegment(out, xf, { r, -h, 0.f}, { r, h, 0.f});
        AppendSegment(out, xf, {-r, -h, 0.f}, {-r, h, 0.f});
        AppendSegment(out, xf, {0.f, -h,  r}, {0.f, h,  r});
        AppendSegment(out, xf, {0.f, -h, -r}, {0.f, h, -r});

        // Cap arcs: angle 0..PI sweeps from +X (or +Z) over the pole to -X (or -Z)
        constexpr float arcStep = Math::PI / static_cast<float>(kArcSegments);
        for (uint32_t i = 0; i < kArcSegments; ++i) {
            const float a0 = arcStep * static_cast<float>(i);
            const float a1 = arcStep * static_cast<float>(i + 1);
            const float c0 = cosf(a0) * r, s0 = sinf(a0) * r;
            const float c1 = cosf(a1) * r, s1 = sinf(a1) * r;

            AppendSegment(out, xf, {c0,  h + s0, 0.f}, {c1,  h + s1, 0.f}); // top, XY
            AppendSegment(out, xf, {0.f, h + s0, c0},  {0.f, h + s1, c1});  // top, ZY
            AppendSegment(out, xf, {c0, -h - s0, 0.f}, {c1, -h - s1, 0.f}); // bottom, XY
            AppendSegment(out, xf, {0.f, -h - s0, c0}, {0.f, -h - s1, c1}); // bottom, ZY
        }
    }
}

// ── Lifecycle ──────────────────────────────────────────────────────────────

bool DebugDrawModule::Init(IRenderer* renderer, IPhysics* physics) {
    if (!renderer) return false;

    m_renderer = renderer;
    m_physics  = physics;

    m_bodyScratch.resize(kMaxPhysicsBodies);
    m_lineScratch.reserve(kCapsulePoints > kSpherePoints ? kCapsulePoints : kSpherePoints);
    m_queuedBoxes.reserve(kMaxQueuedBoxes);
    m_queuedPoints.reserve(kMaxQueuedPoints);
    m_queuedBatches.reserve(256);
    return true;
}

void DebugDrawModule::Shutdown() {
    m_queuedBoxes.clear();
    m_queuedPoints.clear();
    m_queuedBatches.clear();
    m_lineScratch.clear();
    m_bodyScratch.clear();
    m_renderer = nullptr;
    m_physics  = nullptr;
}

// ── Free-standing shapes ───────────────────────────────────────────────────

bool DebugDrawModule::BeginQueuedLines(const vec3& color, const uint32_t pointCount) {
    if (m_queuedPoints.size() + pointCount > kMaxQueuedPoints) return false;

    // Extend the last batch when the colour matches — fewer draw calls when
    // the same colour is used for many shapes in a row
    const bool extend = !m_queuedBatches.empty() &&
                        m_queuedBatches.back().color.x == color.x &&
                        m_queuedBatches.back().color.y == color.y &&
                        m_queuedBatches.back().color.z == color.z;
    if (!extend) {
        LineBatch batch;
        batch.color = color;
        batch.first = static_cast<uint32_t>(m_queuedPoints.size());
        m_queuedBatches.push_back(batch);
    }
    return true;
}

void DebugDrawModule::EndQueuedLines() {
    LineBatch& batch = m_queuedBatches.back();
    batch.count = static_cast<uint32_t>(m_queuedPoints.size()) - batch.first;
}

void DebugDrawModule::DrawLine(const vec3& from, const vec3& to, const vec3& color) {
    if (!BeginQueuedLines(color, 2)) return;
    m_queuedPoints.push_back(from);
    m_queuedPoints.push_back(to);
    EndQueuedLines();
}

void DebugDrawModule::DrawBox(const mat4& world, const vec3& color) {
    if (m_queuedBoxes.size() >= kMaxQueuedBoxes) return;
    m_queuedBoxes.push_back({world, color});
}

void DebugDrawModule::DrawSphere(const vec3& center, const float radius, const vec3& color) {
    if (!BeginQueuedLines(color, kSpherePoints)) return;
    AppendSphere(m_queuedPoints, Math::Translate(center), radius);
    EndQueuedLines();
}

void DebugDrawModule::DrawCapsule(const vec3& center, const vec3& eulerDegrees, const float radius,
                                  const float halfHeight, const vec3& color) {
    if (!BeginQueuedLines(color, kCapsulePoints)) return;
    AppendCapsule(m_queuedPoints, Math::TRS(center, eulerDegrees, {1.f, 1.f, 1.f}), radius, halfHeight);
    EndQueuedLines();
}

// ── Render ─────────────────────────────────────────────────────────────────

void DebugDrawModule::Render() {
    if (m_renderer) {
        if (m_settings.physics)      RenderPhysics();
        if (m_settings.customShapes) RenderQueued();
    }

    // Always clear, even when the category is hidden, so the queue never grows
    // across frames and re-enabling it doesn't flash a backlog of old shapes.
    m_queuedBoxes.clear();
    m_queuedPoints.clear();
    m_queuedBatches.clear();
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

        const vec3 color = GetPhysicsColor(body.shape, body.motionType);

        switch (body.shape) {
            case ShapeType::Sphere: {
                // halfExtents = (r, r, r). Rotation is applied so rolling is visible.
                m_lineScratch.clear();
                AppendSphere(m_lineScratch, Math::TRS(body.position, body.eulerDegrees, {1.f, 1.f, 1.f}),
                             body.halfExtents.x);
                m_renderer->DrawDebugLines(m_lineScratch.data(), static_cast<uint32_t>(m_lineScratch.size()),
                                           color);
                break;
            }
            case ShapeType::Capsule: {
                // halfExtents = (r, halfHeightOfCylinder + r, r)
                const float r = body.halfExtents.x;
                const float h = body.halfExtents.y - r;
                m_lineScratch.clear();
                AppendCapsule(m_lineScratch, Math::TRS(body.position, body.eulerDegrees, {1.f, 1.f, 1.f}), r, h);
                m_renderer->DrawDebugLines(m_lineScratch.data(), static_cast<uint32_t>(m_lineScratch.size()),
                                           color);
                break;
            }
            case ShapeType::Box:
            default: {
                // The debug box is a unit cube (±1 per axis), so half-extents are the scale
                const mat4 world = Math::TRS(body.position, body.eulerDegrees, body.halfExtents);
                m_renderer->DrawDebugBox(world, color);
                break;
            }
        }
    }
}

void DebugDrawModule::RenderQueued() {
    for (const QueuedBox& box : m_queuedBoxes) m_renderer->DrawDebugBox(box.world, box.color);

    for (const LineBatch& batch : m_queuedBatches)
        m_renderer->DrawDebugLines(m_queuedPoints.data() + batch.first, batch.count, batch.color);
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