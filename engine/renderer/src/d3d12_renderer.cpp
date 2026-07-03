#include "i_renderer.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

// ── Constants ──────────────────────────────────────────────────────────────
static constexpr uint32_t FRAME_COUNT = 2; // double buffering

// ── D3D12Renderer ──────────────────────────────────────────────────────────
class D3D12Renderer : public IRenderer {
public:
    bool Init(void* windowHandle, uint32_t width, uint32_t height) override;

    void BeginFrame() override;

    void Clear(float r, float g, float b) override;

    void EndFrame() override;

    void Resize(uint32_t width, uint32_t height) override;

    void Shutdown() override;

private:
    // Core D3D12 objects
    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_commandQueue;
    ComPtr<IDXGISwapChain3> m_swapChain;
    ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    ComPtr<ID3D12CommandAllocator> m_commandAllocator;
    ComPtr<ID3D12GraphicsCommandList> m_commandList;

    // One RTV per frame buffer
    ComPtr<ID3D12Resource> m_renderTargets[FRAME_COUNT];

    // Synchronization
    ComPtr<ID3D12Fence> m_fence;
    HANDLE m_fenceEvent = nullptr;
    uint64_t m_fenceValue = 0;

    // State
    uint32_t m_rtvDescriptorSize = 0;
    uint32_t m_frameIndex = 0;
    uint32_t m_width = 0;
    uint32_t m_height = 0;
    HWND m_hwnd = nullptr;

    // Helpers
    bool CreateDevice();

    bool CreateCommandQueue();

    bool CreateSwapChain();

    bool CreateRTVHeap();

    bool CreateCommandAllocatorAndList();

    bool CreateFence();

    void WaitForGPU();

    [[nodiscard]] D3D12_CPU_DESCRIPTOR_HANDLE CurrentRTV() const;
};

bool D3D12Renderer::Init(void* windowHandle, uint32_t width, uint32_t height) {
    m_hwnd = reinterpret_cast<HWND>(windowHandle);
    m_width = width;
    m_height = height;

    if (!CreateDevice()) return false;
    if (!CreateCommandQueue()) return false;
    if (!CreateSwapChain()) return false;
    if (!CreateRTVHeap()) return false;
    if (!CreateCommandAllocatorAndList()) return false;
    if (!CreateFence()) return false;

    return true;
}

bool D3D12Renderer::CreateDevice() {
#ifdef _DEBUG
    // Enable the D3D12 debug layer in Debug builds - catches API misuse early
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
#endif

    // Create the DXGI factory — used to enumerate adapters and create the swap chain
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) return false;

    // Try to get the highest-performance adapter (discrete GPU over integrated)
    ComPtr<IDXGIAdapter1> adapter;
    factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));

    // Create the D3D12 device — this represents the GPU
    if (FAILED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device)))) return false;

    return true;
}

bool D3D12Renderer::CreateCommandQueue() {
    D3D12_COMMAND_QUEUE_DESC desc = {};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT; // supports all command types
    desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;

    return SUCCEEDED(m_device->CreateCommandQueue(&desc, IID_PPV_ARGS(&m_commandQueue)));
}

bool D3D12Renderer::CreateSwapChain() {
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) return false;

    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.BufferCount = FRAME_COUNT;
    desc.Width = m_width;
    desc.Height = m_height;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // standard 8-bit RGBA
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; // modern flip model
    desc.SampleDesc = {1, 0}; // no MSAA

    ComPtr<IDXGISwapChain1> swap_chain;
    if (FAILED(factory->CreateSwapChainForHwnd(
        m_commandQueue.Get(), m_hwnd, &desc, nullptr, nullptr, &swap_chain))) return false;

    // Upgrade to SwapChain3 so we can call GetCurrentBackBufferIndex()
    if (FAILED(swap_chain.As(&m_swapChain))) return false;

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
    return true;
}

bool D3D12Renderer::CreateRTVHeap() {
    // A descriptor heap is a block of memory that holds descriptors (views).
    // We need one RTV descriptor per swap chain buffer.
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    desc.NumDescriptors = FRAME_COUNT;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    if (FAILED(m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_rtvHeap)))) return false;

    // Store descriptor size — varies by GPU, needed to offset into the heap
    m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    // Create an RTV for each back buffer
    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i])))) return false;

        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, handle);
        handle.ptr += m_rtvDescriptorSize;
    }

    return true;
}

bool D3D12Renderer::CreateCommandAllocatorAndList() {
    // Command allocator owns the backing memory for recorded commands
    if (FAILED(m_device->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_commandAllocator)))) return false;

    // Command list records the actual commands — starts in closed state after Reset
    if (FAILED(m_device->CreateCommandList(
        0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_commandAllocator.Get(), nullptr, IID_PPV_ARGS(&m_commandList))))
        return false;

    // Close immediately — BeginFrame will reset and reopen it
    m_commandList->Close();
    return true;
}

bool D3D12Renderer::CreateFence() {
    if (FAILED(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) return false;

    m_fenceValue = 1;
    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return m_fenceEvent != nullptr;
}

void D3D12Renderer::WaitForGPU() {
    // Signal the fence with the current value from the CPU side
    const uint64_t value = m_fenceValue;
    m_commandQueue->Signal(m_fence.Get(), value);
    ++m_fenceValue;

    // If the GPU hasn't reached this fence value yet, wait
    if (m_fence->GetCompletedValue() < value) {
        m_fence->SetEventOnCompletion(value, m_fenceEvent);
        WaitForSingleObject(m_fenceEvent, INFINITE);
    }

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::CurrentRTV() const {
    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(m_frameIndex) * m_rtvDescriptorSize;
    return handle;
}

void D3D12Renderer::BeginFrame() {
    // Reset the allocator — reclaims memory from previously recorded commands
    m_commandAllocator->Reset();

    // Reset the command list — ready to record new commands
    m_commandList->Reset(m_commandAllocator.Get(), nullptr);

    // Transition the current back buffer from PRESENT → RENDER_TARGET
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_renderTargets[m_frameIndex].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_commandList->ResourceBarrier(1, &barrier);

    // Bind the RTV so the GPU knows where to write
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = CurrentRTV();
    m_commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
}

void D3D12Renderer::Clear(float r, float g, float b) {
    const float colour[4] = {r, g, b, 1.0f};
    m_commandList->ClearRenderTargetView(CurrentRTV(), colour, 0, nullptr);
}

void D3D12Renderer::EndFrame() {
    // Transition back buffer from RENDER_TARGET → PRESENT
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = m_renderTargets[m_frameIndex].Get();
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    m_commandList->ResourceBarrier(1, &barrier);

    // Close the command list — no more recording
    m_commandList->Close();

    // Submit to the command queue for GPU execution
    ID3D12CommandList* lists[] = {m_commandList.Get()};
    m_commandQueue->ExecuteCommandLists(1, lists);

    // Present the frame — vsync on (1), no flags (0)
    m_swapChain->Present(1, 0);

    // Wait for the GPU to finish before we reuse the command allocator
    WaitForGPU();
}

void D3D12Renderer::Resize(uint32_t width, uint32_t height) {
    if (width == m_width && height == m_height) return;

    WaitForGPU();

    // Release the render targets before resizing
    for (auto& rt: m_renderTargets) rt.Reset();

    m_swapChain->ResizeBuffers(FRAME_COUNT, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, 0);

    m_width = width;
    m_height = height;

    // Recreate the RTVs for the new buffers
    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i]));
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, handle);
        handle.ptr += m_rtvDescriptorSize;
    }

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
}

void D3D12Renderer::Shutdown() {
    if (!m_commandQueue) return;

    WaitForGPU();

    if (m_fenceEvent) {
        CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }

    // ComPtr releases all D3D12 objects automatically when they go out of scope
}

extern "C" __declspec(dllexport) IRenderer* CreateRenderer() { return new D3D12Renderer(); }

extern "C" __declspec(dllexport) void DestroyRenderer(const IRenderer* renderer) { delete renderer; }
