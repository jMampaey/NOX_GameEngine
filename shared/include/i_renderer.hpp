#pragma once

#include "i_module.hpp"
#include "types.hpp"

struct IRenderer : IModule {
    // ── Call-sequence contract ─────────────────────────────────────────────
    // Each frame must follow this exact order. Violations produce undefined
    // GPU behaviour; debug asserts fire on state-transition errors.
    //
    //   BeginFrame()
    //     Clear(r, g, b)
    //     BeginView(view)                // once per view per frame, any number of views
    //       SetCamera(view, proj)        // after BeginView, before any DrawMesh
    //       DrawMesh(...)                // zero or more
    //       DrawDebugLines(...)
    //     EndView()
    //     ...                            // next view
    //     SubmitCommandList(imguiList)   // optional, e.g. ImGui
    //     PresentView(view)              // optional: show a view in the window (game.exe)
    //   EndFrame()
    //
    // BeginOffscreen / EndOffscreen are BeginView(DEFAULT_VIEW) / EndView().
    // The debug-line budget (MAX_DEBUG_LINE_VERTS) is shared by all views in a frame.
    //
    // UploadMesh / UploadTexture:
    //   Allowed at any time. Each upload executes on the queue and is waited
    //   for before it returns, so it's complete before this frame's lists are
    //   submitted.
    //
    // DestroyMesh / DestroyTexture:
    //   Allowed at any time. Between BeginFrame and EndFrame they are deferred
    //   to the end of EndFrame (lists recorded this frame may still use the
    //   resource); later draws this frame skip it.
    //
    // Resize / ResizeOffscreen / CreateView / ResizeView / DestroyView:
    //   Must be called OUTSIDE BeginFrame/EndFrame.
    //   Resize triggers a full GPU flush internally.
    // ──────────────────────────────────────────────────────────────────────

    // Lifecycle
    virtual bool Init(void* windowHandle, uint32_t width, uint32_t height) = 0;
    void Shutdown() override = 0;

    // Frame
    virtual void BeginFrame() = 0;
    virtual void Clear(float r, float g, float b) = 0;
    [[nodiscard]] virtual uint32_t GetFrameIndex() const = 0;

    // ── Views ──────────────────────────────────────────────────────────────
    // Each view is its own offscreen render target (colour + depth) with its
    // own size; ImGui panels sample them. The renderer creates DEFAULT_VIEW in
    // Init; more (e.g. a Game view) come from CreateView.

    // New view of the given size (clamped to at least 1x1). INVALID_VIEW on failure.
    virtual ViewHandle CreateView(uint32_t width, uint32_t height) = 0;
    // Frees the view's GPU resources (waits for the GPU). Safe with INVALID_VIEW.
    // DEFAULT_VIEW can't be destroyed.
    virtual void DestroyView(ViewHandle view) = 0;
    // Recreates the target at the new size; no-op if unchanged. On a real resize
    // the view's SRV changes — call CopyViewSRVTo again (returns true either way on success).
    virtual bool ResizeView(ViewHandle view, uint32_t width, uint32_t height) = 0;
    // True if ResizeView(view, width, height) would recreate the target
    [[nodiscard]] virtual bool ViewNeedsResize(ViewHandle view, uint32_t width, uint32_t height) const = 0;

    // Start recording into a view: clears it and sets its viewport. Each view
    // at most once per frame. SetCamera must follow before any draw.
    virtual void BeginView(ViewHandle view) = 0;
    virtual void EndView() = 0;

    // Copies the view's SRV (CPU descriptor) into a slot of the caller's
    // shader-visible heap, e.g. the ImGui SRV heap.
    virtual void CopyViewSRVTo(ViewHandle view, void* outCpuHandle) const = 0;

    // Shows a view in the window: at the end of this frame (in EndFrame, after
    // every submitted list) the view's colour target is copied over the back
    // buffer. Between BeginFrame and EndFrame, after the view's EndView; one
    // view per frame (a second call replaces the first). The view must be the
    // window's size (ResizeView it after Resize) — a mismatched view is
    // skipped with a log line. It replaces whatever else is in the back
    // buffer, so it is for hosts without an ImGui overlay (game.exe, Phase 22).
    virtual void PresentView(ViewHandle view) = 0;

    // Legacy single-target API: all of these operate on DEFAULT_VIEW
    virtual void BeginOffscreen() = 0;
    virtual void EndOffscreen() = 0;
    virtual bool ResizeOffscreen(uint32_t width, uint32_t height) = 0;

    // Inject additional command lists before Present (e.g. ImGui)
    virtual void SubmitCommandList(void* commandList) = 0;

    virtual void EndFrame() = 0;

    // Swap chain
    virtual void Resize(uint32_t width, uint32_t height) = 0;

    // Accessors — return void* to avoid leaking D3D12 types across the boundary
    [[nodiscard]] virtual void* GetDevice() const = 0;
    virtual void GetCurrentRTV(void* outCpuHandle) const = 0;
    virtual void GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle) const = 0;
    virtual void CopyOffscreenSRVTo(void* outCpuHandle) const = 0;

    // GPU frame time measured last frame (milliseconds). Returns 0 on first frame.
    [[nodiscard]] virtual float GetLastGPUFrameTimeMs() const = 0;

    // Set the view and projection matrices used by DrawMesh / DrawDebugLines
    // until the next SetCamera. Call after each BeginView. Both matrices are row-major.
    virtual void SetCamera(const mat4& view, const mat4& proj) = 0;

    // ── Mesh API ───────────────────────────────────────────────────────────
    // Upload vertex + index data to GPU memory. Returns INVALID_MESH on failure.
    // vertices and indices must remain valid until the call returns — the renderer
    // copies them into GPU buffers immediately via a dedicated upload command list.
    //
    // Frame-safety contract:
    //   Safe at any time, including between BeginFrame and EndFrame: the upload
    //   executes on the queue and completes before the call returns, so it is
    //   finished before the frame's own command lists are even submitted.
    //   Typical call sites: registry Load() and FlushPending() before the frame,
    //   and editor actions (open a scene, pick a mesh) during ImGui mid-frame.
    virtual MeshHandle UploadMesh(const Vertex* vertices, uint32_t vertexCount, const uint32_t* indices,
                                  uint32_t indexCount) = 0;

    // Free GPU buffers associated with a mesh. Safe to call with INVALID_MESH.
    // Between BeginFrame and EndFrame the mesh stays alive until the end of
    // EndFrame (command lists recorded this frame may still draw it) and is
    // skipped by any later DrawMesh; outside a frame it is freed immediately.
    virtual void DestroyMesh(MeshHandle mesh) = 0;

    // Object-space axis-aligned bounds of a live mesh (min/max vertex
    // position), computed at upload. False for an invalid or destroyed handle.
    // Either out-pointer may be null.
    virtual bool GetMeshBounds(MeshHandle mesh, vec3* outMin, vec3* outMax) const = 0;

    // Outline around a group of meshes (e.g. the selected entity and its
    // children), drawn into the open view on top of what's already there.
    // Call between BeginView and EndView, after the scene has been drawn (the
    // outline is dimmed where the scene's depth hides the meshes) and before
    // anything that should stay on top of it, such as debug lines. The
    // outline has a constant pixel width at any distance.
    virtual void DrawOutline(const MeshHandle* meshes, const mat4* worldMatrices, uint32_t count,
                             const OutlineStyle& style) = 0;

    // Submit a draw call for mesh inside BeginOffscreen/EndOffscreen.
    // worldMatrix is row-major (D3D convention).
    // material   — surface appearance; defaults to white fallback texture, no tint.
    // Must only be called between BeginOffscreen and EndOffscreen.
    virtual void DrawMesh(MeshHandle mesh, const mat4& worldMatrix,
                          const Material& material = {}) = 0;

    // Draw world-space line segments as a line list: points[0]-points[1],
    // points[2]-points[3], ... pointCount must be even (a trailing odd point is
    // ignored). Points are copied immediately, so the array only needs to live
    // for the duration of the call. Silently drops lines once the per-frame line
    // budget is exhausted.
    // depthTest = false: always visible, drawn through geometry (e.g. physics colliders).
    // depthTest = true:  hidden behind scene geometry; does not write depth.
    // Must be called between BeginOffscreen and EndOffscreen.
    virtual void DrawDebugLines(const vec3* points, uint32_t pointCount, const vec3& color,
                                bool depthTest) = 0;

    // ── Texture API ────────────────────────────────────────────────────────
    // Upload an RGBA8 image to GPU memory. Returns INVALID_TEXTURE on failure.
    // rgba must point to width * height * 4 bytes of RGBA8 data.
    // Data must remain valid until the call returns.
    //
    // Frame-safety contract: same as UploadMesh — must NOT be called between
    // BeginFrame and EndFrame. A debug assert fires on violation.
    virtual TextureHandle UploadTexture(const uint8_t* rgba, uint32_t width, uint32_t height) = 0;

    // Free GPU resources associated with a texture. Safe to call with INVALID_TEXTURE.
    virtual void DestroyTexture(TextureHandle texture) = 0;
};