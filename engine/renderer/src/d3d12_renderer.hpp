#pragma once

#include "i_renderer.hpp"
#include "linear_allocator.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

static constexpr uint32_t FRAME_COUNT          = 2;
static constexpr uint32_t TIMESTAMPS_PER_FRAME = 2;
// Maximum command lists submitted in one frame.
// Currently 4 (main, offscreen, ImGui, transition/resolve).
// Sized to 16 for Phase 9 draw call headroom.
static constexpr uint32_t MAX_PENDING_LISTS    = 16;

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

    [[nodiscard]] void*     GetDevice()        const override;
    [[nodiscard]] uint32_t  GetFrameIndex()    const override { return m_frameIndex; }
    [[nodiscard]] float     GetLastGPUFrameTimeMs() const override { return m_lastGPUFrameTimeMs; }

    void GetCurrentRTV(void* outCpuHandle) const override;
    void GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle) const override;
    void CopyOffscreenSRVTo(void* outCpuHandle) const override;

private:
    // ── Core D3D12 objects ─────────────────────────────────────────────────
    ComPtr<ID3D12Device>              m_device;
    ComPtr<ID3D12CommandQueue>        m_commandQueue;
    ComPtr<IDXGISwapChain3>           m_swapChain;
    ComPtr<ID3D12DescriptorHeap>      m_rtvHeap;
    ComPtr<ID3D12CommandAllocator>    m_commandAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_commandList;
    ComPtr<ID3D12CommandAllocator>    m_transitionAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_transitionList;

    // Per-frame scratch allocator — reset at the top of BeginFrame.
    // Backs m_pendingListData so the pending list array costs zero heap
    // allocations per frame regardless of how many command lists are submitted.
    LinearAllocator   m_scratchAllocator{sizeof(ID3D12CommandList*) * MAX_PENDING_LISTS};
    ID3D12CommandList** m_pendingListData  = nullptr;
    uint32_t            m_pendingListCount = 0;

    // ── Swap chain back buffers ────────────────────────────────────────────
    ComPtr<ID3D12Resource> m_renderTargets[FRAME_COUNT];

    // ── Offscreen render target ────────────────────────────────────────────
    ComPtr<ID3D12Resource>            m_offscreenTarget;
    ComPtr<ID3D12DescriptorHeap>      m_offscreenRtvHeap;
    ComPtr<ID3D12DescriptorHeap>      m_offscreenSrvHeap;
    ComPtr<ID3D12CommandAllocator>    m_offscreenAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_offscreenList;
    uint32_t m_offscreenWidth  = 0;
    uint32_t m_offscreenHeight = 0;

    // ── Synchronization ────────────────────────────────────────────────────
    ComPtr<ID3D12Fence> m_fence;
    HANDLE   m_fenceEvent                    = nullptr;
    uint64_t m_fenceValue                    = 0;
    uint64_t m_frameFenceValues[FRAME_COUNT] = {};

    // ── GPU timestamp queries ──────────────────────────────────────────────
    // One query heap with TIMESTAMPS_PER_FRAME * FRAME_COUNT slots so each
    // frame in flight uses its own pair of begin/end timestamps.
    //
    // The readback buffer is persistently mapped (no CPU cache flush needed
    // for READBACK heaps). We read slot [prevFrame] at the start of BeginFrame
    // — by then the GPU has finished that frame and the fence has been signalled.
    ComPtr<ID3D12QueryHeap> m_timestampHeap;
    ComPtr<ID3D12Resource>  m_timestampReadback;
    uint64_t*               m_timestampData      = nullptr; // persistent map
    uint64_t                m_gpuTimestampFreq   = 0;       // ticks per second
    float                   m_lastGPUFrameTimeMs = 0.f;
    bool                    m_timestampsReady    = false;   // false for first frame

    // Dedicated allocator/list for the post-execute resolve — must never share
    // an allocator with work that was just submitted to the queue.
    ComPtr<ID3D12CommandAllocator>    m_resolveAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_resolveList;

    // ── State ──────────────────────────────────────────────────────────────
    uint32_t m_rtvDescriptorSize = 0;
    uint32_t m_frameIndex        = 0;
    uint32_t m_width             = 0;
    uint32_t m_height            = 0;
    HWND     m_hwnd              = nullptr;

    // ── Private helpers ────────────────────────────────────────────────────
    bool CreateDevice();
    bool CreateCommandQueue();
    bool CreateSwapChain();
    bool CreateRTVHeap();
    bool CreateCommandAllocatorAndList();
    bool CreateFence();
    bool CreateOffscreenTarget(uint32_t width, uint32_t height);
    bool CreateTimestampQueryHeap();
    void WaitForGPU();

    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE CurrentRTV() const;

    static void TransitionBarrier(
        ID3D12GraphicsCommandList* list,
        ID3D12Resource*            resource,
        D3D12_RESOURCE_STATES      before,
        D3D12_RESOURCE_STATES      after);

    bool CreatePerFrameAllocators(
        ComPtr<ID3D12CommandAllocator>     outAllocators[FRAME_COUNT],
        ComPtr<ID3D12GraphicsCommandList>& outList,
        const char*                        debugName);
};