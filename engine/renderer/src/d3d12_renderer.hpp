#pragma once

#include "i_renderer.hpp"
#include "linear_allocator.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <vector>

using Microsoft::WRL::ComPtr;

static constexpr uint32_t FRAME_COUNT = 2;
static constexpr uint32_t TIMESTAMPS_PER_FRAME = 2;
static constexpr uint32_t MAX_PENDING_LISTS = 16;
static constexpr uint32_t MAX_MESHES = 1024;
static constexpr uint32_t MAX_DEBUG_LINE_VERTS = 1u << 18; // per frame (262144 points, 3 MB)

// ── GPU mesh storage ───────────────────────────────────────────────────────
struct GPUMesh {
    ComPtr<ID3D12Resource> vertexBuffer;
    ComPtr<ID3D12Resource> indexBuffer;
    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    D3D12_INDEX_BUFFER_VIEW ibv = {};
    uint32_t indexCount = 0;
    bool alive = false;
};

// ── GPU texture storage ───────────────────────────────────────────────────
static constexpr uint32_t MAX_TEXTURES = 256;

struct GPUTexture {
    ComPtr<ID3D12Resource>      resource;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle = {};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle = {};
    bool                        alive     = false;
};

class D3D12Renderer : public IRenderer {
public:
    bool Init(void* windowHandle, uint32_t width, uint32_t height) override;
    void Shutdown() override;

    void BeginFrame() override;
    void Clear(float r, float g, float b) override;
    void BeginOffscreen() override;
    void EndOffscreen() override;
    void SubmitCommandList(void* commandList) override;
    void EndFrame() override;

    void Resize(uint32_t width, uint32_t height) override;
    bool ResizeOffscreen(uint32_t width, uint32_t height) override;

    [[nodiscard]] void* GetDevice() const override;
    [[nodiscard]] uint32_t GetFrameIndex() const override { return m_frameIndex; }
    [[nodiscard]] float GetLastGPUFrameTimeMs() const override { return m_lastGPUFrameTimeMs; }

    void SetCamera(const mat4& view, const mat4& proj) override;

    void GetCurrentRTV(void* outCpuHandle) const override;
    void GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle) const override;
    void CopyOffscreenSRVTo(void* outCpuHandle) const override;

    MeshHandle UploadMesh(const Vertex* vertices, uint32_t vertexCount, const uint32_t* indices,
                          uint32_t indexCount) override;
    void DestroyMesh(MeshHandle mesh) override;
    void DrawMesh(MeshHandle mesh, const mat4& worldMatrix,
                  const Material& material = {}) override;
    void DrawDebugBox(const mat4& world, const vec3& color) override;
    void DrawDebugLines(const vec3* points, uint32_t pointCount, const vec3& color, bool depthTest) override;

    TextureHandle UploadTexture(const uint8_t* rgba, uint32_t width, uint32_t height) override;
    void DestroyTexture(TextureHandle texture) override;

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

    // ── Offscreen render target ────────────────────────────────────────────
    ComPtr<ID3D12Resource> m_offscreenTarget;
    ComPtr<ID3D12DescriptorHeap> m_offscreenRtvHeap;
    ComPtr<ID3D12DescriptorHeap> m_offscreenSrvHeap;
    ComPtr<ID3D12Resource> m_offscreenDepth;
    ComPtr<ID3D12DescriptorHeap> m_offscreenDsvHeap;
    ComPtr<ID3D12CommandAllocator> m_offscreenAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_offscreenList;
    uint32_t m_offscreenWidth = 0;
    uint32_t m_offscreenHeight = 0;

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

    // ── Mesh pipeline ──────────────────────────────────────────────────────
    ComPtr<ID3D12RootSignature> m_rootSignature;
    ComPtr<ID3D12PipelineState> m_meshPSO;
    GPUMesh m_meshes[MAX_MESHES];

    // ── Debug draw pipeline ────────────────────────────────────────────────
    // Line-list unit-cube wireframe; depth testing disabled so colliders always
    // show through scene geometry. Created once in Init alongside the mesh PSO.
    ComPtr<ID3D12RootSignature> m_debugRootSig;
    ComPtr<ID3D12PipelineState> m_debugPSO;       // depth off — always visible
    ComPtr<ID3D12PipelineState> m_debugPSODepth;  // depth test on, no depth write (DrawDebugLines only)
    ComPtr<ID3D12Resource>      m_debugVB;     // 8 float3 vertices (unit cube)
    ComPtr<ID3D12Resource>      m_debugIB;     // 24 uint16 indices (12 edges)
    D3D12_VERTEX_BUFFER_VIEW    m_debugVBV = {};
    D3D12_INDEX_BUFFER_VIEW     m_debugIBV = {};

    // Dynamic world-space line vertices for DrawDebugLines. One persistently
    // mapped UPLOAD buffer per frame in flight; the slot for m_frameIndex is
    // safe to overwrite once EndFrame has waited on that frame's fence.
    ComPtr<ID3D12Resource> m_debugLineBuffers[FRAME_COUNT];
    vec3*                  m_debugLineMapped[FRAME_COUNT] = {};
    uint32_t               m_debugLineUsed = 0; // points written this frame

    // ── Upload resources (dedicated — never shared with frame rendering) ────
    ComPtr<ID3D12CommandAllocator>    m_uploadAllocator;
    ComPtr<ID3D12GraphicsCommandList> m_uploadList;

    // ── Texture pool ────────────────────────────────────────────────────────
    // Descriptor heap for all texture SRVs. Slot 0 is always the white fallback.
    ComPtr<ID3D12DescriptorHeap> m_srvHeap;
    uint32_t                     m_srvDescriptorSize = 0;
    GPUTexture                   m_textures[MAX_TEXTURES];
    TextureHandle                m_whiteTexture = INVALID_TEXTURE;

    // Camera matrices set via SetCamera() — used by DrawMesh
    mat4 m_viewMatrix = {};
    mat4 m_projMatrix = {};

    // ── State ──────────────────────────────────────────────────────────────
    uint32_t m_rtvDescriptorSize = 0;
    uint32_t m_frameIndex = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    HWND m_hwnd = nullptr;

    // True between BeginFrame and EndFrame. Used to assert that UploadMesh /
    // UploadTexture are not called mid-frame, which would produce undefined
    // GPU ordering between the upload and frame command lists.
    bool m_frameInFlight = false;

    // ── Private helpers ────────────────────────────────────────────────────
    bool CreateDevice();
    bool CreateCommandQueue();
    bool CreateSwapChain();
    bool CreateRTVHeap();
    bool CreateCommandAllocatorAndList();
    bool CreateFence();
    bool CreateOffscreenTarget(uint32_t width, uint32_t height);
    bool CreateTimestampQueryHeap();
    bool CreateMeshPipeline();
    bool CreateDebugPipeline();
    bool CreateTextureHeap();
    bool CreateWhiteTexture();
    void WaitForGPU();

    // Upload data to a committed DEFAULT heap resource via a temporary UPLOAD heap.
    // Returns the GPU resource; the upload heap is released after the copy.
    ComPtr<ID3D12Resource> UploadToGPU(const void* data, uint64_t byteSize, D3D12_RESOURCE_STATES finalState);

    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE CurrentRTV() const;

    static void TransitionBarrier(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                                  D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);

    bool CreatePerFrameAllocators(ComPtr<ID3D12CommandAllocator> outAllocators[FRAME_COUNT],
                                  ComPtr<ID3D12GraphicsCommandList>& outList, const char* debugName) const;
};