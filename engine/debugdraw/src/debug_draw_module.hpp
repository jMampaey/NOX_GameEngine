#pragma once

#include "i_debug_draw.hpp"
#include <vector>

// ── DebugDrawModule ────────────────────────────────────────────────────────
// Concrete IDebugDraw living in engine.debugdraw.dll. STL is used internally
// only — nothing here crosses the DLL boundary.
//
// Every shape is expanded to world-space line segments on the CPU when it is
// queued, stored as a ShapeRecord (colour, options, time left, point range),
// and submitted through IRenderer::DrawDebugLines at Render time. Adjacent
// records with the same colour and depth mode share one draw call. Labels are
// stored as text and submitted through IRenderer::DrawDebugText, one call each.

class DebugDrawModule final : public IDebugDraw {
public:
    bool Init(IRenderer* renderer, IPhysics* physics) override;
    void Shutdown() override;

    // Lines and markers
    void DrawLine(const vec3& from, const vec3& to, const vec3& color, DebugDrawOptions options) override;
    void DrawArrow(const vec3& from, const vec3& to, const vec3& color, DebugDrawOptions options) override;
    void DrawPoint(const vec3& position, float size, const vec3& color, DebugDrawOptions options) override;
    void DrawPolyline(const vec3* points, uint32_t count, bool closed, const vec3& color,
                      DebugDrawOptions options) override;
    void DrawAxes(const mat4& transform, float size, DebugDrawOptions options) override;

    // Boxes
    void DrawBox(const mat4& world, const vec3& color, DebugDrawOptions options) override;
    void DrawAABB(const vec3& min, const vec3& max, const vec3& color, DebugDrawOptions options) override;

    // Round shapes
    void DrawSphere(const vec3& center, float radius, const vec3& color, DebugDrawOptions options) override;
    void DrawCircle(const vec3& center, const vec3& normal, float radius, const vec3& color,
                    DebugDrawOptions options) override;
    void DrawArc(const vec3& center, const vec3& normal, const vec3& forward, float radius, float arcDegrees,
                 const vec3& color, DebugDrawOptions options) override;
    void DrawCone(const vec3& apex, const vec3& direction, float length, float halfAngleDegrees,
                  const vec3& color, DebugDrawOptions options) override;
    void DrawCylinder(const vec3& center, const vec3& eulerDegrees, float radius, float halfHeight,
                      const vec3& color, DebugDrawOptions options) override;
    void DrawCapsule(const vec3& center, const vec3& eulerDegrees, float radius, float halfHeight,
                     const vec3& color, DebugDrawOptions options) override;

    // Sweeps
    void DrawSweptSphere(const vec3& from, const vec3& to, float radius, const vec3& color,
                         DebugDrawOptions options) override;
    void DrawSweptCapsule(const vec3& from, const vec3& fromEuler, const vec3& to, const vec3& toEuler,
                          float radius, float halfHeight, const vec3& color, DebugDrawOptions options) override;

    // Spatial helpers
    void DrawFrustum(const mat4& viewProj, const vec3& color, DebugDrawOptions options) override;
    void DrawGrid(const vec3& center, float cellSize, uint32_t halfCells, const vec3& color,
                  DebugDrawOptions options) override;

    // Text
    void DrawLabel(const vec3& position, const char* text, const vec3& color, DebugDrawOptions options) override;

    // Frame
    void Draw() override;
    void Advance(float deltaTime) override;
    void Render(float deltaTime) override;
    void Clear() override;
    const DebugLabel* GetLabels(uint32_t* outCount) const override;
    void DrawBodies(const DebugBodyInfo* bodies, uint32_t count) override;

    DebugDrawSettings* GetSettings() override { return &m_settings; }
    [[nodiscard]] vec3 GetPhysicsColor(ShapeType shape, MotionType motion) const override;

private:
    struct ShapeRecord {
        vec3     color;
        float    timeLeft  = 0.f;
        uint32_t first     = 0;     // index into m_points
        uint32_t count     = 0;     // number of points (always even)
        bool     depthTest = false;
    };

    struct LabelRecord {
        DebugLabel label;
        float      timeLeft  = 0.f;
        bool       depthTest = false; // DebugDrawOptions::depthTest; X-ray overrides it at draw time
    };

    static constexpr uint32_t kNoSpace = UINT32_MAX;

    // Reserve room for a shape of up to maxPoints points. Returns the index its
    // points start at, or kNoSpace if the queue is full.
    uint32_t BeginShape(uint32_t maxPoints) const;
    // Close the shape started at first: records the points appended since.
    void EndShape(uint32_t first, const vec3& color, const DebugDrawOptions& options);

    void RenderPhysics();
    void DrawBody(const DebugBodyInfo& body); // one collider, as the overlay draws it
    void RenderShapes();
    void RenderLabels();
    void AgeAndCompact(float deltaTime);

    static constexpr uint32_t kMaxPhysicsBodies = 4096;
    static constexpr uint32_t kMaxPoints        = 1u << 18; // 262144 points = 131072 segments
    static constexpr uint32_t kMaxLabels        = 1024;

    IRenderer*        m_renderer = nullptr;
    IPhysics*         m_physics  = nullptr;
    DebugDrawSettings m_settings;

    std::vector<DebugBodyInfo> m_bodyScratch; // physics readback, reused every frame
    std::vector<vec3>          m_lineScratch; // physics shape expansion, reused per body

    // Queued shapes. The *Next vectors are swap buffers for compaction so
    // surviving timed shapes are kept without reallocating each frame.
    std::vector<vec3>        m_points,  m_pointsNext;
    std::vector<ShapeRecord> m_records, m_recordsNext;

    std::vector<LabelRecord> m_labels, m_labelsNext;
    std::vector<DebugLabel>  m_visibleLabels; // snapshot for GetLabels()
};