#pragma once

#include "i_module.hpp"
#include "billboard.hpp"
#include "culling_stats.hpp"
#include "lighting.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"
#include "render_passes.hpp"
#include "view_mode.hpp"

#include <cmath>

/// @file
/// Renderer module interface (engine.renderer, Direct3D 12).

/// A part of a mesh's index buffer, for IRenderer::DrawMesh(): one submesh.
/// An indexCount of 0 (the default) draws the whole mesh.
struct MeshRange {
    uint32_t firstIndex = 0; ///< First index to draw.
    uint32_t indexCount = 0; ///< Number of indices; 0 = every index of the mesh.
};

/// Most joint matrices one IRenderer::DrawMesh() call takes; the same as
/// NOX_SKEL_MAX_JOINTS, the most joints a skeleton has.
constexpr uint32_t MAX_SKIN_JOINTS = 256;

/// How soft shadow edges are: the shadow-map lookups per pixel.
enum class ShadowFilter : uint32_t {
    Hard,   ///< One lookup: hard, aliased edges. Cheapest.
    PCF3x3, ///< 3x3 filtered lookups (effectively 4x4 texels): soft edges. The default.
    PCF5x5, ///< 5x5 filtered lookups: softer edges, more cost.
};

/// Shadow quality for IRenderer::SetShadowSettings(), from the project's
/// rendering settings (ProjectRenderingSettings).
///
/// The directional light's shadows are cascaded shadow maps: the view is cut
/// into #cascadeCount depth ranges up to #maxDistance, each with its own
/// square shadow map of #resolution texels per side, sharp near the camera and coarser further out.
/// Whether a given light casts shadows, and its biases, are on the light
/// (DirectionalLightDesc).
struct ShadowSettings {
    bool         enabled      = true;                 ///< False: no shadows anywhere.
    uint32_t     cascadeCount = 3;                    ///< 1-4 cascades.
    uint32_t     resolution   = 2048;                 ///< Texels per side of each cascade's map: 512, 1024, 2048 or 4096.
    float        maxDistance  = 60.f;                 ///< Shadows end this far from the camera (metres, 1-1000).
    float        splitLambda  = 0.7f;                 ///< 0 = even cascade splits, 1 = logarithmic (more detail near the camera).
    ShadowFilter filter       = ShadowFilter::PCF3x3; ///< Edge softness.

    /// @param o Settings to compare with. @return True if every field is equal.
    bool operator==(const ShadowSettings& o) const = default;

    /// Returns these settings brought into range, as the renderer uses them:
    /// - #cascadeCount clamped to 1-4;
    /// - #resolution rounded down to a power of two in 512-4096;
    /// - #maxDistance clamped to 1-1000 (not a number: the default, 60);
    /// - #splitLambda clamped to 0-1 (not a number: the default, 0.7);
    /// - an unknown #filter becomes PCF3x3.
    /// @return The clamped copy.
    [[nodiscard]] ShadowSettings Clamped() const {
        ShadowSettings s = *this;
        s.cascadeCount   = s.cascadeCount < 1 ? 1 : (s.cascadeCount > 4 ? 4 : s.cascadeCount);

        uint32_t power = 512;
        while (power < 4096 && power * 2 <= s.resolution) power *= 2;
        s.resolution = power;

        s.maxDistance = std::isfinite(s.maxDistance) ? s.maxDistance : 60.f;
        s.maxDistance = s.maxDistance < 1.f ? 1.f : (s.maxDistance > 1000.f ? 1000.f : s.maxDistance);
        s.splitLambda = std::isfinite(s.splitLambda) ? s.splitLambda : 0.7f;
        s.splitLambda = s.splitLambda < 0.f ? 0.f : (s.splitLambda > 1.f ? 1.f : s.splitLambda);
        if (static_cast<uint32_t>(s.filter) > static_cast<uint32_t>(ShadowFilter::PCF5x5)) s.filter = ShadowFilter::PCF3x3;
        return s;
    }
};

/// The world-space boxes a camera's shadow cascades cover, for drawing them
/// (IRenderer::GetShadowCascadeBounds; the Scene view's Show menu).
///
/// Each box is the cascade's receiving region: a cube around the bounding
/// sphere of its slice of the camera's view, aligned with the light. The
/// corners are numbered by bits: bit 0 the light's right axis (+), bit 1 its
/// up axis, bit 2 the way the light travels.
struct ShadowCascadeBounds {
    static constexpr uint32_t kMaxCascades = 4; ///< As ShadowSettings::cascadeCount.

    uint32_t count = 0;                  ///< Cascades filled in; 0: no shadows for this camera.
    vec3     corners[kMaxCascades][8];   ///< World-space corners of each cascade's box.
    float    splitNear[kMaxCascades] = {}; ///< View depth where each cascade starts.
    float    splitFar[kMaxCascades]  = {}; ///< View depth where each cascade ends.

    /// The twelve edges of one cascade's box as line-list points (pairs),
    /// ready for IRenderer::DrawDebugLines.
    /// @param cascade Index below #count; out of range writes nothing.
    /// @param[out] out 24 points.
    /// @return The number of points written: 24, or 0.
    uint32_t BoxEdges(const uint32_t cascade, vec3 out[24]) const {
        if (cascade >= count || cascade >= kMaxCascades || !out) return 0;
        static constexpr uint8_t kEdges[24] = {0, 1, 2, 3, 4, 5, 6, 7,  // along the light's right axis
                                               0, 2, 1, 3, 4, 6, 5, 7,  // along its up axis
                                               0, 4, 1, 5, 2, 6, 3, 7}; // along the light
        for (uint32_t i = 0; i < 24; ++i) out[i] = corners[cascade][kEdges[i]];
        return 24;
    }
};

/// The Direct3D 12 renderer.
///
/// Implemented by engine.renderer. D3D12 types never cross this interface;
/// native objects and descriptor handles are passed as `void*`.
///
/// ## Call-sequence contract
///
/// Each frame must follow this exact order. Violations produce undefined GPU
/// behaviour; debug asserts fire on state-transition errors.
/// @code
/// BeginFrame()
///   Clear(r, g, b)
///   BeginView(view)                // once per view per frame, any number of views
///     SetCamera(view, proj)        // after BeginView, before any DrawMesh
///     SetLighting(lighting)        // before any DrawMesh (RenderSystem::Draw does both)
///     SetViewMode(mode)            // optional, before any DrawMesh: debug view modes
///     DrawMesh(...)                // zero or more: the scene phase
///     DrawOutline(...)             // overlays: the first one ends the scene phase
///     DrawDebugLines(...)
///     DrawDebugText(...)
///     DrawBillboards(...)
///   EndView()
///   ...                            // next view
///   SubmitCommandList(imguiList)   // optional, e.g. ImGui
///   PresentView(view)              // optional: show a view in the window (game.exe)
/// EndFrame()
/// @endcode
///
/// - **Scene and overlay phases:** DrawMesh() renders linear light into the
///   view's HDR target. The first overlay call (DrawOutline(), DrawDebugLines(),
///   DrawDebugText() or DrawBillboards()) — or EndView() if there is none —
///   tonemaps it into the view's colour target; overlays then draw on top of
///   that with their exact colours, still depth-tested against the scene. A
///   DrawMesh() after an overlay in the same view is dropped (one warning per frame).
/// - **Depth prepass:** DrawMesh() queues the draw; the queue is recorded when
///   the scene phase ends, as a depth-only pass and then a shading pass
///   (SetDepthPrepass()), or as one pass with the prepass off.
/// - BeginOffscreen() / EndOffscreen() are BeginView(DEFAULT_VIEW) / EndView().
/// - The debug-line budget (MAX_DEBUG_LINE_VERTS), the debug-text glyph
///   budget (MAX_DEBUG_TEXT_GLYPHS) and the billboard budget (MAX_BILLBOARDS)
///   are shared by all views in a frame.
/// - **UploadMesh / UploadTexture:** allowed at any time. Each upload executes
///   on the queue and is waited for before it returns, so it's complete before
///   this frame's command lists are submitted.
/// - **DestroyMesh / DestroyTexture:** allowed at any time. Between BeginFrame
///   and EndFrame they are deferred to the end of EndFrame (lists recorded
///   this frame may still use the resource); later draws this frame skip it.
/// - **Resize / ResizeOffscreen / CreateView / ResizeView / DestroyView /
///   SetDebugTextScale:** must be called outside BeginFrame/EndFrame. Resize
///   triggers a full GPU flush.
///
/// All matrices are row-major (D3D convention).
struct IRenderer : IModule {
    /// @name Lifecycle
    /// @{

    /// Creates the device, swap chain and DEFAULT_VIEW.
    /// @param windowHandle Native window (HWND) to render into.
    /// @param width        Back buffer width in pixels.
    /// @param height       Back buffer height in pixels.
    /// @return False if initialisation failed.
    virtual bool Init(void* windowHandle, uint32_t width, uint32_t height) = 0;

    void Shutdown() override = 0;

    /// @}

    /// @name Frame
    /// @{

    /// Starts a new frame. See the call-sequence contract above.
    virtual void BeginFrame() = 0;

    /// Clears the back buffer.
    /// @param r Red, 0-1.
    /// @param g Green, 0-1.
    /// @param b Blue, 0-1.
    virtual void Clear(float r, float g, float b) = 0;

    /// Returns the index of the frame-in-flight currently being recorded.
    /// @return Frame index.
    [[nodiscard]] virtual uint32_t GetFrameIndex() const = 0;

    /// Submits an extra command list before present, e.g. ImGui's.
    /// @param commandList An `ID3D12GraphicsCommandList*`.
    virtual void SubmitCommandList(void* commandList) = 0;

    /// Ends the frame: submits all lists, applies PresentView() and deferred destroys, and presents.
    virtual void EndFrame() = 0;

    /// Returns the GPU time of the previous frame.
    /// @return Milliseconds, or 0 on the first frame.
    [[nodiscard]] virtual float GetLastGPUFrameTimeMs() const = 0;

    /// GPU time per pass (depth prepass, shading, tonemap, outline, debug
    /// lines, debug text, billboards, editor UI), summed over the views of a
    /// frame and averaged over the last 30 frames. Read back a frame or two
    /// late, so it never waits for the GPU.
    /// @param[out] out Receives the times.
    /// @return False (and @p out zeroed) before anything was measured, or when
    ///         the renderer can't time passes.
    virtual bool GetPassTimings(PassTimings* out) const {
        if (out) *out = PassTimings{};
        return false;
    }

    /// Turns frustum culling of DrawMesh() on or off. On by default: a mesh
    /// whose bounds (under its world matrix) lie outside the view's camera
    /// is skipped. Off draws every mesh, for comparing; not saved anywhere.
    /// Can be called at any time; it applies to the DrawMesh() calls after it.
    /// @param enabled True to cull.
    virtual void SetFrustumCulling(bool enabled) { (void) enabled; }

    /// Whether frustum culling is on (see SetFrustumCulling()).
    /// @return False for a renderer that doesn't cull.
    [[nodiscard]] virtual bool IsFrustumCullingEnabled() const { return false; }

    /// Draw calls the renderer recorded in the last finished frame, over every
    /// view and pass: shadow cascades, depth prepass, shading, sky, tonemap,
    /// outline, debug lines and text, billboards. Command lists submitted with
    /// SubmitCommandList() (the editor's ImGui) aren't counted.
    /// @return The count; 0 before the first frame or for a renderer that doesn't count.
    [[nodiscard]] virtual uint32_t GetDrawCallCount() const { return 0; }

    /// Meshes submitted, drawn and culled in the last finished frame, summed
    /// over its views.
    /// @param[out] out Receives the counts.
    /// @return False (and @p out zeroed) before the first frame, or when the
    ///         renderer doesn't cull.
    virtual bool GetCullingStats(CullingStats* out) const {
        if (out) *out = CullingStats{};
        return false;
    }

    /// Turns the depth prepass on or off. On by default.
    ///
    /// On: every view first draws its meshes' depth only, then shades them
    /// with depth test EQUAL, so each visible pixel runs the light loop once
    /// (RenderPass::DepthPrepass, RenderPass::Shading). Off: one pass, as
    /// without a prepass. The image is the same either way. Hosts apply the
    /// project setting (ProjectRenderingSettings) at startup; the renderer
    /// stores nothing. Can be called at any time: it applies to the next view
    /// whose scene phase ends. If the prepass pipelines could not be built
    /// the renderer always draws in one pass (logged at Init).
    /// @param enabled True for the prepass.
    virtual void SetDepthPrepass(bool enabled) { (void) enabled; }

    /// Whether the depth prepass is switched on (see SetDepthPrepass()).
    /// @return False for a renderer without one.
    [[nodiscard]] virtual bool IsDepthPrepassEnabled() const { return false; }

    /// Sets the shadow quality: on / off, cascades, resolution, distance,
    /// filtering. The values are brought into range first
    /// (ShadowSettings::Clamped()).
    ///
    /// Hosts apply the project setting (ProjectRenderingSettings) at startup;
    /// the editor again whenever it changes. Can be called at any time: a new
    /// resolution or cascade count recreates the shadow maps at the start of
    /// the next frame. Shadows also need a directional light that casts them
    /// (DirectionalLightDesc::castShadows).
    /// @param settings The new quality.
    virtual void SetShadowSettings(const ShadowSettings& settings) { (void) settings; }

    /// The shadow quality in use (after ShadowSettings::Clamped()).
    /// @return The settings; the defaults for a renderer without shadows.
    [[nodiscard]] virtual ShadowSettings GetShadowSettings() const { return {}; }

    /// The cascades the renderer would use for a camera, as boxes to draw
    /// (debugging: where each cascade starts and ends, how far it reaches).
    /// Computed with the current shadow settings, exactly as a view with this
    /// camera and light gets them; nothing is rendered or kept.
    /// @param view           The camera's view matrix.
    /// @param proj           Its perspective projection.
    /// @param lightDirection The way the directional light travels (SceneLighting::directionalDirection).
    /// @param[out] out       Receives the boxes; count 0 when there are none.
    /// @return False (count 0) with shadows off, an orthographic or unusable
    ///         camera, an unusable direction, or a renderer without shadows.
    virtual bool GetShadowCascadeBounds(const mat4& view, const mat4& proj, const vec3& lightDirection,
                                        ShadowCascadeBounds* out) const {
        (void) view;
        (void) proj;
        (void) lightDirection;
        if (out) *out = {};
        return false;
    }

    /// @}

    /// @name Views
    /// Each view is its own offscreen render target (colour + depth, plus an
    /// HDR scene target the colour target is tonemapped from) with its own
    /// size; ImGui panels sample the colour target. The renderer creates
    /// DEFAULT_VIEW in Init(); more views (e.g. a Game view) come from CreateView().
    /// @{

    /// Creates a new view. Must be called outside BeginFrame/EndFrame.
    /// @param width  Width in pixels (clamped to at least 1).
    /// @param height Height in pixels (clamped to at least 1).
    /// @return The new view, or INVALID_VIEW on failure.
    virtual ViewHandle CreateView(uint32_t width, uint32_t height) = 0;

    /// Frees a view's GPU resources, waiting for the GPU first.
    ///
    /// Must be called outside BeginFrame/EndFrame. Safe with INVALID_VIEW.
    /// DEFAULT_VIEW can't be destroyed.
    /// @param view View to destroy.
    virtual void DestroyView(ViewHandle view) = 0;

    /// Recreates a view's target at a new size; no-op if the size is unchanged.
    ///
    /// Must be called outside BeginFrame/EndFrame. On a real resize the view's
    /// SRV changes, so call CopyViewSRVTo() again.
    /// @param view   View to resize.
    /// @param width  New width in pixels.
    /// @param height New height in pixels.
    /// @return True on success, whether or not the target was recreated.
    virtual bool ResizeView(ViewHandle view, uint32_t width, uint32_t height) = 0;

    /// Returns whether ResizeView() with this size would recreate the target.
    /// @param view   View to check.
    /// @param width  Proposed width.
    /// @param height Proposed height.
    /// @return True if the size differs from the current one.
    [[nodiscard]] virtual bool ViewNeedsResize(ViewHandle view, uint32_t width, uint32_t height) const = 0;

    /// Starts recording into a view: clears it and sets its viewport.
    ///
    /// Each view at most once per frame. SetCamera() must follow before any draw.
    /// @param view View to record into.
    virtual void BeginView(ViewHandle view) = 0;

    /// Ends recording into the current view, tonemapping it first if no overlay did.
    virtual void EndView() = 0;

    /// Copies a view's SRV into a slot of the caller's shader-visible heap, e.g. ImGui's SRV heap.
    /// @param view         View whose colour target to expose.
    /// @param outCpuHandle Pointer to the destination `D3D12_CPU_DESCRIPTOR_HANDLE`.
    virtual void CopyViewSRVTo(ViewHandle view, void* outCpuHandle) const = 0;

    /// Shows a view in the window.
    ///
    /// At the end of this frame (in EndFrame(), after every submitted list)
    /// the view's colour target is copied over the back buffer. Call between
    /// BeginFrame and EndFrame, after the view's EndView(); one view per frame
    /// (a second call replaces the first). The view must be the window's size
    /// (ResizeView() it after Resize()); a mismatched view is skipped with a
    /// log line. It replaces whatever else is in the back buffer, so it is for
    /// hosts without an ImGui overlay (game.exe).
    /// @param view View to present.
    virtual void PresentView(ViewHandle view) = 0;

    /// @}

    /// @name Legacy single-target API
    /// These all operate on DEFAULT_VIEW.
    /// @{

    /// Same as BeginView(DEFAULT_VIEW).
    virtual void BeginOffscreen() = 0;

    /// Same as EndView().
    virtual void EndOffscreen() = 0;

    /// Resizes DEFAULT_VIEW. Must be called outside BeginFrame/EndFrame.
    /// @param width  New width in pixels.
    /// @param height New height in pixels.
    /// @return False if the resize failed.
    virtual bool ResizeOffscreen(uint32_t width, uint32_t height) = 0;

    /// Returns DEFAULT_VIEW's SRV descriptor handles.
    /// @param outCpuHandle Receives the `D3D12_CPU_DESCRIPTOR_HANDLE`.
    /// @param outGpuHandle Receives the `D3D12_GPU_DESCRIPTOR_HANDLE`.
    virtual void GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle) const = 0;

    /// Same as CopyViewSRVTo(DEFAULT_VIEW, outCpuHandle).
    /// @param outCpuHandle Pointer to the destination `D3D12_CPU_DESCRIPTOR_HANDLE`.
    virtual void CopyOffscreenSRVTo(void* outCpuHandle) const = 0;

    /// @}

    /// @name Swap chain and native access
    /// @{

    /// Resizes the swap chain. Must be called outside BeginFrame/EndFrame; flushes the GPU.
    /// @param width  New back buffer width.
    /// @param height New back buffer height.
    virtual void Resize(uint32_t width, uint32_t height) = 0;

    /// Returns the native device.
    /// @return An `ID3D12Device*`.
    [[nodiscard]] virtual void* GetDevice() const = 0;

    /// Returns the current back buffer's render target view.
    /// @param outCpuHandle Receives the `D3D12_CPU_DESCRIPTOR_HANDLE`.
    virtual void GetCurrentRTV(void* outCpuHandle) const = 0;

    /// @}

    /// @name Drawing
    /// Only between BeginView() and EndView().
    /// @{

    /// Sets the camera used by DrawMesh(), DrawDebugLines(), DrawDebugText()
    /// and DrawBillboards() until the next SetCamera().
    ///
    /// Call after each BeginView().
    /// @param view View matrix (row-major).
    /// @param proj Projection matrix (row-major).
    virtual void SetCamera(const mat4& view, const mat4& proj) = 0;

    /// Sets the lighting used by the DrawMesh() calls that follow, until the next SetLighting().
    ///
    /// Call after BeginView() and before the view's first DrawMesh();
    /// RenderSystem::Draw does this for every view. The data is copied
    /// (point lights included), so @p lighting only needs to live for the
    /// call. The renderer picks the point lights each view can see (at most
    /// 64, the nearest first). The exposure also sets the view's tonemap.
    /// Before any call the default SceneLighting applies: no lights, default
    /// environment.
    /// @param lighting The frame's lights and environment, in world space.
    virtual void SetLighting(const SceneLighting& lighting) = 0;

    /// Sets what the open view shows (debug view modes): the lit scene, the
    /// albedo, the lighting alone or the normals. Per view: BeginView() resets
    /// it to ViewMode::Lit, so a view that never calls this is always lit.
    ///
    /// Call after BeginView() and before the view's first DrawMesh(). Does
    /// nothing outside BeginView() / EndView(), or for a value out of range.
    /// Overlays (outline, debug lines and text, billboards) are unaffected.
    /// @param mode What to show.
    virtual void SetViewMode(ViewMode mode) { (void) mode; }

    /// Draws a mesh into the view's scene (HDR) target.
    ///
    /// Scene phase only: after an overlay call in the same view the mesh is
    /// dropped, with one warning per frame (see the call-sequence contract).
    /// Frustum culling uses the whole mesh's bounds, whatever @p range is.
    /// A mesh outside the camera is still drawn into the shadow maps when it
    /// could shade what the camera sees (unless @p castShadows is false).
    /// @param mesh        Mesh to draw.
    /// @param worldMatrix World transform (row-major).
    /// @param material    Surface appearance; defaults to the white fallback texture, no tint.
    /// @param range       The indices to draw (one submesh); the default draws the
    ///                    whole mesh. A range reaching past the mesh's last index
    ///                    draws nothing.
    /// @param castShadows False: the mesh casts no shadow (it still receives them).
    /// @param joints      Skinning matrices (`inverseBind * model`, row-major), one per joint of
    ///                    the mesh's skeleton, for a mesh uploaded with a skin stream; null draws
    ///                    it in its bind pose. Copied: only needs to live for the call.
    /// @param jointCount  Number of @p joints; above MAX_SKIN_JOINTS the joints are ignored.
    virtual void DrawMesh(MeshHandle mesh, const mat4& worldMatrix, const Material& material = {},
                          MeshRange range = {}, bool castShadows = true, const mat4* joints = nullptr,
                          uint32_t jointCount = 0) = 0;

    /// Draws an outline around a group of meshes, e.g. the selected entity and its children.
    ///
    /// An overlay: ends the view's scene phase. Drawn on top of what's
    /// already in the view. Call after the scene has been drawn (the outline
    /// is dimmed where the scene's depth hides the meshes) and before anything
    /// that should stay on top of it, such as debug lines. The outline has a
    /// constant pixel width at any distance.
    /// @param meshes        Array of @p count meshes.
    /// @param worldMatrices Array of @p count world transforms, matching @p meshes.
    /// @param count         Number of meshes.
    /// @param style         Outline colour and width.
    /// @param materials     Optional array of @p count materials, matching @p meshes:
    ///                      a Mask material's cut-out pixels (alpha below its
    ///                      cutoff) are left out of the outline, as they are of
    ///                      the scene. nullptr: every mesh outlined as opaque.
    virtual void DrawOutline(const MeshHandle* meshes, const mat4* worldMatrices, uint32_t count,
                             const OutlineStyle& style, const Material* materials = nullptr) = 0;

    /// Draws world-space line segments as a line list.
    ///
    /// An overlay: ends the view's scene phase. Segments are points[0]-points[1],
    /// points[2]-points[3], and so on. Points are copied immediately. Lines past
    /// the per-frame budget are dropped silently.
    /// @param points     Array of @p pointCount points.
    /// @param pointCount Number of points; should be even (a trailing odd point is ignored).
    /// @param color      Line colour.
    /// @param depthTest  False: always visible, drawn through geometry (e.g. physics
    ///                   colliders). True: hidden behind scene geometry; does not write depth.
    virtual void DrawDebugLines(const vec3* points, uint32_t pointCount, const vec3& color,
                                bool depthTest) = 0;

    /// Draws a line of debug text at a world-space point.
    ///
    /// An overlay: ends the view's scene phase. The text is centred on the
    /// anchor's position on screen and has a constant pixel size at any
    /// distance (16 px times SetDebugTextScale()), with a 1 px black drop
    /// shadow. Text is copied immediately. ASCII 32-126 only (anything else
    /// draws as `?`), at most 63 characters, one line.
    ///
    /// Every pixel of the text uses the anchor's depth, so with @p depthTest
    /// the whole label is hidden or shown by what lies between the camera and
    /// the anchor; it is never cut in half by a nearby surface. A label
    /// behind the camera is not drawn.
    ///
    /// Glyphs past the per-frame budget (MAX_DEBUG_TEXT_GLYPHS, all views)
    /// are dropped silently, a whole label at a time. Does nothing if the
    /// debug font wasn't found at Init (one warning is logged then).
    /// @param anchor    World-space point the text is centred on.
    /// @param text      Null-terminated text.
    /// @param color     Text colour (RGB, 0-1).
    /// @param depthTest False: always visible. True: hidden behind scene
    ///                  geometry; does not write depth.
    virtual void DrawDebugText(const vec3& anchor, const char* text, const vec3& color, bool depthTest) = 0;

    /// Draws a line of debug text at a fixed spot on the current view's screen.
    ///
    /// Like DrawDebugText(), but placed in pixels instead of at a world-space
    /// point: the text's top-left corner sits at (@p x, @p y), measured from
    /// the view's top-left corner, y down. Always visible, never depth tested;
    /// no camera is needed. Same font, size, drop shadow, character set, 63
    /// character limit and per-frame glyph budget. Used by nox_game.exe's
    /// stats overlay.
    ///
    /// Not pure, so renderer fakes written before it existed still compile.
    /// @param x     Pixels from the view's left edge to the text's left edge.
    /// @param y     Pixels from the view's top edge to the top of the text's line.
    /// @param text  Null-terminated text.
    /// @param color Text colour (RGB, 0-1).
    virtual void DrawScreenText(float x, float y, const char* text, const vec3& color) {
        (void) x;
        (void) y;
        (void) text;
        (void) color;
    }

    /// Height of one line of debug text, in pixels: how far apart to put
    /// DrawScreenText() lines. 0 when no debug font is loaded.
    /// @return The line height.
    [[nodiscard]] virtual float GetDebugTextLineHeight() const { return 0.f; }

    /// Draws camera-facing icons (billboards) from one texture, e.g. the
    /// editor's light and camera icons in the Scene view.
    ///
    /// An overlay: ends the view's scene phase. Each item is a square of its
    /// own pixel size at any distance, centred on its position on screen,
    /// alpha-blended. Like debug text, every pixel uses the item's depth.
    /// Drawn in two passes: the parts behind scene geometry first, with
    /// their alpha times @p hiddenAlpha, then the visible parts at full
    /// alpha. Neither writes depth. An item behind the camera is not drawn.
    ///
    /// The renderer knows nothing about what the texture holds; the caller
    /// picks each item's part of it with Billboard::uvRect. Items are copied
    /// immediately. Items with a non-finite position or a tint alpha of 0 are
    /// skipped; items past the per-frame budget (MAX_BILLBOARDS, all views)
    /// are dropped silently. Does nothing for an invalid or destroyed texture.
    /// @param texture     Texture from UploadTexture(); upload icon atlases as linear (srgb = false).
    /// @param items       Array of @p count billboards.
    /// @param count       Number of billboards.
    /// @param hiddenAlpha Alpha multiplier behind geometry, 0-1; 0 hides them there.
    virtual void DrawBillboards(TextureHandle texture, const Billboard* items, uint32_t count,
                                float hiddenAlpha) {
        (void) texture;
        (void) items;
        (void) count;
        (void) hiddenAlpha;
    }

    /// @}

    /// @name Debug text
    /// @{

    /// Sets the size of DrawDebugText() text: 16 px times @p scale.
    ///
    /// Must be called outside BeginFrame/EndFrame: a new size rebakes the
    /// debug font atlas (and waits for the GPU). The editor passes its DPI
    /// scale, the runtime keeps the default 1. Text is only ever drawn at the
    /// size it was baked at, so it stays sharp. Clamped to 0.5-4; can be
    /// called before Init().
    /// @param scale Text scale, 1 = 16 px.
    virtual void SetDebugTextScale(float scale) = 0;

    /// @}

    /// @name Meshes
    /// @{

    /// Uploads vertex and index data to GPU memory.
    ///
    /// Safe at any time, including between BeginFrame and EndFrame: the upload
    /// executes on the queue and completes before the call returns. Typical
    /// call sites are registry Load() and FlushPending() before the frame, and
    /// editor actions (open a scene, pick a mesh) during ImGui mid-frame.
    /// @param vertices    Array of @p vertexCount vertices; copied, only needs to live for the call.
    /// @param vertexCount Number of vertices.
    /// @param indices     Array of @p indexCount indices; copied, only needs to live for the call.
    /// @param indexCount  Number of indices.
    /// @param skin        Optional skin stream: @p vertexCount NoxSkinVertex (4 joint indices +
    ///                    4 weights each), uploaded as a second vertex buffer and read when the
    ///                    mesh is drawn with joints. Null for a static mesh. Copied.
    /// @return The new mesh, or INVALID_MESH on failure.
    virtual MeshHandle UploadMesh(const Vertex* vertices, uint32_t vertexCount, const uint32_t* indices,
                                  uint32_t indexCount, const NoxSkinVertex* skin = nullptr) = 0;

    /// Frees a mesh's GPU buffers. Safe with INVALID_MESH.
    ///
    /// Between BeginFrame and EndFrame the mesh stays alive until the end of
    /// EndFrame (lists recorded this frame may still draw it) and later
    /// DrawMesh() calls skip it. Outside a frame it is freed immediately.
    /// @param mesh Mesh to destroy.
    virtual void DestroyMesh(MeshHandle mesh) = 0;

    /// Returns a mesh's object-space axis-aligned bounds, computed at upload.
    /// @param mesh        Mesh to query.
    /// @param[out] outMin Receives the minimum corner; may be null.
    /// @param[out] outMax Receives the maximum corner; may be null.
    /// @return False for an invalid or destroyed handle.
    virtual bool GetMeshBounds(MeshHandle mesh, vec3* outMin, vec3* outMax) const = 0;

    /// @}

    /// @name Textures
    /// @{

    /// Uploads an RGBA8 image, with its mip chain, to GPU memory.
    ///
    /// Safe at any time, including between BeginFrame and EndFrame, like
    /// UploadMesh(): the copy runs on the renderer's own upload list and
    /// completes before the call returns.
    /// @param rgba     Every level, largest first, tightly packed: level i is
    ///                 `max(width >> i, 1) * max(height >> i, 1) * 4` bytes
    ///                 (the .noxtex layout). Only needs to live for the call.
    /// @param width    Width of mip 0 in pixels.
    /// @param height   Height of mip 0 in pixels.
    /// @param srgb     True for sRGB-encoded colour (albedo, UI art): sampled
    ///                 through an sRGB view, so shaders read linear values.
    ///                 False for data (normal maps, roughness, masks): sampled
    ///                 as stored. TextureLoader passes the cooked file's flag.
    /// @param mipCount Number of levels in @p rgba: 1 up to a full chain down
    ///                 to 1x1. Anything else is refused.
    /// @return The new texture, or INVALID_TEXTURE on failure.
    virtual TextureHandle UploadTexture(const uint8_t* rgba, uint32_t width, uint32_t height,
                                        bool srgb = true, uint32_t mipCount = 1) = 0;

    /// Frees a texture's GPU resources. Safe with INVALID_TEXTURE.
    ///
    /// Between BeginFrame and EndFrame the texture stays alive until the end
    /// of EndFrame (lists recorded this frame may still sample it), like
    /// DestroyMesh(); draws after the call fall back to white. Outside a
    /// frame it waits for the GPU and is freed immediately.
    /// @param texture Texture to destroy.
    virtual void DestroyTexture(TextureHandle texture) = 0;


    /// @name Environment maps
    /// HDR environment maps (roadmap). Not pure: a renderer without image-based
    /// lighting keeps the defaults, which upload nothing (scenes are then lit
    /// by the hemisphere).
    /// @{

    /// Uploads a cooked environment (prefiltered cube + SH9) for
    /// SceneLighting::environment.
    ///
    /// Safe at any time, like UploadTexture(): the copy completes before the
    /// call returns. EnvironmentLoader checks the data before it gets here.
    /// @param data The environment; its texels only need to live for the call.
    /// @return The new environment, or INVALID_ENVIRONMENT on failure.
    virtual EnvironmentHandle UploadEnvironment(const EnvironmentData& data) {
        (void) data;
        return INVALID_ENVIRONMENT;
    }

    /// Frees an environment's GPU resources. Safe with INVALID_ENVIRONMENT.
    /// Deferred to the end of EndFrame between BeginFrame and EndFrame, like DestroyTexture().
    /// @param environment Environment to destroy.
    virtual void DestroyEnvironment(EnvironmentHandle environment) { (void) environment; }

    /// @}
};