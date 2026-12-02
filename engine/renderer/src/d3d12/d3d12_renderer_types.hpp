#pragma once

#include "i_renderer.hpp"
#include "gpu_timing.hpp" // kMaxPassMarks
#include "environment_constants.hpp" // EnvironmentInfo

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <wrl/client.h>

// ── d3d12_renderer_types.hpp ───────────────────────────────────────────────
// Limits, heap slot layout and the GPU-side storage structs of D3D12Renderer.
// Split out of d3d12_renderer.hpp so the class declaration stays readable.

using Microsoft::WRL::ComPtr;

static constexpr uint32_t FRAME_COUNT = 2;
// Per frame: the frame's begin and end, then the pass marks (gpu_timing.hpp)
static constexpr uint32_t FRAME_TIMESTAMPS     = 2;
static constexpr uint32_t TIMESTAMPS_PER_FRAME = FRAME_TIMESTAMPS + nox::render::kMaxPassMarks;
static constexpr uint32_t MAX_PENDING_LISTS = 16;
static constexpr uint32_t MAX_MESHES = 1024;
static constexpr uint32_t MAX_DEBUG_LINE_VERTS = 1u << 18; // per frame, all views (262144 points, 3 MB)
static constexpr uint32_t MAX_DEBUG_TEXT_GLYPHS = 1u << 14; // per frame, all views (16384 glyphs, 1.8 MB with shadows)
static constexpr uint32_t MAX_BILLBOARDS = 1u << 12; // per frame, all views (4096 icons, 240 KB)
static constexpr uint32_t MAX_VIEWS = 4; // Scene view, Game view, room to spare

// Constant-buffer upload ring: bytes per frame in flight, all views. Every
// draw takes one 256-byte slot (DrawConstants, 144 bytes, rounded up to the
// CBV alignment) and every view one FrameConstants slot plus its point-light
// list (at most 64 * 32 bytes): 4 MB is ~16k draws a frame. Past it, draws are skipped and logged once per frame.
static constexpr uint64_t CONSTANT_RING_BYTES_PER_FRAME = 4ull * 1024 * 1024;

// Scene colour format: meshes render linear light into it; the tonemap pass
// turns it into the view's display target (VIEW_FORMAT)
static constexpr DXGI_FORMAT HDR_FORMAT  = DXGI_FORMAT_R16G16B16A16_FLOAT;
static constexpr DXGI_FORMAT VIEW_FORMAT = DXGI_FORMAT_R8G8B8A8_UNORM;

// ── Offscreen view ─────────────────────────────────────────────────────────
// One render target (colour + depth) with its own command list. Panels sample
// the colour target through a copy of srvHeap's descriptor.
//
// A frame of a view: meshes draw into `hdr` (linear, HDR_FORMAT) and depth;
// the tonemap pass then writes `target` (display colour, VIEW_FORMAT) from
// `hdr`, and the overlays (outline, debug lines, debug text, billboards) draw
// on top of `target`, still testing against the same depth buffer.
struct RenderView {
    ComPtr<ID3D12Resource>            target;
    ComPtr<ID3D12DescriptorHeap>      rtvHeap;
    ComPtr<ID3D12DescriptorHeap>      srvHeap; // CPU-only: copy source for the caller's shader-visible heap
    // Scene colour before tonemapping. SRV in the shared texture heap at
    // HDR_SRV_SLOT_BASE + view index
    ComPtr<ID3D12Resource>            hdr;
    ComPtr<ID3D12DescriptorHeap>      hdrRtvHeap;
    ComPtr<ID3D12Resource>            depth;
    // Selection mask for DrawOutline (R8G8: R = selection visible, G = covered
    // at all). SRV lives in the shared texture heap at OUTLINE_MASK_SLOT_BASE + view index
    ComPtr<ID3D12Resource>            mask;
    ComPtr<ID3D12DescriptorHeap>      maskRtvHeap;
    ComPtr<ID3D12DescriptorHeap>      dsvHeap;
    ComPtr<ID3D12CommandAllocator>    allocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> list;
    uint32_t width  = 0;
    uint32_t height = 0;
    uint64_t lastBegunFrame = UINT64_MAX; // m_fenceValue at the last BeginView — once per frame
    bool     alive  = false;
};

// ── GPU mesh storage ───────────────────────────────────────────────────────
struct GPUMesh {
    ComPtr<ID3D12Resource> vertexBuffer;
    ComPtr<ID3D12Resource> indexBuffer;
    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    D3D12_INDEX_BUFFER_VIEW ibv = {};
    // Skin stream (Skeletal animation step 4): one NoxSkinVertex per vertex,
    // vertex buffer slot 1 of the skinned pipelines. Null for a static mesh
    ComPtr<ID3D12Resource>   skinBuffer;
    D3D12_VERTEX_BUFFER_VIEW skinVbv = {};
    uint32_t indexCount = 0;
    vec3 boundsMin = {};  // object-space AABB of the uploaded vertices
    vec3 boundsMax = {};
    bool alive = false;
    bool pendingDestroy = false; // destroyed mid-frame; freed at the end of EndFrame

    [[nodiscard]] bool Skinned() const { return skinBuffer != nullptr; }
};

// ── GPU texture storage ───────────────────────────────────────────────────
static constexpr uint32_t MAX_TEXTURES = 256;

// Fixed slots in the shader-visible texture heap after the texture pool:
// one outline-mask SRV per view, one HDR scene-colour SRV per view, the debug
// font atlas, then the shadow map array (Shadows step 3: a null SRV while
// there is no shadow map, so the slot is always valid to bind)
static constexpr uint32_t OUTLINE_MASK_SLOT_BASE = MAX_TEXTURES;
static constexpr uint32_t HDR_SRV_SLOT_BASE      = OUTLINE_MASK_SLOT_BASE + MAX_VIEWS;
static constexpr uint32_t DEBUG_TEXT_ATLAS_SLOT  = HDR_SRV_SLOT_BASE + MAX_VIEWS;
static constexpr uint32_t SHADOW_MAP_SLOT        = DEBUG_TEXT_ATLAS_SLOT + 1;
// HDR environment maps (step 3b): one cube SRV per environment, a null cube
// SRV (t8 without an environment) and the BRDF lookup table
static constexpr uint32_t MAX_ENVIRONMENTS       = 16;
static constexpr uint32_t ENVIRONMENT_SLOT_BASE  = SHADOW_MAP_SLOT + 1;
static constexpr uint32_t ENVIRONMENT_NULL_SLOT  = ENVIRONMENT_SLOT_BASE + MAX_ENVIRONMENTS;
static constexpr uint32_t BRDF_LUT_SLOT          = ENVIRONMENT_NULL_SLOT + 1;
static constexpr uint32_t TEXTURE_HEAP_SIZE      = BRDF_LUT_SLOT + 1;

struct GPUTexture {
    ComPtr<ID3D12Resource>      resource;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle = {};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle = {};
    bool                        alive     = false;
    bool                        pendingDestroy = false; // see GPUMesh::pendingDestroy
};


// ── GPU environment storage (HDR environment maps, step 3b) ───────────────
// The prefiltered cube (R11G11B10_FLOAT, 6 slices, every mip) and what the
// Environment constants need of it
struct GPUEnvironment {
    ComPtr<ID3D12Resource>       resource;
    D3D12_GPU_DESCRIPTOR_HANDLE  gpuHandle = {}; // its cube SRV, ENVIRONMENT_SLOT_BASE + handle
    nox::render::EnvironmentInfo info;
    bool                         alive          = false;
    bool                         pendingDestroy = false; // see GPUMesh::pendingDestroy
};

// One glyph (or its shadow) for the debug text pipeline: a per-instance
// vertex. Matches the input layout in CreateDebugTextPipeline.
struct DebugTextInstance {
    float anchor[3]; // world space
    float color[3];
    float rect[4];   // x0, y0, x1, y1: pixels from the anchor on screen, y down
    float uv[4];     // u0, v0, u1, v1 in the atlas
};