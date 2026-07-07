#pragma once

#include "i_renderer.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <vector>

using Microsoft::WRL::ComPtr;

static constexpr uint32_t FRAME_COUNT = 2;

class D3D12Renderer : public IRenderer
{
public:
    bool Init(void* windowHandle, uint32_t width, uint32_t height) override;
    bool Init() override { return true; }
    void Shutdown() override;

    void BeginFrame()                                                    override;
    void Clear(float r, float g, float b)                               override;
    void BeginOffscreen()                                                override;
    void EndOffscreen()                                                  override;
    void SubmitCommandList(void* commandList)                            override;
    void EndFrame()                                                      override;

    void Resize(uint32_t width, uint32_t height)                        override;
    bool ResizeOffscreen(uint32_t width, uint32_t height)               override;

    [[nodiscard]] void* GetDevice()                               const  override;
    void GetCurrentRTV(void* outCpuHandle)                        const  override;
    void GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle)  const  override;
    void CopyOffscreenSRVTo(void* outCpuHandle)                   const  override;

private:
    // ── Core D3D12 objects ─────────────────────────────────────────────────
    ComPtr<ID3D12Device>              m_device;
    ComPtr<ID3D12CommandQueue>        m_commandQueue;
    ComPtr<IDXGISwapChain3>           m_swapChain;
    ComPtr<ID3D12DescriptorHeap>      m_rtvHeap;
    ComPtr<ID3D12CommandAllocator>    m_commandAllocator;
    ComPtr<ID3D12GraphicsCommandList> m_commandList;
    ComPtr<ID3D12CommandAllocator>    m_transitionAllocator;
    ComPtr<ID3D12GraphicsCommandList> m_transitionList;
    std::vector<ID3D12CommandList*>   m_pendingLists;

    // ── Swap chain back buffers ────────────────────────────────────────────
    ComPtr<ID3D12Resource> m_renderTargets[FRAME_COUNT];

    // ── Offscreen render target ────────────────────────────────────────────
    ComPtr<ID3D12Resource>            m_offscreenTarget;
    ComPtr<ID3D12DescriptorHeap>      m_offscreenRtvHeap;  // for rendering into the texture
    ComPtr<ID3D12DescriptorHeap>      m_offscreenSrvHeap;  // for CopyDescriptorsSimple (CPU-readable, not shader-visible)
    ComPtr<ID3D12CommandAllocator>    m_offscreenAllocator;
    ComPtr<ID3D12GraphicsCommandList> m_offscreenList;
    uint32_t                          m_offscreenWidth  = 0;
    uint32_t                          m_offscreenHeight = 0;

    // ── Synchronization ────────────────────────────────────────────────────
    ComPtr<ID3D12Fence> m_fence;
    HANDLE              m_fenceEvent = nullptr;
    uint64_t            m_fenceValue = 0;

    // ── State ──────────────────────────────────────────────────────────────
    uint32_t m_rtvDescriptorSize = 0;
    uint32_t m_frameIndex        = 0;
    uint32_t m_width             = 0;
    uint32_t m_height            = 0;
    HWND     m_hwnd              = nullptr;

    // ── Helpers ────────────────────────────────────────────────────────────
    bool CreateDevice();
    bool CreateCommandQueue();
    bool CreateSwapChain();
    bool CreateRTVHeap();
    bool CreateCommandAllocatorAndList();
    bool CreateFence();
    bool CreateOffscreenTarget(uint32_t width, uint32_t height);
    void WaitForGPU();

    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE CurrentRTV() const;
};