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
    //     BeginOffscreen()
    //       SetCamera(view, proj)        // before any DrawMesh
    //       DrawMesh(...)                // zero or more
    //     EndOffscreen()
    //     SubmitCommandList(imguiList)   // optional, e.g. ImGui
    //   EndFrame()
    //
    // UploadMesh / UploadTexture:
    //   Must be called OUTSIDE BeginFrame/EndFrame (e.g. before BeginFrame).
    //   The upload command list shares the command queue with frame lists;
    //   submitting mid-frame produces undefined GPU ordering.
    //
    // Resize / ResizeOffscreen:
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

    // Offscreen render target — 3D scene renders here, ImGui samples it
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

    // Set the view and projection matrices used for all DrawMesh calls this frame.
    // Must be called before any DrawMesh calls. Both matrices are row-major.
    virtual void SetCamera(const mat4& view, const mat4& proj) = 0;

    // ── Mesh API ───────────────────────────────────────────────────────────
    // Upload vertex + index data to GPU memory. Returns INVALID_MESH on failure.
    // vertices and indices must remain valid until the call returns — the renderer
    // copies them into GPU buffers immediately via a dedicated upload command list.
    //
    // Frame-safety contract:
    //   Safe to call OUTSIDE a frame (before BeginFrame or after EndFrame).
    //   Must NOT be called between BeginFrame and EndFrame — the upload command
    //   list shares the command queue with the frame lists and submitting mid-frame
    //   produces undefined GPU ordering. A debug assert fires on violation.
    //   Typical call sites: registry Load() and FlushPending(), which are both
    //   called before BeginOffscreen().
    virtual MeshHandle UploadMesh(const Vertex* vertices, uint32_t vertexCount, const uint32_t* indices,
                                  uint32_t indexCount) = 0;

    // Free GPU buffers associated with a mesh. Safe to call with INVALID_MESH.
    virtual void DestroyMesh(MeshHandle mesh) = 0;

    // Submit a draw call for mesh inside BeginOffscreen/EndOffscreen.
    // worldMatrix is row-major (D3D convention).
    // material   — surface appearance; defaults to white fallback texture, no tint.
    // Must only be called between BeginOffscreen and EndOffscreen.
    virtual void DrawMesh(MeshHandle mesh, const mat4& worldMatrix,
                          const Material& material = {}) = 0;

    // Draw a wireframe box for physics debug visualization.
    // world encodes position + rotation + scale; set scale = halfExtents so the
    // unit-cube vertices (±1 per axis) map to the collider surface.
    // Depth testing is disabled — boxes always show through geometry.
    // Must be called between BeginOffscreen and EndOffscreen.
    virtual void DrawDebugBox(const mat4& world, const vec3& color) = 0;

    // Draw world-space line segments as a line list: points[0]-points[1],
    // points[2]-points[3], ... pointCount must be even (a trailing odd point is
    // ignored). Points are copied immediately, so the array only needs to live
    // for the duration of the call. Silently drops lines once the per-frame line
    // budget is exhausted.
    // depthTest = false: always visible, drawn through geometry (like DrawDebugBox).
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