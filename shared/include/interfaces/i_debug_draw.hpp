#pragma once

#include "i_module.hpp"
#include "i_renderer.hpp"
#include "i_physics.hpp"
#include "types.hpp"

/// @file
/// Debug drawing module interface (engine.debugdraw): shapes, labels and the physics overlay.

/// Toggles owned by the debug draw module.
///
/// The editor binds its Debug menu directly to these through
/// IDebugDraw::GetSettings(); game code can read or flip them the same way.
/// POD, so it is safe to cross the DLL boundary.
struct DebugDrawSettings {
    /// Master switch for all debug output: physics overlay, custom shapes and labels.
    ///
    /// Turning it off hides everything without touching the per-category
    /// toggles below, so turning it back on restores exactly what was visible.
    /// Queued shapes keep ageing while hidden, so timed shapes still expire.
    bool enabled          = false;

    /// @name Physics collider overlay
    /// @{
    bool physics          = true;  ///< Master toggle for the physics overlay.
    bool physicsDynamic   = true;  ///< Show dynamic bodies (only used while #physics is on).
    bool physicsStatic    = true;  ///< Show static bodies (only used while #physics is on).
    bool physicsKinematic = true;  ///< Show kinematic bodies (only used while #physics is on).
    /// @}

    /// @name Custom shapes and labels
    /// Free-standing shapes queued through the IDebugDraw Draw* calls (game code, editor tools).
    /// @{
    bool customShapes     = true;  ///< Show shapes queued through the Draw* calls.
    bool customXRay       = false; ///< Draw custom shapes and labels through geometry, ignoring DebugDrawOptions::depthTest.
    bool labels           = true;  ///< Show DrawLabel text.
    /// @}
};

/// Optional per-call settings for every IDebugDraw Draw* call.
///
/// Pass `{}` (the default) for a one-frame, always-visible shape, or use
/// designated initializers:
/// @code
/// debugDraw->DrawSphere(hit, 0.1f, red, {.duration = 2.f, .depthTest = true});
/// @endcode
struct DebugDrawOptions {
    float duration  = 0.f;   ///< Seconds to keep drawing; 0 = this frame only.
    bool  depthTest = false; ///< True = hidden behind scene geometry (for a label: when its anchor is).
};

/// A world-space text label, as returned by IDebugDraw::GetLabels().
///
/// POD with a fixed-size buffer so it can cross the DLL boundary.
/// @see IDebugDraw::DrawLabel, IDebugDraw::GetLabels
struct DebugLabel {
    /// Buffer size including the terminator; longer text is truncated.
    static constexpr uint32_t MAX_TEXT = 64;

    vec3 position;       ///< World-space anchor of the label.
    vec3 color;          ///< Text colour (RGB, 0-1).
    char text[MAX_TEXT]; ///< Null-terminated text.
};

/// Owns everything debug-visual: what is drawn, which categories are enabled,
/// and the colour scheme.
///
/// Other systems only expose data (IPhysics::GetDebugBodies) or primitives
/// (IRenderer::DrawDebugLines, IRenderer::DrawDebugText); neither knows about
/// the other.
///
/// **Frame usage**
/// @code
/// debugDraw->DrawSphere(...);  // any shape, any time during the frame, from anywhere
/// renderer->BeginOffscreen();
/// // ...
/// debugDraw->Render(dt);       // draws everything (labels too), ages timed shapes
/// renderer->EndOffscreen();
/// @endcode
///
/// For several views in one frame (e.g. the editor's Scene and Game views),
/// call Draw() inside each view, then Advance() once after the last one.
/// Render() is exactly Draw() + Advance() for the single-view case.
///
/// **Conventions for all shapes**
/// - Positions are world space; angles are degrees.
/// - Euler angles and transforms use the engine's Math::TRS convention, so
///   shapes line up with meshes and physics bodies.
/// - Colours are RGB in [0, 1].
/// - Shapes past the queue cap are dropped silently.
struct IDebugDraw : IModule {
    /// Initialises the module.
    /// @param renderer Renderer to draw with. Required; must outlive this module.
    /// @param physics  Physics module for the collider overlay, or nullptr to
    ///                 skip the overlay. Must outlive this module.
    /// @return False if initialisation failed.
    virtual bool Init(IRenderer* renderer, IPhysics* physics) = 0;

    /// @name Lines and markers
    /// @{

    /// Draws a straight line.
    /// @param from    Start point.
    /// @param to      End point.
    /// @param color   Line colour.
    /// @param options Duration and depth testing.
    virtual void DrawLine(const vec3& from, const vec3& to, const vec3& color,
                          DebugDrawOptions options = {}) = 0;

    /// Draws a line with a four-rib arrowhead at @p to.
    ///
    /// The head length is 20% of the arrow length.
    /// @param from    Tail of the arrow.
    /// @param to      Tip of the arrow.
    /// @param color   Arrow colour.
    /// @param options Duration and depth testing.
    virtual void DrawArrow(const vec3& from, const vec3& to, const vec3& color,
                           DebugDrawOptions options = {}) = 0;

    /// Draws three short axis-aligned lines crossing at a point.
    /// @param position Centre of the marker.
    /// @param size     Half-length of each line.
    /// @param color    Marker colour.
    /// @param options  Duration and depth testing.
    virtual void DrawPoint(const vec3& position, float size, const vec3& color,
                           DebugDrawOptions options = {}) = 0;

    /// Draws a connected line strip through a list of points.
    /// @param points  Array of @p count points.
    /// @param count   Number of points.
    /// @param closed  True to also join the last point to the first.
    /// @param color   Line colour.
    /// @param options Duration and depth testing.
    virtual void DrawPolyline(const vec3* points, uint32_t count, bool closed, const vec3& color,
                              DebugDrawOptions options = {}) = 0;

    /// Draws the local X/Y/Z axes of a transform in red, green and blue.
    /// @param transform World transform whose axes are drawn.
    /// @param size      Length of each axis line.
    /// @param options   Duration and depth testing.
    virtual void DrawAxes(const mat4& transform, float size, DebugDrawOptions options = {}) = 0;

    /// @}

    /// @name Boxes
    /// @{

    /// Draws an oriented box.
    /// @param world   Maps the unit cube (±1 per axis) to the box,
    ///                i.e. `Math::TRS(position, euler, halfExtents)`.
    /// @param color   Box colour.
    /// @param options Duration and depth testing.
    virtual void DrawBox(const mat4& world, const vec3& color, DebugDrawOptions options = {}) = 0;

    /// Draws an axis-aligned box from its corners.
    /// @param min     Minimum corner.
    /// @param max     Maximum corner.
    /// @param color   Box colour.
    /// @param options Duration and depth testing.
    virtual void DrawAABB(const vec3& min, const vec3& max, const vec3& color,
                          DebugDrawOptions options = {}) = 0;

    /// @}

    /// @name Round shapes
    /// @{

    /// Draws a sphere as three great circles (XY, XZ and YZ).
    /// @param center  Sphere centre.
    /// @param radius  Sphere radius.
    /// @param color   Sphere colour.
    /// @param options Duration and depth testing.
    virtual void DrawSphere(const vec3& center, float radius, const vec3& color,
                            DebugDrawOptions options = {}) = 0;

    /// Draws a flat ring in the plane perpendicular to @p normal.
    /// @param center  Ring centre.
    /// @param normal  Plane normal.
    /// @param radius  Ring radius.
    /// @param color   Ring colour.
    /// @param options Duration and depth testing.
    virtual void DrawCircle(const vec3& center, const vec3& normal, float radius, const vec3& color,
                            DebugDrawOptions options = {}) = 0;

    /// Draws a flat pie slice in the plane perpendicular to @p normal.
    ///
    /// Useful for melee swings and vision arcs:
    /// @code
    /// debugDraw->DrawArc(pos, up, facing, reach, 90.f, color);
    /// @endcode
    /// @param center     Centre of the arc.
    /// @param normal     Plane normal.
    /// @param forward    Direction the arc is centred on (projected onto the plane).
    /// @param radius     Arc radius.
    /// @param arcDegrees Total angle spanned by the arc.
    /// @param color      Arc colour.
    /// @param options    Duration and depth testing.
    virtual void DrawArc(const vec3& center, const vec3& normal, const vec3& forward, float radius,
                         float arcDegrees, const vec3& color, DebugDrawOptions options = {}) = 0;

    /// Draws a 3D cone from its apex.
    /// @param apex             Tip of the cone.
    /// @param direction        Direction from the apex towards the base.
    /// @param length           Distance from apex to base.
    /// @param halfAngleDegrees Opening angle measured from the axis.
    /// @param color            Cone colour.
    /// @param options          Duration and depth testing.
    virtual void DrawCone(const vec3& apex, const vec3& direction, float length, float halfAngleDegrees,
                          const vec3& color, DebugDrawOptions options = {}) = 0;

    /// Draws a cylinder along its local Y axis.
    /// @param center       Cylinder centre.
    /// @param eulerDegrees Rotation of the cylinder.
    /// @param radius       Cylinder radius.
    /// @param halfHeight   Half the total height (total height = 2 * halfHeight).
    /// @param color        Cylinder colour.
    /// @param options      Duration and depth testing.
    virtual void DrawCylinder(const vec3& center, const vec3& eulerDegrees, float radius, float halfHeight,
                              const vec3& color, DebugDrawOptions options = {}) = 0;

    /// Draws a capsule along its local Y axis.
    ///
    /// Uses the same height convention as BodyDesc::half_height, so the total
    /// height is `2 * (halfHeight + radius)`.
    /// @param center       Capsule centre.
    /// @param eulerDegrees Rotation of the capsule.
    /// @param radius       Radius of the body and the caps.
    /// @param halfHeight   Half height of the cylindrical middle section, excluding the caps.
    /// @param color        Capsule colour.
    /// @param options      Duration and depth testing.
    virtual void DrawCapsule(const vec3& center, const vec3& eulerDegrees, float radius, float halfHeight,
                             const vec3& color, DebugDrawOptions options = {}) = 0;

    /// @}

    /// @name Sweeps (shape casts)
    /// @{

    /// Draws a sphere moving from one point to another.
    ///
    /// Shows the sphere at both ends plus the lines connecting its silhouette.
    /// @param from    Start centre.
    /// @param to      End centre.
    /// @param radius  Sphere radius.
    /// @param color   Sweep colour.
    /// @param options Duration and depth testing.
    virtual void DrawSweptSphere(const vec3& from, const vec3& to, float radius, const vec3& color,
                                 DebugDrawOptions options = {}) = 0;

    /// Draws a capsule moving and rotating from one pose to another, e.g. a weapon swing.
    ///
    /// The tips and sides are traced as curves through intermediate poses, so
    /// the swept volume is shown faithfully even when the capsule rotates.
    ///
    /// @warning Rotation is interpolated per Euler component. Keep each
    /// component's change under 180 degrees, or it turns the long way round.
    /// @param from       Start centre.
    /// @param fromEuler  Start rotation in degrees.
    /// @param to         End centre.
    /// @param toEuler    End rotation in degrees.
    /// @param radius     Capsule radius.
    /// @param halfHeight Half height of the cylindrical section (see DrawCapsule()).
    /// @param color      Sweep colour.
    /// @param options    Duration and depth testing.
    virtual void DrawSweptCapsule(const vec3& from, const vec3& fromEuler, const vec3& to, const vec3& toEuler,
                                  float radius, float halfHeight, const vec3& color,
                                  DebugDrawOptions options = {}) = 0;

    /// @}

    /// @name Spatial helpers
    /// @{

    /// Draws the 8 corners and edges of a view-projection volume.
    ///
    /// Uses the row-vector convention and D3D depth range [0, 1].
    /// @param viewProj Camera view * projection.
    /// @param color    Frustum colour.
    /// @param options  Duration and depth testing.
    virtual void DrawFrustum(const mat4& viewProj, const vec3& color, DebugDrawOptions options = {}) = 0;

    /// Draws a horizontal (XZ) grid.
    /// @param center    Grid centre.
    /// @param cellSize  Size of one cell.
    /// @param halfCells Number of cells extending from the centre in each direction.
    /// @param color     Grid colour.
    /// @param options   Duration and depth testing.
    virtual void DrawGrid(const vec3& center, float cellSize, uint32_t halfCells, const vec3& color,
                          DebugDrawOptions options = {}) = 0;

    /// @}

    /// @name Text
    /// @{

    /// Queues a world-space text label, drawn by Draw() through IRenderer::DrawDebugText.
    ///
    /// The text is centred on the anchor at a constant pixel size, with a
    /// drop shadow. With @c options.depthTest the whole label is hidden when
    /// scene geometry is in front of its anchor (unless X-ray is on); by
    /// default it shows through everything. Text longer than
    /// DebugLabel::MAX_TEXT - 1 characters is truncated; characters outside
    /// ASCII 32-126 draw as `?`.
    /// @param position World-space anchor.
    /// @param text     Null-terminated text; copied, so it need not outlive the call.
    /// @param color    Text colour.
    /// @param options  Duration and depth testing.
    virtual void DrawLabel(const vec3& position, const char* text, const vec3& color,
                           DebugDrawOptions options = {}) = 0;

    /// @}

    /// @name Frame
    /// @{

    /// Draws all enabled categories (labels included) into the open view and
    /// snapshots the visible labels.
    ///
    /// Doesn't age anything, so it can run once per view.
    /// Must be called between IRenderer::BeginView and IRenderer::EndView.
    /// @see GetLabels()
    virtual void Draw() = 0;

    /// Ages timed shapes and drops expired ones.
    ///
    /// One-frame shapes always expire here. Call once per frame, after the last Draw().
    /// @param deltaTime Frame time in seconds.
    virtual void Advance(float deltaTime) = 0;

    /// Draw() followed by Advance(): the single-view frame.
    /// @param deltaTime Frame time in seconds.
    virtual void Render(float deltaTime) = 0;

    /// Removes every queued shape and label, including timed ones.
    virtual void Clear() = 0;

    /// Returns the labels that were visible in the last Draw() or Render().
    ///
    /// For tools that want to list them; Draw() already renders them.
    /// @param[out] outCount Receives the number of labels.
    /// @return Array of @p outCount labels. Valid until the next Draw(),
    ///         Render() or Clear().
    virtual const DebugLabel* GetLabels(uint32_t* outCount) const = 0;

    /// Draws colliders the way the physics overlay draws its bodies, right now.
    ///
    /// For colliders that have no physics body: the editor's Scene view draws
    /// the colliders of the scene's components with it in Edit mode. Same
    /// shapes and colours as the overlay (triggers yellow), always visible
    /// through geometry. Not queued and not affected by the settings: the
    /// caller decides what to show. Must be called between
    /// IRenderer::BeginView and IRenderer::EndView.
    ///
    /// Non-pure with a no-op default, so test fakes of IDebugDraw keep compiling.
    /// @param bodies Colliders to draw, in the IPhysics::GetDebugBodies format.
    /// @param count  Number of entries in @p bodies.
    virtual void DrawBodies(const DebugBodyInfo* bodies, uint32_t count) {
        (void)bodies;
        (void)count;
    }

    /// @}

    /// @name Settings and colours
    /// @{

    /// Returns the live settings.
    /// @return Pointer valid for the module's lifetime; changes apply immediately.
    virtual DebugDrawSettings* GetSettings() = 0;

    /// Returns the colour used for a physics body of this shape and motion type.
    ///
    /// Exposed so UI (e.g. a legend) stays in sync with what is drawn.
    /// @param shape  Collider shape.
    /// @param motion Motion type of the body.
    /// @return Overlay colour.
    [[nodiscard]] virtual vec3 GetPhysicsColor(ShapeType shape, MotionType motion) const = 0;

    /// @}
};