#pragma once

#include "i_renderer.hpp"
#include "linear_allocator.hpp"
#include "billboard_layout.hpp"
#include "cascade_math.hpp"
#include "shadow_constants.hpp"
#include "shadow_debug.hpp"
#include "debug_text.hpp"
#include "gpu_constants.hpp"
#include "gpu_timing.hpp"
#include "mesh_culling.hpp"
#include "mesh_draw_queue.hpp"
#include "upload_ring.hpp"
#include "d3d12_renderer_types.hpp" // limits, heap slots, RenderView / GPUMesh / GPUTexture

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <vector>

// ── D3D12Renderer ──────────────────────────────────────────────────────────
// One class, implemented across several files by feature:
//   d3d12_renderer.cpp            Init/Shutdown, device setup, frame loop, GPU timing, DLL exports
//   d3d12_renderer_views.cpp      offscreen views: create/resize/destroy, BeginView/EndView, present
//   d3d12_renderer_resources.cpp  mesh and texture upload/destroy, material texture binding
//   d3d12_renderer_mesh.cpp       constant ring, mesh + depth prepass pipelines, DrawMesh and the mesh queue
//   d3d12_renderer_tonemap.cpp    tonemap pipeline, the end of a view's scene phase
//   d3d12_renderer_outline.cpp    selection outline pipeline and DrawOutline
//   d3d12_renderer_debug_draw.cpp debug lines and debug text
//   d3d12_renderer_billboards.cpp editor billboards
//   d3d12_renderer_shadows.cpp    shadow map array, shadow PSOs, cascades, the shadow pass
//   d3d12_shader_compile.cpp      shader file loading/compiling (d3d12_renderer_internal.hpp)
class D3D12Renderer : public IRenderer {
public:
    bool Init(void* windowHandle, uint32_t width, uint32_t height) override;
    void Shutdown() override;

    void BeginFrame() override;
    void Clear(float r, float g, float b) override;
    ViewHandle CreateView(uint32_t width, uint32_t height) override;
    void DestroyView(ViewHandle view) override;
    bool ResizeView(ViewHandle view, uint32_t width, uint32_t height) override;
    [[nodiscard]] bool ViewNeedsResize(ViewHandle view, uint32_t width, uint32_t height) const override;
    void BeginView(ViewHandle view) override;
    void EndView() override;
    void CopyViewSRVTo(ViewHandle view, void* outCpuHandle) const override;
    void PresentView(ViewHandle view) override;

    void BeginOffscreen() override { BeginView(DEFAULT_VIEW); }
    void EndOffscreen() override { EndView(); }
    void SubmitCommandList(void* commandList) override;
    void EndFrame() override;

    void Resize(uint32_t width, uint32_t height) override;
    bool ResizeOffscreen(uint32_t width, uint32_t height) override { return ResizeView(DEFAULT_VIEW, width, height); }

    [[nodiscard]] void* GetDevice() const override;
    [[nodiscard]] uint32_t GetFrameIndex() const override { return m_frameIndex; }
    [[nodiscard]] float GetLastGPUFrameTimeMs() const override { return m_lastGPUFrameTimeMs; }
    bool GetPassTimings(PassTimings* out) const override;
    void SetFrustumCulling(bool enabled) override { m_culler.SetEnabled(enabled); }
    [[nodiscard]] bool IsFrustumCullingEnabled() const override { return m_culler.Enabled(); }
    bool GetCullingStats(CullingStats* out) const override { return m_culler.LastFrame(out); }
    [[nodiscard]] uint32_t GetDrawCallCount() const override { return m_lastDrawCalls; }
    void SetDepthPrepass(bool enabled) override { m_depthPrepass = enabled; }
    [[nodiscard]] bool IsDepthPrepassEnabled() const override { return m_depthPrepass; }
    // Shadows (roadmap: Shadows): stored clamped. A new resolution or cascade
    // count recreates the shadow map at the next BeginFrame
    void SetShadowSettings(const ShadowSettings& settings) override {
        m_shadowSettings      = settings.Clamped();
        m_shadowCascadesDirty = true;
        m_shadowMapWarned     = false; // a failed shadow map is tried again with these
    }
    [[nodiscard]] ShadowSettings GetShadowSettings() const override { return m_shadowSettings; }
    bool GetShadowCascadeBounds(const mat4& view, const mat4& proj, const vec3& lightDirection,
                                ShadowCascadeBounds* out) const override;

    void SetCamera(const mat4& view, const mat4& proj) override;
    void SetLighting(const SceneLighting& lighting) override;
    void SetViewMode(ViewMode mode) override;

    void GetCurrentRTV(void* outCpuHandle) const override;
    void GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle) const override;
    void CopyOffscreenSRVTo(void* outCpuHandle) const override;

    MeshHandle UploadMesh(const Vertex* vertices, uint32_t vertexCount, const uint32_t* indices,
                          uint32_t indexCount, const NoxSkinVertex* skin = nullptr) override;
    void DestroyMesh(MeshHandle mesh) override;
    void DrawOutline(const MeshHandle* meshes, const mat4* worldMatrices, uint32_t count,
                     const OutlineStyle& style, const Material* materials = nullptr) override;
    bool GetMeshBounds(MeshHandle mesh, vec3* outMin, vec3* outMax) const override;
    void DrawMesh(MeshHandle mesh, const mat4& worldMatrix, const Material& material = {}, MeshRange range = {},
                  bool castShadows = true, const mat4* joints = nullptr, uint32_t jointCount = 0) override;
    void DrawDebugLines(const vec3* points, uint32_t pointCount, const vec3& color, bool depthTest) override;
    void DrawDebugText(const vec3& anchor, const char* text, const vec3& color, bool depthTest) override;
    void DrawScreenText(float x, float y, const char* text, const vec3& color) override;
    [[nodiscard]] float GetDebugTextLineHeight() const override {
        return m_debugFont.IsValid() ? m_debugFont.lineHeight : 0.f;
    }
    void SetDebugTextScale(float scale) override;
    void DrawBillboards(TextureHandle texture, const Billboard* items, uint32_t count, float hiddenAlpha) override;

    TextureHandle UploadTexture(const uint8_t* rgba, uint32_t width, uint32_t height, bool srgb = true,
                                uint32_t mipCount = 1) override;
    void DestroyTexture(TextureHandle texture) override;
    EnvironmentHandle UploadEnvironment(const EnvironmentData& data) override;
    void              DestroyEnvironment(EnvironmentHandle environment) override;

private:
    // ── Core D3D12 objects ─────────────────────────────────────────────────
    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_commandQueue;
    ComPtr<IDXGISwapChain3> m_swapChain;
    ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    ComPtr<ID3D12CommandAllocator> m_commandAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_commandList;
    ComPtr<ID3D12CommandAllocator> m_transitionAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_transitionList;

    // Per-frame scratch allocator
    LinearAllocator m_scratchAllocator{sizeof(ID3D12CommandList*) * MAX_PENDING_LISTS};
    ID3D12CommandList** m_pendingListData = nullptr;
    uint32_t m_pendingListCount = 0;

    // ── Swap chain back buffers ────────────────────────────────────────────
    ComPtr<ID3D12Resource> m_renderTargets[FRAME_COUNT];

    // ── Offscreen views ────────────────────────────────────────────────────
    // m_views[DEFAULT_VIEW] is created in Init. m_currentList is the list of
    // the view between BeginView and EndView (nullptr outside): DrawMesh and
    // DrawDebugLines record into it.
    RenderView                 m_views[MAX_VIEWS];
    ID3D12GraphicsCommandList* m_currentList = nullptr;
    ViewHandle                 m_currentView = INVALID_VIEW;

    // The current view's phase: false while meshes draw into its HDR target,
    // true once TonemapCurrentView has run (overlays draw into the display
    // target). DrawMesh after that is dropped with one warning per frame.
    bool m_viewTonemapped = false;
    bool m_lateMeshWarned = false;

    // PresentView: copied over the back buffer in EndFrame (Phase 22)
    ViewHandle m_presentView          = INVALID_VIEW;
    bool       m_presentSizeWarned    = false; // log a size mismatch once, not every frame

    // ── Synchronization ────────────────────────────────────────────────────
    ComPtr<ID3D12Fence> m_fence;
    HANDLE m_fenceEvent = nullptr;
    uint64_t m_fenceValue = 0;
    uint64_t m_frameFenceValues[FRAME_COUNT] = {};

    // ── GPU timestamp queries ──────────────────────────────────────────────
    ComPtr<ID3D12QueryHeap> m_timestampHeap;
    ComPtr<ID3D12Resource> m_timestampReadback;
    uint64_t* m_timestampData = nullptr;
    uint64_t m_gpuTimestampFreq = 0;
    float m_lastGPUFrameTimeMs = 0.f;
    bool m_timestampsReady = false;

    // Per-pass timing (Lighting step 7): the marks recorded into each frame
    // slot (a RenderPass or kPassMarkEnd per timestamp after the frame's two),
    // read back when the slot comes round again. m_currentPass is the open
    // view's pass, kPassMarkEnd outside a view.
    uint32_t m_passMarks[FRAME_COUNT][nox::render::kMaxPassMarks] = {};
    uint32_t m_passMarkCount[FRAME_COUNT] = {};
    uint32_t m_currentPass = nox::render::kPassMarkEnd;
    nox::render::PassTimingAverager m_passTimings;

    // Editor UI timing: a list handed to SubmitCommandList was recorded (and
    // closed) by its owner, so its timestamps go in two tiny lists around it,
    // one query each. Up to kMaxTimedSubmits lists a frame are timed; more
    // are still drawn, untimed. Same per-frame allocator pattern as the
    // transition list.
    static constexpr uint32_t kMaxTimedSubmits = 4;
    static constexpr uint32_t kStampLists      = kMaxTimedSubmits * 2;
    ComPtr<ID3D12CommandAllocator>    m_stampAllocators[kStampLists][FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_stampLists[kStampLists];
    uint32_t                          m_stampListsUsed = 0; // this frame

    // ── Constant buffers (upload ring) ─────────────────────────────────────
    // One persistently mapped UPLOAD buffer per frame in flight, each carved
    // up by its own UploadRing. m_constantRings[m_frameIndex] is reset in
    // BeginFrame: EndFrame has already waited on that frame's fence, so the
    // GPU is done with what the previous use of that slot wrote.
    // m_frameConstantsAddress is the current view's FrameConstants (b0); 0
    // means "not written yet": BeginView and SetCamera clear it and the next
    // draw writes it (EnsureFrameConstants).
    ComPtr<ID3D12Resource>      m_constantBuffers[FRAME_COUNT];
    void*                       m_constantMapped[FRAME_COUNT] = {};
    nox::render::UploadRing     m_constantRings[FRAME_COUNT];
    D3D12_GPU_VIRTUAL_ADDRESS   m_frameConstantsAddress  = 0;
    // The current view's point lights (t1), written together with the frame
    // constants; only valid while m_frameConstantsAddress is non-zero
    D3D12_GPU_VIRTUAL_ADDRESS   m_pointLightsAddress     = 0;
    bool                        m_constantOverflowWarned = false; // once per frame

    // ── Mesh pipeline ──────────────────────────────────────────────────────
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_meshPSO;
    ComPtr<ID3D12PipelineState> m_meshMaskedPSO; // PSMain with NOX_ALPHA_MASK: Mask materials (PBR step 7)
    ComPtr<ID3DBlob>            m_meshVS; // kept for the outline mask PSOs: identical clip positions, no z-fighting

    // ── Skinned pipelines (Skeletal animation step 4) ──────────────────────
    // VSMain built with NOX_SKINNED (a second vertex stream, joints in t7),
    // with every other state as its static twin. A draw with joints on a mesh
    // with a skin stream uses them; any that failed to build falls back to
    // the static pipeline (the mesh then draws in its bind pose, logged once
    // at Init). The selection outline stays static: DrawOutline has no joints.
    ComPtr<ID3DBlob>            m_meshSkinnedVS;
    ComPtr<ID3D12PipelineState> m_meshSkinnedPSO;
    ComPtr<ID3D12PipelineState> m_meshMaskedSkinnedPSO;
    ComPtr<ID3D12PipelineState> m_depthOpaqueSkinnedPSO;
    ComPtr<ID3D12PipelineState> m_depthMaskedSkinnedPSO;
    ComPtr<ID3D12PipelineState> m_meshEqualSkinnedPSO;
    ComPtr<ID3D12PipelineState> m_shadowOpaqueSkinnedPSO;
    ComPtr<ID3D12PipelineState> m_shadowMaskedSkinnedPSO;

    // ── Depth prepass (roadmap: Depth prepass, step 2) ─────────────────────
    // Depth-only PSOs (the mesh VS, no colour target): Opaque without a pixel
    // shader, Masked with PSDepthMask (the alpha clip). Shading PSO: PSMain
    // without the clip, depth EQUAL, no depth write; with the prepass every
    // material shades with it (gpu_constants.hpp: ShadingPipelineFor).
    // m_depthPrepass is the switch (SetDepthPrepass; on by default, the hosts
    // apply the project setting).
    // DepthPrepassActive() is false if any of the three PSOs failed to build,
    // so a broken prepass falls back to the single pass instead of drawing wrong.
    ComPtr<ID3D12PipelineState> m_depthOpaquePSO;
    ComPtr<ID3D12PipelineState> m_depthMaskedPSO;
    ComPtr<ID3D12PipelineState> m_meshEqualPSO;
    bool                        m_depthPrepass = true;
    // The project's shadow quality (SetShadowSettings), already clamped
    ShadowSettings              m_shadowSettings;
    [[nodiscard]] bool DepthPrepassActive() const {
        return m_depthPrepass && m_depthOpaquePSO && m_depthMaskedPSO && m_meshEqualPSO;
    }

    // ── Shadows (roadmap: Shadows, step 3; d3d12_renderer_shadows.cpp) ─────
    // One Texture2DArray (R32_TYPELESS: D32 to render, R32_FLOAT to sample),
    // one slice per cascade, shared by every view: each view renders it at
    // the start of its scene phase, then samples it (step 4). It rests in
    // PIXEL_SHADER_RESOURCE; the shadow pass moves it to DEPTH_WRITE and back
    // on the view's own list. Its SRV sits at SHADOW_MAP_SLOT (a null SRV
    // while there is none). Created at Init and recreated at BeginFrame when
    // the resolution or cascade count changes (after WaitForGPU: rare), freed
    // when shadows are switched off.
    //
    // PSOs: the mesh root signature and VSMain, no colour target, depth clip
    // off (casters in front of a cascade's near plane are clamped onto it),
    // slope-scaled bias. Opaque without a pixel shader and back-face culled;
    // Masked with PSDepthMask (cut-out shadows) and no culling, since alpha
    // cards (fences, foliage) are usually single-sided.
    //
    // m_shadowCascades: the open view's cascades, built on first use after
    // BeginView / SetCamera / SetLighting / SetShadowSettings
    // (EnsureShadowCascades). DrawMesh tests casters against them; the shadow
    // pass renders with them.
    ComPtr<ID3D12Resource>       m_shadowMap;
    ComPtr<ID3D12DescriptorHeap> m_shadowDsvHeap; // kMaxShadowCascades DSVs, one per slice
    uint32_t                     m_shadowMapResolution = 0; // of m_shadowMap; 0 without one
    uint32_t                     m_shadowMapSlices     = 0;
    uint32_t                     m_dsvDescriptorSize   = 0;
    ComPtr<ID3D12PipelineState>  m_shadowOpaquePSO;
    ComPtr<ID3D12PipelineState>  m_shadowMaskedPSO;
    nox::render::ShadowCascades  m_shadowCascades;
    bool                         m_shadowCascadesDirty = true;
    bool                         m_shadowMapWarned     = false; // creation failed: logged, not retried until SetShadowSettings

    // ── Outline pipeline (DrawOutline) ─────────────────────────────────────
    // Mask PSOs: the mesh root signature and vertex shader, flat output into
    // the view's R8G8 mask — "visible" depth-tests against the scene and writes
    // R, "covered" ignores depth and writes G. Edge PSO: full-screen triangle
    // that turns the mask's surroundings into the outline, alpha-blended.
    ComPtr<ID3D12PipelineState> m_outlineMaskVisiblePSO;
    ComPtr<ID3D12PipelineState> m_outlineMaskCoveredPSO;
    ComPtr<ID3D12RootSignature> m_outlineEdgeRootSig;
    ComPtr<ID3D12PipelineState> m_outlineEdgePSO;
    GPUMesh m_meshes[MAX_MESHES];

    // The open view's mesh draws (mesh_draw_queue.hpp): DrawMesh queues them,
    // RecordMeshQueue records them when the scene phase ends. Cleared by BeginView.
    nox::render::MeshDrawQueue m_meshQueue;

    // ── Tonemap pipeline ───────────────────────────────────────────────────
    // Full-screen triangle, HDR SRV in, display colour out (tonemap.hlsl).
    // m_exposureEV comes from nox.Environment (SetLighting). m_viewMode is the
    // open view's debug view mode (SetViewMode), back to Lit at BeginView:
    // Unlit and Normals skip exposure and ACES in this pass.
    ComPtr<ID3D12RootSignature> m_tonemapRootSig;
    ComPtr<ID3D12PipelineState> m_tonemapPSO;
    float                       m_exposureEV = 0.f;
    ViewMode                    m_viewMode   = ViewMode::Lit;

    // Sky pass (HDR environment maps, step 4; d3d12_renderer_sky.cpp)
    ComPtr<ID3D12RootSignature> m_skyRootSig;
    ComPtr<ID3D12PipelineState> m_skyPSO;

    // ── Debug draw pipeline ────────────────────────────────────────────────
    // Solid-colour line-list pipeline used by DrawDebugLines. Two PSOs share
    // one root signature: depth off (always visible, e.g. colliders) and depth
    // tested. Created once in Init alongside the mesh PSO.
    ComPtr<ID3D12RootSignature> m_debugRootSig;
    ComPtr<ID3D12PipelineState> m_debugPSO;       // depth off — always visible
    ComPtr<ID3D12PipelineState> m_debugPSODepth;  // depth test on, no depth write

    // Dynamic world-space line vertices for DrawDebugLines. One persistently
    // mapped UPLOAD buffer per frame in flight; the slot for m_frameIndex is
    // safe to overwrite once EndFrame has waited on that frame's fence.
    ComPtr<ID3D12Resource> m_debugLineBuffers[FRAME_COUNT];
    vec3*                  m_debugLineMapped[FRAME_COUNT] = {};
    uint32_t               m_debugLineUsed = 0; // points written this frame, by all views

    // ── Debug text pipeline (DrawDebugText) ────────────────────────────────
    // Instanced glyph quads: one DebugTextInstance per glyph and one per
    // shadow, 4-vertex strips built in the vertex shader. Same two depth modes
    // as debug lines, alpha-blended. The font is baked into an R8 atlas at
    // Init (and again by SetDebugTextScale); without the font file m_debugFont
    // stays invalid and DrawDebugText does nothing.
    ComPtr<ID3D12RootSignature> m_debugTextRootSig;
    ComPtr<ID3D12PipelineState> m_debugTextPSO;       // depth off — always visible
    ComPtr<ID3D12PipelineState> m_debugTextPSODepth;  // depth test on, no depth write
    ComPtr<ID3D12Resource>      m_debugTextBuffers[FRAME_COUNT];
    DebugTextInstance*          m_debugTextMapped[FRAME_COUNT] = {};
    uint32_t                    m_debugTextGlyphs = 0; // glyphs written this frame, by all views (shadows not counted)

    // Shared by DrawDebugText (world anchor, centred) and DrawScreenText
    // (screen anchor, top-left): see d3d12_renderer_debug_draw.cpp
    void DrawTextGlyphs(const vec3& anchor, const char* text, const vec3& color, bool depthTest, bool screen);

    // Draw calls (stats overlay): every Draw*Instanced this frame does
    // ++m_drawCalls; BeginFrame moves the total into m_lastDrawCalls
    uint32_t m_drawCalls     = 0;
    uint32_t m_lastDrawCalls = 0;

    ComPtr<ID3D12Resource>     m_debugTextAtlas; // SRV at DEBUG_TEXT_ATLAS_SLOT
    std::vector<uint8_t>       m_debugFontFile;  // the TTF, kept to rebake at a new scale
    nox::debugtext::DebugFont  m_debugFont;
    float                      m_debugTextScale = 1.0f;
    bool                       m_debugFontMissing = false; // warned once; not looked for again

    // ── Billboard pipeline (DrawBillboards) ────────────────────────────────
    // Instanced screen-aligned quads, like debug text: one BillboardInstance
    // per item, 4-vertex strips built in the vertex shader. Two PSOs, both
    // alpha-blended without depth writes: "hidden" (depth GREATER, alpha times
    // the call's hidden alpha) drawn first, then "visible" (LESS_EQUAL). The
    // texture is the caller's (UploadTexture), sampled linear-clamp.
    ComPtr<ID3D12RootSignature>      m_billboardRootSig;
    ComPtr<ID3D12PipelineState>      m_billboardHiddenPSO;
    ComPtr<ID3D12PipelineState>      m_billboardVisiblePSO;
    ComPtr<ID3D12Resource>           m_billboardBuffers[FRAME_COUNT];
    nox::render::BillboardInstance*  m_billboardMapped[FRAME_COUNT] = {};
    uint32_t                         m_billboardsUsed = 0; // instances written this frame, by all views

    // ── Upload resources (dedicated — never shared with frame rendering) ────
    ComPtr<ID3D12CommandAllocator>    m_uploadAllocator;
    ComPtr<ID3D12GraphicsCommandList> m_uploadList;

    // ── Texture pool ────────────────────────────────────────────────────────
    // Descriptor heap for all texture SRVs. Slot 0 is always the white
    // fallback, slot 1 the flat normal map (CreateWhiteTexture).
    ComPtr<ID3D12DescriptorHeap> m_srvHeap;
    uint32_t                     m_srvDescriptorSize = 0;
    GPUTexture                   m_textures[MAX_TEXTURES];
    TextureHandle                m_whiteTexture      = INVALID_TEXTURE;
    TextureHandle                m_flatNormalTexture = INVALID_TEXTURE; // (128, 128, 255): +Z, the empty normal map

    // Camera matrices set via SetCamera() — used by DrawMesh
    mat4 m_viewMatrix = {};
    mat4 m_projMatrix = {};

    // Frustum culling of DrawMesh: the open view's frustum (from SetCamera),
    // the on/off switch and the per-frame counters (mesh_culling.hpp)
    nox::render::MeshCuller m_culler;

    // Lighting set via SetLighting(), copied: m_lighting.pointLights points
    // into m_pointLights. Read when a view's frame constants are written
    // (Lighting step 5); the exposure drives the tonemap already
    SceneLighting           m_lighting;
    std::vector<PointLight> m_pointLights;

    // ── State ──────────────────────────────────────────────────────────────
    uint32_t m_rtvDescriptorSize = 0;
    uint32_t m_frameIndex = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    HWND m_hwnd = nullptr;

    // True between BeginFrame and EndFrame. Frame command lists recorded so far
    // haven't executed yet and may reference any mesh or texture, so freeing
    // one then would free a resource the GPU is about to use (DEVICE_HUNG).
    // DestroyMesh / DestroyTexture therefore defer mid-frame destroys to the
    // end of EndFrame; target recreation (Resize, CreateView, ResizeView,
    // DestroyView) is refused. Uploads are fine mid-frame: they execute and
    // finish on the queue before the frame's lists are submitted.
    bool m_frameInFlight = false;

    // Destroys requested mid-frame, carried out at the end of EndFrame. The
    // slots stay alive (so no upload reuses them this frame) but are skipped
    // by later draws
    std::vector<MeshHandle>    m_deferredMeshDestroys;
    std::vector<TextureHandle>     m_deferredTextureDestroys;
    std::vector<EnvironmentHandle> m_deferredEnvironmentDestroys;

    // HDR environment maps (step 3b, d3d12_renderer_environment.cpp)
    GPUEnvironment         m_environments[MAX_ENVIRONMENTS];
    ComPtr<ID3D12Resource> m_brdfLut; // R32G32_FLOAT, kBrdfLutSize^2, at BRDF_LUT_SLOT
    // d3d12_renderer_sky.cpp — the environment map behind the scene. Not
    // fatal: without the pipeline the background stays the clear colour
    bool CreateSkyPipeline();
    // Draws the sky into the open view's HDR target, after its meshes; does
    // nothing without an environment, with showSky off or in a debug view mode
    void RecordSkyPass();

    // ── Private helpers, by the file they live in ──────────────────────────

    // d3d12_renderer.cpp — device, frame loop, timing
    bool CreateDevice();
    bool CreateCommandQueue();
    bool CreateSwapChain();
    bool CreateRTVHeap();
    bool CreateCommandAllocatorAndList();
    bool CreateFence();
    bool CreateTimestampQueryHeap();
    void FlushDeferredDestroys();
    void WaitForGPU();
    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE CurrentRTV() const;
    static void TransitionBarrier(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                                  D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
    bool CreatePerFrameAllocators(ComPtr<ID3D12CommandAllocator> outAllocators[FRAME_COUNT],
                                  ComPtr<ID3D12GraphicsCommandList>& outList, const char* debugName) const;

    // Ends the open view's pass and starts `pass` (a RenderPass value, or
    // kPassMarkEnd): one timestamp on the current list. Same pass: nothing.
    void MarkPass(uint32_t pass);
    void MarkPass(RenderPass pass) { MarkPass(static_cast<uint32_t>(pass)); }

    // Records one pass mark into the next stamp list and returns it (closed),
    // or nullptr when none is free
    ID3D12CommandList* RecordStampList(uint32_t mark);

    // d3d12_renderer_views.cpp
    // (Re)creates the colour/depth targets and their descriptors for a view
    bool CreateViewTargets(RenderView& view, uint32_t width, uint32_t height) const;
    [[nodiscard]] bool IsLiveView(ViewHandle view) const {
        return view < MAX_VIEWS && m_views[view].alive;
    }

    // d3d12_renderer_resources.cpp — meshes, textures
    bool CreateTextureHeap();
    bool CreateWhiteTexture();

    // Upload data to a committed DEFAULT heap resource via a temporary UPLOAD heap.
    // Returns the GPU resource; the upload heap is released after the copy.
    ComPtr<ID3D12Resource> UploadToGPU(const void* data, uint64_t byteSize, D3D12_RESOURCE_STATES finalState);

    // Creates a 2D texture and uploads tightly packed pixels into it, every
    // mip level largest first; it ends in PIXEL_SHADER_RESOURCE. Used by
    // UploadTexture (RGBA8, UNORM or UNORM_SRGB: same bytes, the format
    // decides how they're read) and the debug font atlas (R8, one mip).
    // Waits for the GPU like every upload.
    ComPtr<ID3D12Resource> UploadTexture2D(const uint8_t* pixels, uint32_t width, uint32_t height,
                                           DXGI_FORMAT format, uint32_t bytesPerPixel, uint32_t mipCount = 1);

    // Binds the five material texture tables (t0-t4) of the mesh root
    // signature: each slot's own SRV, or its neutral default when the handle
    // is invalid, destroyed or about to be (white; flat normal for t2).
    // nullptr binds every default (the outline masks read none, but a table
    // left unset is invalid)
    void BindMaterialTextures(ID3D12GraphicsCommandList* list, const Material* material) const;

    // The texture's GPU handle if it can be sampled now, else the fallback's
    [[nodiscard]] D3D12_GPU_DESCRIPTOR_HANDLE TextureOr(TextureHandle texture, TextureHandle fallback) const;

    // d3d12_renderer_environment.cpp — environment cubes, BRDF LUT
    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE SrvCpu(uint32_t slot) const; // a slot in m_srvHeap
    [[nodiscard]] D3D12_GPU_DESCRIPTOR_HANDLE SrvGpu(uint32_t slot) const;
    // The null cube SRV and the LUT. Not fatal: without them every view uses the hemisphere
    bool CreateEnvironmentResources();
    // The environment SetLighting gave this view, or null
    [[nodiscard]] const GPUEnvironment* ViewEnvironment() const;
    // b3, t8 and t9 for the shading pass, once per view (RecordMeshQueue).
    // False when the constant ring is full
    bool BindEnvironment();

    // d3d12_renderer_mesh.cpp — constants, mesh pipelines, the mesh queue
    bool CreateConstantBuffers();
    bool CreateMeshPipeline();
    // The depth prepass PSOs; non-fatal (logged): without them the prepass is off
    bool CreateDepthPrepassPipelines();

    // The current view's FrameConstants (b0) and point lights (t1, culled
    // against this view): written into this frame's ring on first use after
    // BeginView / SetCamera / SetLighting. False when the ring is full
    // (logged) or outside BeginView/EndView.
    bool EnsureFrameConstants();

    // Writes one draw's DrawConstants (b1) into this frame's ring.
    // @return Its GPU address, or 0 when the ring is full (logged).
    D3D12_GPU_VIRTUAL_ADDRESS PushDrawConstants(const mat4& worldMatrix, const Material& material);

    // Logs a full constant ring once per frame
    void ReportConstantOverflow();

    // Builds the skinned twin of a mesh PSO: the same state with the
    // NOX_SKINNED vertex shader and the two-stream input layout. Null (and
    // logged) when there is no skinned VS or creation fails
    ComPtr<ID3D12PipelineState> CreateSkinnedVariant(D3D12_GRAPHICS_PIPELINE_STATE_DESC desc, const char* name);

    // Skeletal animation step 4: the skinned pipeline for a skinned draw when
    // it exists, else the static one
    static ID3D12PipelineState* PickPso(const ComPtr<ID3D12PipelineState>& staticPso,
                                        const ComPtr<ID3D12PipelineState>& skinnedPso, bool skinned) {
        return skinned && skinnedPso ? skinnedPso.Get() : staticPso.Get();
    }

    // Whether a queued item draws skinned: it has joints, its mesh a skin
    // stream, and the skinned VS exists (the pipelines fall back one by one)
    [[nodiscard]] bool DrawsSkinned(const nox::render::MeshDrawItem& item) const;

    // Binds a mesh's vertex buffers (with the skin stream in slot 1 when
    // skinned) and index buffer, and the item's joints (t7; any valid address
    // for a static draw, which never reads it)
    void BindMeshForItem(ID3D12GraphicsCommandList* list, const nox::render::MeshDrawItem& item, bool skinned) const;

    // Records the open view's queued mesh draws into its list, then empties
    // the queue: with the prepass a depth pass and a shading pass, without it
    // one pass, each in submit order. Called by TonemapCurrentView, so it runs
    // exactly once per view, at the end of the scene phase.
    void RecordMeshQueue();

    // One pass over the queue. depthOnly: the depth PSOs; otherwise the
    // shading PSOs for `prepass` (ShadingPipelineFor)
    void RecordMeshPass(bool depthOnly, bool prepass);

    // d3d12_renderer_shadows.cpp
    // The two shadow PSOs; non-fatal (logged): without them there are no shadows
    bool CreateShadowPipelines();

    // Makes the shadow map match the settings: created, recreated (new
    // resolution or cascade count) or freed (shadows off). Waits for the GPU
    // before replacing one. Called by Init and BeginFrame, never mid-frame.
    void UpdateShadowMap();

    // Frees the shadow map and leaves a null SRV in its slot
    void ReleaseShadowMap();

    // Writes the SRV at SHADOW_MAP_SLOT: the shadow map, or a null SRV
    void WriteShadowMapSrv();

    // Whether the open view renders shadows: settings on, PSOs and map built,
    // a directional light that casts them, cascades that could be built for
    // this camera. Builds the cascades first if they are stale.
    bool ShadowsActiveForView();

    // Rebuilds m_shadowCascades if a camera, lighting or settings change made them stale
    void EnsureShadowCascades();

    // The shadow pass of the open view: every cascade's slice cleared, then
    // the queued casters drawn into the cascades they reach. Recorded by
    // RecordMeshQueue before the depth prepass; leaves the HDR target, depth
    // and the view's viewport bound again. Nothing when the view has no shadows.
    void RecordShadowPass();

    // Binds what the shading pass reads to receive shadows (step 4): the
    // view's ShadowConstants (b2, from the cascades the shadow pass just
    // rendered, or "no shadows") and the shadow map table (t6). Once per view,
    // after RecordShadowPass. False when the constant ring is full (logged):
    // the view then draws no meshes this frame.
    bool BindShadowReceiving();

    // The shadow map's SRV in the shader-visible heap (a null SRV without one)
    [[nodiscard]] D3D12_GPU_DESCRIPTOR_HANDLE ShadowMapSrvGpu() const;

    // d3d12_renderer_tonemap.cpp
    bool CreateTonemapPipeline();

    // Ends the current view's scene phase: records the queued mesh draws,
    // tonemaps its HDR target into the display target and leaves that (plus
    // depth) bound for the overlays. Once per view; later calls do nothing.
    // Called by the first overlay draw, or by EndView when there is none.
    void TonemapCurrentView();

    // d3d12_renderer_outline.cpp
    bool CreateOutlinePipeline();

    // d3d12_renderer_debug_draw.cpp
    bool CreateDebugPipeline();
    bool CreateDebugTextPipeline();

    // Reads the debug font next to the DLL (once) and bakes it at
    // 16 px * m_debugTextScale into m_debugTextAtlas. False leaves debug text off.
    bool BakeDebugTextAtlas();

    // d3d12_renderer_billboards.cpp
    bool CreateBillboardPipeline();
    void ReleaseBillboardPipeline();  // Shutdown
};