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
    // Physics collider overlay
    bool physics          = true; // master toggle for the physics overlay
    bool physicsDynamic   = true; // per-type filters, only used while physics is on
    bool physicsStatic    = true;
    bool physicsKinematic = true;

    // Free-standing shapes queued through DrawLine / DrawBox / DrawSphere /
    // DrawCapsule (game code, editor tools) — not tied to any physics body
    bool customShapes     = true;
};

// ── IDebugDraw ─────────────────────────────────────────────────────────────
// Owns everything debug-visual: what is drawn, which categories are enabled,
// and the colour scheme. Other systems only expose data (IPhysics::GetDebugBodies)
// or primitives (IRenderer::DrawDebugBox); neither knows about the other.
//
// Frame usage:
//   debugDraw->DrawSphere(...); // any shape, any time during the frame, from anywhere
//   renderer->BeginOffscreen();
//   ...
//   debugDraw->Render();       // draws overlays + queued shapes, clears the queue
//   renderer->EndOffscreen();
struct IDebugDraw : IModule {
    // renderer is required; physics may be nullptr (physics overlay is then skipped).
    // Both must outlive this module.
    virtual bool Init(IRenderer* renderer, IPhysics* physics) = 0;

    // ── Free-standing shapes ──────────────────────────────────────────────
    // Immediate-mode: each call draws for the current frame only, so call it
    // every frame to keep a shape visible. None of these touch physics.
    // Shapes past the per-frame queue cap are dropped silently.

    // Single world-space line segment.
    virtual void DrawLine(const vec3& from, const vec3& to, const vec3& color) = 0;

    // Wireframe box. world maps the unit cube (±1 per axis) to the box,
    // i.e. Math::TRS(position, eulerDegrees, halfExtents).
    virtual void DrawBox(const mat4& world, const vec3& color) = 0;

    // Wireframe sphere: three great circles (XY, XZ, YZ).
    virtual void DrawSphere(const vec3& center, float radius, const vec3& color) = 0;

    // Wireframe capsule along its local Y axis. halfHeight is the half height of
    // the cylindrical middle section (excluding the caps) — the same convention
    // as BodyDesc::half_height, so total height = 2 * (halfHeight + radius).
    virtual void DrawCapsule(const vec3& center, const vec3& eulerDegrees, float radius, float halfHeight,
                             const vec3& color) = 0;

    // Draw all enabled categories and clear the queue.
    // Must be called between IRenderer::BeginOffscreen and EndOffscreen.
    virtual void Render() = 0;

    // Live settings; the pointer stays valid for the module's lifetime.
    virtual DebugDrawSettings* GetSettings() = 0;

    // Colour used for a physics body of this shape and motion type.
    // Exposed so UI (e.g. a legend) stays in sync with what is drawn.
    [[nodiscard]] virtual vec3 GetPhysicsColor(ShapeType shape, MotionType motion) const = 0;
};