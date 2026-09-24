#pragma once

#include "i_debug_draw.hpp"
#include <vector>

// ── DebugDrawModule ────────────────────────────────────────────────────────
// Concrete IDebugDraw living in engine.debugdraw.dll. STL is used internally
// only — nothing here crosses the DLL boundary.
//
// Boxes go through IRenderer::DrawDebugBox (static unit-cube geometry).
// Everything else — lines, spheres, capsules — is expanded to world-space
// line segments on the CPU and submitted through IRenderer::DrawDebugLines.

class DebugDrawModule final : public IDebugDraw {
public:
    bool Init(IRenderer* renderer, IPhysics* physics) override;
    void Shutdown() override;

    void DrawLine(const vec3& from, const vec3& to, const vec3& color) override;
    void DrawBox(const mat4& world, const vec3& color) override;
    void DrawSphere(const vec3& center, float radius, const vec3& color) override;
    void DrawCapsule(const vec3& center, const vec3& eulerDegrees, float radius, float halfHeight,
                     const vec3& color) override;

    void Render() override;

    DebugDrawSettings* GetSettings() override { return &m_settings; }
    [[nodiscard]] vec3 GetPhysicsColor(ShapeType shape, MotionType motion) const override;

private:
    struct QueuedBox {
        mat4 world;
        vec3 color;
    };

    // A run of consecutive line points in m_queuedPoints that share a colour
    struct LineBatch {
        vec3     color;
        uint32_t first = 0;
        uint32_t count = 0;
    };

    void RenderPhysics();
    void RenderQueued();

    // Queue helpers: open (or extend) a batch for this colour, then append points
    bool BeginQueuedLines(const vec3& color, uint32_t pointCount);
    void EndQueuedLines();

    static constexpr uint32_t kMaxPhysicsBodies = 4096;
    static constexpr uint32_t kMaxQueuedBoxes   = 8192;
    static constexpr uint32_t kMaxQueuedPoints  = 1u << 17; // 131072 points = 65536 segments

    IRenderer*        m_renderer = nullptr;
    IPhysics*         m_physics  = nullptr;
    DebugDrawSettings m_settings;

    std::vector<DebugBodyInfo> m_bodyScratch;  // reused every frame
    std::vector<vec3>          m_lineScratch;  // physics shape expansion, reused per body

    std::vector<QueuedBox> m_queuedBoxes;
    std::vector<vec3>      m_queuedPoints;
    std::vector<LineBatch> m_queuedBatches;
};