#pragma once

#include "i_module.hpp"
#include "i_renderer.hpp"
#include "i_physics.hpp"
#include "types.hpp"

// ── DebugDrawSettings ──────────────────────────────────────────────────────
// POD toggles owned by the debug draw module. The editor binds its Debug menu
// directly to these through IDebugDraw::GetSettings(); game code can read or
// flip them the same way. Safe to cross the DLL boundary.
struct DebugDrawSettings {
    // Master switch for ALL debug output — physics overlay, custom shapes and
    // labels. Off hides everything without touching the per-category toggles
    // below, so switching it back on restores exactly what was visible before.
    // Queued shapes keep ageing while hidden, so timed shapes still expire.
    bool enabled          = false;

    // Physics collider overlay
    bool physics          = true; // master toggle for the physics overlay
    bool physicsDynamic   = true; // per-type filters, only used while physics is on
    bool physicsStatic    = true;
    bool physicsKinematic = true;

    // Free-standing shapes queued through the Draw* calls (game code, editor tools)
    bool customShapes     = true;
    bool customXRay       = false; // force custom shapes through geometry, ignoring depthTest
    bool labels           = true;  // DrawLabel text
};

// ── DebugDrawOptions ───────────────────────────────────────────────────────
// Optional per-call settings for every Draw* call. Pass {} (the default) for a
// one-frame, always-visible shape, or use designated initializers:
//   debugDraw->DrawSphere(hit, 0.1f, red, {.duration = 2.f, .depthTest = true});
struct DebugDrawOptions {
    float duration  = 0.f;   // seconds to keep drawing; 0 = this frame only
    bool  depthTest = false; // true = hidden behind scene geometry (ignored by labels)
};

// ── DebugLabel ─────────────────────────────────────────────────────────────
// A world-space text label, read back by the editor viewport to draw with ImGui.
// POD with a fixed-size buffer so it can cross the DLL boundary.
struct DebugLabel {
    static constexpr uint32_t MAX_TEXT = 64; // including the terminator; longer text is truncated

    vec3 position;
    vec3 color;
    char text[MAX_TEXT];
};

// ── IDebugDraw ─────────────────────────────────────────────────────────────
// Owns everything debug-visual: what is drawn, which categories are enabled,
// and the colour scheme. Other systems only expose data (IPhysics::GetDebugBodies)
// or primitives (IRenderer::DrawDebugLines); neither knows about the other.
//
// Frame usage:
//   debugDraw->DrawSphere(...);  // any shape, any time during the frame, from anywhere
//   renderer->BeginOffscreen();
//   ...
//   debugDraw->Render(dt);       // draws everything, ages timed shapes
//   renderer->EndOffscreen();
//   ... editor reads GetLabels() while drawing the viewport ...
//
// Several views in one frame (e.g. the editor's Scene and Game views): call
// Draw() inside each view, then Advance(dt) once after the last one. Render(dt)
// is exactly Draw() + Advance(dt) for the single-view case.
//
// Conventions for all shapes:
//   - Positions are world space; angles are degrees
//   - eulerDegrees / transforms use the engine's Math::TRS convention, so shapes
//     line up with meshes and physics bodies
//   - Shapes past the queue cap are dropped silently
struct IDebugDraw : IModule {
    // renderer is required; physics may be nullptr (physics overlay is then skipped).
    // Both must outlive this module.
    virtual bool Init(IRenderer* renderer, IPhysics* physics) = 0;

    // ── Lines and markers ─────────────────────────────────────────────────
    virtual void DrawLine(const vec3& from, const vec3& to, const vec3& color,
                          DebugDrawOptions options = {}) = 0;

    // Line with a four-rib arrowhead at `to`. Head length is 20% of the arrow.
    virtual void DrawArrow(const vec3& from, const vec3& to, const vec3& color,
                           DebugDrawOptions options = {}) = 0;

    // Three short axis-aligned lines crossing at position (half-length = size).
    virtual void DrawPoint(const vec3& position, float size, const vec3& color,
                           DebugDrawOptions options = {}) = 0;

    // Connected line strip through count points; closed joins the last to the first.
    virtual void DrawPolyline(const vec3* points, uint32_t count, bool closed, const vec3& color,
                              DebugDrawOptions options = {}) = 0;

    // Local X/Y/Z axes of a transform, drawn red/green/blue with the given length.
    virtual void DrawAxes(const mat4& transform, float size, DebugDrawOptions options = {}) = 0;

    // ── Boxes ─────────────────────────────────────────────────────────────
    // world maps the unit cube (±1 per axis) to the box: Math::TRS(position, euler, halfExtents).
    virtual void DrawBox(const mat4& world, const vec3& color, DebugDrawOptions options = {}) = 0;

    // Axis-aligned box from its min and max corners.
    virtual void DrawAABB(const vec3& min, const vec3& max, const vec3& color,
                          DebugDrawOptions options = {}) = 0;

    // ── Round shapes ──────────────────────────────────────────────────────
    // Three great circles (XY, XZ, YZ).
    virtual void DrawSphere(const vec3& center, float radius, const vec3& color,
                            DebugDrawOptions options = {}) = 0;

    // Flat ring in the plane perpendicular to normal.
    virtual void DrawCircle(const vec3& center, const vec3& normal, float radius, const vec3& color,
                            DebugDrawOptions options = {}) = 0;

    // Flat pie slice in the plane perpendicular to normal, centred on forward
    // (projected onto that plane) and spanning arcDegrees in total. Good for
    // melee swings and vision arcs: DrawArc(pos, up, facing, reach, 90.f, ...).
    virtual void DrawArc(const vec3& center, const vec3& normal, const vec3& forward, float radius,
                         float arcDegrees, const vec3& color, DebugDrawOptions options = {}) = 0;

    // 3D cone from apex along direction. halfAngleDegrees is measured from the axis.
    virtual void DrawCone(const vec3& apex, const vec3& direction, float length, float halfAngleDegrees,
                          const vec3& color, DebugDrawOptions options = {}) = 0;

    // Cylinder along its local Y axis; total height = 2 * halfHeight.
    virtual void DrawCylinder(const vec3& center, const vec3& eulerDegrees, float radius, float halfHeight,
                              const vec3& color, DebugDrawOptions options = {}) = 0;

    // Capsule along its local Y axis. halfHeight is the half height of the
    // cylindrical middle section (excluding the caps) — the same convention as
    // BodyDesc::half_height, so total height = 2 * (halfHeight + radius).
    virtual void DrawCapsule(const vec3& center, const vec3& eulerDegrees, float radius, float halfHeight,
                             const vec3& color, DebugDrawOptions options = {}) = 0;

    // ── Sweeps (shape casts) ──────────────────────────────────────────────
    // The shape at both ends plus the lines connecting its silhouette.
    virtual void DrawSweptSphere(const vec3& from, const vec3& to, float radius, const vec3& color,
                                 DebugDrawOptions options = {}) = 0;

    // Capsule moving from (from, fromEuler) to (to, toEuler) — any direction, and
    // it may rotate along the way (e.g. a weapon swing). The tips and sides are
    // traced as curves through intermediate poses, so the swept volume is shown
    // faithfully even when the capsule rotates.
    // Rotation is interpolated per Euler component: keep each component's change
    // under 180 degrees, or it will turn the long way round.
    virtual void DrawSweptCapsule(const vec3& from, const vec3& fromEuler, const vec3& to, const vec3& toEuler,
                                  float radius, float halfHeight, const vec3& color,
                                  DebugDrawOptions options = {}) = 0;

    // ── Spatial helpers ───────────────────────────────────────────────────
    // The 8 corners of a view-projection volume (row-vector convention, D3D
    // depth range [0, 1]) — pass camera view * projection.
    virtual void DrawFrustum(const mat4& viewProj, const vec3& color, DebugDrawOptions options = {}) = 0;

    // Horizontal (XZ) grid centred on center, extending halfCells cells each way.
    virtual void DrawGrid(const vec3& center, float cellSize, uint32_t halfCells, const vec3& color,
                          DebugDrawOptions options = {}) = 0;

    // ── Text ──────────────────────────────────────────────────────────────
    // World-space text label, drawn by the editor viewport on top of everything.
    // options.depthTest is ignored for labels.
    virtual void DrawLabel(const vec3& position, const char* text, const vec3& color,
                           DebugDrawOptions options = {}) = 0;

    // ── Frame ─────────────────────────────────────────────────────────────
    // Draw all enabled categories into the open view and snapshot the visible
    // labels (GetLabels). Doesn't age anything, so it can run once per view.
    // Must be called between IRenderer::BeginView and EndView.
    virtual void Draw() = 0;

    // Age timed shapes by deltaTime and drop expired ones (one-frame shapes
    // always expire here). Once per frame, after the last Draw().
    virtual void Advance(float deltaTime) = 0;

    // Draw() + Advance(deltaTime): the single-view frame.
    virtual void Render(float deltaTime) = 0;

    // Remove every queued shape and label, including timed ones.
    virtual void Clear() = 0;

    // Labels that were visible in the last Draw() / Render(). The pointer stays
    // valid until the next Draw(), Render() or Clear().
    virtual const DebugLabel* GetLabels(uint32_t* outCount) const = 0;

    // ── Settings and colours ──────────────────────────────────────────────
    // Live settings; the pointer stays valid for the module's lifetime.
    virtual DebugDrawSettings* GetSettings() = 0;

    // Colour used for a physics body of this shape and motion type.
    // Exposed so UI (e.g. a legend) stays in sync with what is drawn.
    [[nodiscard]] virtual vec3 GetPhysicsColor(ShapeType shape, MotionType motion) const = 0;
};