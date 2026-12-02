#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include "math.hpp"

#include <cstdio>
#include <cstring>

// ── d3d12_renderer.cpp ─────────────────────────────────────────────────────
// Init / Shutdown, device and swap chain setup, the frame loop (BeginFrame,
// SubmitCommandList, EndFrame, Resize), GPU timing and the DLL exports. The
// rest of D3D12Renderer is split by feature: see the list in d3d12_renderer.hpp.

bool D3D12Renderer::Init(void* windowHandle, const uint32_t width, const uint32_t height) {
    m_hwnd = static_cast<HWND>(windowHandle);
    m_width = width;
    m_height = height;

    if (!CreateDevice()) {
        printf("Renderer: CreateDevice failed\n");
        return false;
    }
    if (!CreateCommandQueue()) {
        printf("Renderer: CreateCommandQueue failed\n");
        return false;
    }
    if (!CreateSwapChain()) {
        printf("Renderer: CreateSwapChain failed\n");
        return false;
    }
    if (!CreateRTVHeap()) {
        printf("Renderer: CreateRTVHeap failed\n");
        return false;
    }
    if (!CreateCommandAllocatorAndList()) {
        printf("Renderer: CreateCommandAllocatorAndList failed\n");
        return false;
    }
    if (!CreateFence()) {
        printf("Renderer: CreateFence failed\n");
        return false;
    }
    if (!CreateTimestampQueryHeap()) {
        // Non-fatal — GPU timing just won't be available
        printf("Renderer: timestamp queries unavailable\n");
    }
    if (!CreateConstantBuffers()) {
        printf("Renderer: CreateConstantBuffers failed\n");
        return false;
    }

    if (!CreateMeshPipeline()) {
        printf("Renderer: CreateMeshPipeline failed\n");
        return false;
    }
    // Non-fatal — without it every view draws in one pass, as before
    if (!CreateDepthPrepassPipelines()) printf("Renderer: depth prepass unavailable - single pass\n");
    // Fatal: without it no view would ever show its scene
    if (!CreateTonemapPipeline()) {
        printf("Renderer: CreateTonemapPipeline failed\n");
        return false;
    }
    if (!CreateDebugPipeline()) {
        printf("Renderer: CreateDebugPipeline failed\n");
        return false;
    }
    if (!CreateTextureHeap()) {
        printf("Renderer: CreateTextureHeap failed\n");
        return false;
    }
    if (!CreateWhiteTexture()) {
        printf("Renderer: CreateWhiteTexture failed\n");
        return false;
    }
    // HDR environment maps (step 3b): the BRDF LUT and the null cube. Not
    // fatal: without them every view keeps the hemisphere ambient
    if (!CreateEnvironmentResources())
        printf("Renderer: environment resources failed - image-based lighting off\n");
    if (!CreateSkyPipeline())
        printf("Renderer: sky pipeline failed - environment maps light the scene but aren't drawn behind it\n");
    if (!CreateOutlinePipeline()) {
        // Non-fatal — selection outlines just won't be drawn
        printf("Renderer: outline pipeline unavailable\n");
    }
    // Non-fatal — debug text just won't be drawn. The atlas after the
    // texture heap: its SRV has a fixed slot there
    if (!CreateDebugTextPipeline()) printf("Renderer: debug text pipeline unavailable\n");
    else BakeDebugTextAtlas(); // logs why if it fails

    // Non-fatal — editor billboards just won't be drawn (Scene view icons)
    if (!CreateBillboardPipeline()) printf("Renderer: billboard pipeline unavailable\n");

    // Non-fatal — without them there are no shadows. The map after the
    // texture heap: its SRV has a fixed slot there (a null SRV without one)
    if (!CreateShadowPipelines()) printf("Renderer: shadow pipelines unavailable - no shadows\n");
    UpdateShadowMap();
    WriteShadowMapSrv();

    // DEFAULT_VIEW — the legacy *Offscreen calls use it. After the texture
    // heap: each view puts its outline-mask SRV in it
    if (CreateView(width, height) != DEFAULT_VIEW) {
        printf("Renderer: creating the default view failed\n");
        return false;
    }

    // Default camera: identity view, identity proj — replaced by SetCamera each frame
    m_viewMatrix = Math::Identity();
    m_projMatrix = Math::Identity();

    printf("Init: default view %ux%u\n", m_views[DEFAULT_VIEW].width, m_views[DEFAULT_VIEW].height);

    return true;
}

void D3D12Renderer::BeginFrame() {
    // Shadow settings changed since the last frame: recreate (or free) the
    // shadow map now, before any list of this frame can reference it
    UpdateShadowMap();

    m_frameInFlight = true;
    // ── Read back GPU timestamps from the previous frame ───────────────────
    // By the time we reach BeginFrame the fence for m_frameIndex has already
    // been waited on (at the end of the previous EndFrame for this buffer slot),
    // so the GPU has finished writing the resolve results and they are safe to read.
    if (m_timestampsReady && m_timestampData && m_gpuTimestampFreq > 0) {
        const uint32_t base = m_frameIndex * TIMESTAMPS_PER_FRAME;
        const uint64_t begin = m_timestampData[base + 0];
        const uint64_t end = m_timestampData[base + 1];
        if (end > begin) {
            m_lastGPUFrameTimeMs = static_cast<float>(end - begin) / static_cast<float>(m_gpuTimestampFreq) * 1000.f;
        }

        // This slot's pass marks, from the same frame
        if (m_passMarkCount[m_frameIndex] > 0) {
            float passMs[kRenderPassCount] = {};
            nox::render::SumPassTimes(m_passMarks[m_frameIndex], &m_timestampData[base + FRAME_TIMESTAMPS],
                                      m_passMarkCount[m_frameIndex], m_gpuTimestampFreq, passMs);
            m_passTimings.Add(passMs, m_lastGPUFrameTimeMs);
        }
    }
    m_passMarkCount[m_frameIndex] = 0; // this frame records its own
    m_stampListsUsed              = 0;
    m_currentPass                 = nox::render::kPassMarkEnd;
    m_culler.BeginFrame(); // last frame's culling counts become GetCullingStats
    m_lastDrawCalls = m_drawCalls; // and its draw calls GetDrawCallCount
    m_drawCalls     = 0;

    // Reset per-frame scratch — all temporary allocations from last frame
    // are reclaimed in one go, with no individual frees needed.
    m_scratchAllocator.Reset();
    m_pendingListData = static_cast<ID3D12CommandList**>(m_scratchAllocator.Allocate(
        sizeof(ID3D12CommandList*) * MAX_PENDING_LISTS, alignof(ID3D12CommandList*)));
    m_pendingListCount = 0;

    // This frame's line and text buffers are free again (EndFrame waited on
    // their fence); the budgets are shared by every view drawn this frame
    m_debugLineUsed   = 0;
    m_debugTextGlyphs = 0;
    m_billboardsUsed  = 0;

    // Same for this frame's constant ring
    m_constantRings[m_frameIndex].Reset();
    m_constantOverflowWarned = false;
    m_frameConstantsAddress  = 0;
    m_lateMeshWarned         = false;

    m_commandAllocators[m_frameIndex]->Reset();
    m_commandList->Reset(m_commandAllocators[m_frameIndex].Get(), nullptr);

    // ── Timestamp begin ────────────────────────────────────────────────────
    // Recorded at the very start of the main command list so it brackets all
    // GPU work for this frame. The matching end stamp is in the transition list
    // at the tail of EndFrame(), after all other lists have been submitted.
    const uint32_t ts_base = m_frameIndex * TIMESTAMPS_PER_FRAME;
    if (m_timestampHeap) { m_commandList->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, ts_base + 0); }

    TransitionBarrier(m_commandList.Get(), m_renderTargets[m_frameIndex].Get(), D3D12_RESOURCE_STATE_PRESENT,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = CurrentRTV();
    m_commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

    m_pendingListData[m_pendingListCount++] = m_commandList.Get();
}

void D3D12Renderer::Clear(const float r, const float g, const float b) {
    const float colour[4] = {r, g, b, 1.0f};
    m_commandList->ClearRenderTargetView(CurrentRTV(), colour, 0, nullptr);

    // Back buffer list is done — close it so the offscreen list can follow
    m_commandList->Close();
}

void D3D12Renderer::SubmitCommandList(void* commandList) {
    if (!commandList || m_pendingListCount >= MAX_PENDING_LISTS) return;
    auto* list = static_cast<ID3D12CommandList*>(commandList);

    // Timed as Editor UI: a stamp list before and after it. Both marks or
    // neither, so an interval never runs into whatever comes next.
    const uint32_t marks = m_passMarkCount[m_frameIndex];
    const bool     timed = m_frameInFlight && m_timestampHeap && m_stampListsUsed + 2 <= kStampLists &&
                           m_pendingListCount + 3 <= MAX_PENDING_LISTS &&
                           nox::render::PassMarkFits(marks, static_cast<uint32_t>(RenderPass::EditorUI)) &&
                           nox::render::PassMarkFits(marks + 1, nox::render::kPassMarkEnd);
    if (!timed) {
        m_pendingListData[m_pendingListCount++] = list;
        return;
    }

    ID3D12CommandList* before = RecordStampList(static_cast<uint32_t>(RenderPass::EditorUI));
    ID3D12CommandList* after  = before ? RecordStampList(nox::render::kPassMarkEnd) : nullptr;
    if (before) m_pendingListData[m_pendingListCount++] = before;
    m_pendingListData[m_pendingListCount++] = list;
    if (after) m_pendingListData[m_pendingListCount++] = after;
}

ID3D12CommandList* D3D12Renderer::RecordStampList(const uint32_t mark) {
    if (m_stampListsUsed >= kStampLists) return nullptr;
    uint32_t& used = m_passMarkCount[m_frameIndex];
    if (used >= nox::render::kMaxPassMarks) return nullptr;

    const uint32_t i = m_stampListsUsed++;
    m_stampAllocators[i][m_frameIndex]->Reset(); // EndFrame waited on this slot's fence
    ID3D12GraphicsCommandList* list = m_stampLists[i].Get();
    list->Reset(m_stampAllocators[i][m_frameIndex].Get(), nullptr);

    const uint32_t query = m_frameIndex * TIMESTAMPS_PER_FRAME + FRAME_TIMESTAMPS + used;
    list->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, query);
    list->Close();
    m_passMarks[m_frameIndex][used++] = mark;
    return list;
}

void D3D12Renderer::EndFrame() {
    m_transitionAllocators[m_frameIndex]->Reset();
    m_transitionList->Reset(m_transitionAllocators[m_frameIndex].Get(), nullptr);

    // ── PresentView: the view's colour target over the back buffer ─────────
    // Recorded here, in the last list of the frame, so it runs after every
    // view has been drawn. Same format (R8G8B8A8_UNORM) and size, so it is one
    // CopyResource between two pairs of barriers.
    if (IsLiveView(m_presentView) && m_views[m_presentView].target) {
        RenderView& v = m_views[m_presentView];
        if (v.width == m_width && v.height == m_height) {
            ID3D12Resource* backBuffer = m_renderTargets[m_frameIndex].Get();
            TransitionBarrier(m_transitionList.Get(), backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET,
                              D3D12_RESOURCE_STATE_COPY_DEST);
            TransitionBarrier(m_transitionList.Get(), v.target.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
            m_transitionList->CopyResource(backBuffer, v.target.Get());
            TransitionBarrier(m_transitionList.Get(), v.target.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE,
                              D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            TransitionBarrier(m_transitionList.Get(), backBuffer, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_RENDER_TARGET);
            m_presentSizeWarned = false;
        } else if (!m_presentSizeWarned) {
            printf("Renderer: PresentView skipped - view %u is %ux%u, the window %ux%u (ResizeView it)\n",
                   m_presentView, v.width, v.height, m_width, m_height);
            m_presentSizeWarned = true;
        }
    }
    m_presentView = INVALID_VIEW;

    TransitionBarrier(m_transitionList.Get(), m_renderTargets[m_frameIndex].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PRESENT);

    // ── Timestamp end + resolve ────────────────────────────────────────────
    // The begin stamp was recorded at the start of BeginFrame(). The end stamp
    // goes here — at the tail of the transition list, after the RT→PRESENT
    // barrier, so it brackets everything submitted this frame. Resolve lives
    // in the same list so we need only one ExecuteCommandLists call and can
    // remove the old dedicated resolve list entirely.
    const uint32_t ts_base = m_frameIndex * TIMESTAMPS_PER_FRAME;
    if (m_timestampHeap && m_timestampReadback) {
        m_transitionList->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, ts_base + 1);
        // Only the queries this frame wrote: the frame's two and its pass marks
        m_transitionList->ResolveQueryData(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, ts_base,
                                           FRAME_TIMESTAMPS + m_passMarkCount[m_frameIndex],
                                           m_timestampReadback.Get(), ts_base * sizeof(uint64_t));
        m_timestampsReady = true;
    }

    m_transitionList->Close();
    m_pendingListData[m_pendingListCount++] = m_transitionList.Get();

    m_commandQueue->ExecuteCommandLists(m_pendingListCount, m_pendingListData);

    HRESULT device_hr = m_device->GetDeviceRemovedReason();
    if (FAILED(device_hr)) printf("DEVICE REMOVED after ExecuteCommandLists: 0x%08lX\n", device_hr);

    HRESULT present_hr = m_swapChain->Present(1, 0);
    if (FAILED(present_hr)) printf("Present FAILED: 0x%08lX\n", present_hr);

    // Signal the fence for this frame and record which value belongs to this buffer
    m_frameFenceValues[m_frameIndex] = m_fenceValue;
    m_commandQueue->Signal(m_fence.Get(), m_fenceValue);
    ++m_fenceValue;

    // Advance to the next back buffer
    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();

    // Wait only if the GPU hasn't finished with this buffer's previous frame yet.
    // After this wait, everything indexed by m_frameIndex (constant ring, debug
    // line and text buffers, allocators) is free for the next BeginFrame.
    const uint64_t required = m_frameFenceValues[m_frameIndex];
    if (m_fence->GetCompletedValue() < required) {
        m_fence->SetEventOnCompletion(required, m_fenceEvent);
        WaitForSingleObject(m_fenceEvent, INFINITE);
    }

    m_frameInFlight = false;
    FlushDeferredDestroys();
}

void D3D12Renderer::FlushDeferredDestroys() {
    if (m_deferredMeshDestroys.empty() && m_deferredTextureDestroys.empty() && m_deferredEnvironmentDestroys.empty())
        return;

    WaitForGPU(); // the frame that may still reference them has to finish first
    for (const MeshHandle mesh : m_deferredMeshDestroys) m_meshes[mesh] = {};
    for (const TextureHandle texture : m_deferredTextureDestroys) m_textures[texture] = {};
    for (const EnvironmentHandle environment : m_deferredEnvironmentDestroys) m_environments[environment] = {};
    m_deferredMeshDestroys.clear();
    m_deferredTextureDestroys.clear();
    m_deferredEnvironmentDestroys.clear();
}

void D3D12Renderer::Resize(const uint32_t width, const uint32_t height) {
    if (width == m_width && height == m_height) return;
    if (m_frameInFlight) {
        printf("Renderer: Resize called between BeginFrame and EndFrame - ignored\n");
        return;
    }

    // Full flush needed here — we're about to release all render target resources
    WaitForGPU();

    for (auto& rt: m_renderTargets) rt.Reset();

    HRESULT hr = m_swapChain->ResizeBuffers(FRAME_COUNT, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, 0);
    if (FAILED(hr)) {
        printf("Renderer: ResizeBuffers failed 0x%08lX\n", hr);
        return;
    }

    m_width = width;
    m_height = height;

    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        hr = m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i]));
        if (FAILED(hr)) {
            printf("Renderer: GetBuffer(%u) failed 0x%08lX\n", i, hr);
            return;
        }
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, handle);
        handle.ptr += m_rtvDescriptorSize;
    }

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();

    // Reset per-frame fence values — after a resize the buffers are new,
    // so there's no prior GPU work to wait for on either slot
    for (uint64_t& v: m_frameFenceValues) v = 0;
}

void* D3D12Renderer::GetDevice() const { return m_device.Get(); }

void D3D12Renderer::GetCurrentRTV(void* outCpuHandle) const {
    const auto handle = CurrentRTV();
    memcpy(outCpuHandle, &handle, sizeof(D3D12_CPU_DESCRIPTOR_HANDLE));
}

void D3D12Renderer::Shutdown() {
    if (!m_commandQueue) return;
    m_frameInFlight = false;
    FlushDeferredDestroys(); // destroys requested during the last frame

    WaitForGPU();

    // Every object created from the device must be released here, before the
    // device itself: anything left holds a reference that keeps the device —
    // and the event / thread handles the runtime and debug layer own for it —
    // alive past Shutdown. (Phase 22: the EngineHost soak found 2 handles kept
    // per Init/Shutdown; the debug pipeline, line buffers, upload list, texture
    // pool and texture heap were never released here.)

#ifdef _DEBUG
    // Kept until the very end to report what is still alive (Debug console)
    ComPtr<ID3D12DebugDevice> debugDevice;
    m_device.As(&debugDevice);
#endif

    // Unmap the persistently mapped buffers before releasing them
    if (m_timestampReadback && m_timestampData) {
        m_timestampReadback->Unmap(0, nullptr);
        m_timestampData = nullptr;
    }
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (m_debugLineBuffers[i] && m_debugLineMapped[i]) m_debugLineBuffers[i]->Unmap(0, nullptr);
        m_debugLineMapped[i] = nullptr;
        m_debugLineBuffers[i].Reset();

        if (m_debugTextBuffers[i] && m_debugTextMapped[i]) m_debugTextBuffers[i]->Unmap(0, nullptr);
        m_debugTextMapped[i] = nullptr;
        m_debugTextBuffers[i].Reset();

        m_constantRings[i].Detach();
        if (m_constantBuffers[i] && m_constantMapped[i]) m_constantBuffers[i]->Unmap(0, nullptr);
        m_constantMapped[i] = nullptr;
        m_constantBuffers[i].Reset();
    }
    m_frameConstantsAddress = 0;

    // Billboard pipeline and its mapped instance buffers (d3d12_renderer_billboards.cpp)
    ReleaseBillboardPipeline();

    // Meshes and textures (the white fallback and the font atlas included),
    // then the texture heap
    for (auto& mesh: m_meshes) mesh = {};
    for (auto& texture: m_textures) texture = {};
    m_whiteTexture      = INVALID_TEXTURE;
    m_flatNormalTexture = INVALID_TEXTURE;
    m_debugTextAtlas.Reset();
    m_debugFont = {};
    for (auto& environment: m_environments) environment = {};
    m_brdfLut.Reset();
    m_srvHeap.Reset();

    // Shadow map and its pipelines (d3d12_renderer_shadows.cpp)
    m_shadowMap.Reset();
    m_shadowDsvHeap.Reset();
    m_shadowMapResolution = 0;
    m_shadowMapSlices     = 0;
    m_shadowOpaquePSO.Reset();
    m_shadowMaskedPSO.Reset();
    m_shadowCascades      = {};
    m_shadowCascadesDirty = true;

    // Pipelines
    m_debugTextPSODepth.Reset();
    m_debugTextPSO.Reset();
    m_debugTextRootSig.Reset();
    m_skyPSO.Reset();
    m_skyRootSig.Reset();
    m_tonemapPSO.Reset();
    m_tonemapRootSig.Reset();
    m_outlineEdgePSO.Reset();
    m_outlineEdgeRootSig.Reset();
    m_outlineMaskCoveredPSO.Reset();
    m_outlineMaskVisiblePSO.Reset();
    m_debugPSODepth.Reset();
    m_debugPSO.Reset();
    m_debugRootSig.Reset();
    m_depthOpaquePSO.Reset();
    m_depthMaskedPSO.Reset();
    m_meshEqualPSO.Reset();
    m_meshVS.Reset();
    m_meshPSO.Reset();
    m_meshMaskedPSO.Reset();
    m_rootSignature.Reset();

    // Timestamp queries
    m_timestampReadback.Reset();
    m_timestampHeap.Reset();

    // Every view (targets, descriptors, command lists)
    m_meshQueue.Clear();
    m_currentList = nullptr;
    m_currentView = INVALID_VIEW;
    m_presentView = INVALID_VIEW;
    for (auto& view: m_views) view = {};

    // Command lists and allocators
    m_uploadList.Reset();
    m_uploadAllocator.Reset();
    m_transitionList.Reset();
    for (auto& a: m_transitionAllocators) a.Reset();
    for (auto& list: m_stampLists) list.Reset();
    for (auto& perFrame: m_stampAllocators)
        for (auto& a: perFrame) a.Reset();
    m_commandList.Reset();
    for (auto& a: m_commandAllocators) a.Reset();
    for (auto& rt: m_renderTargets) rt.Reset();

    // Core objects last
    m_rtvHeap.Reset();
    m_fence.Reset();

    if (m_fenceEvent) {
        CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }

    m_swapChain.Reset();
    m_commandQueue.Reset();
    m_device.Reset();

#ifdef _DEBUG
    // Only the debug device itself should still hold the device now. Anything
    // else listed (CLion Debug console, not the Run tab) was not released.
    if (debugDevice) debugDevice->ReportLiveDeviceObjects(D3D12_RLDO_SUMMARY | D3D12_RLDO_IGNORE_INTERNAL);
#endif
}

// ── Device setup ───────────────────────────────────────────────────────────

bool D3D12Renderer::CreateDevice() {
#ifdef _DEBUG
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
#endif

    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) return false;

    ComPtr<IDXGIAdapter1> adapter;
    factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));

    if (FAILED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device)))) return false;

    return true;
}

bool D3D12Renderer::CreateCommandQueue() {
    D3D12_COMMAND_QUEUE_DESC desc = {};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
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
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.SampleDesc = {1, 0};

    ComPtr<IDXGISwapChain1> swap_chain;
    if (FAILED(factory->CreateSwapChainForHwnd(
        m_commandQueue.Get(), m_hwnd, &desc, nullptr, nullptr, &swap_chain))) return false;

    if (FAILED(swap_chain.As(&m_swapChain))) return false;

    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
    return true;
}

bool D3D12Renderer::CreateRTVHeap() {
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    desc.NumDescriptors = FRAME_COUNT;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    if (FAILED(m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_rtvHeap)))) return false;

    m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i])))) return false;
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, handle);
        handle.ptr += m_rtvDescriptorSize;
    }

    return true;
}

bool D3D12Renderer::CreateCommandAllocatorAndList() {
    if (!CreatePerFrameAllocators(m_commandAllocators, m_commandList, "main")) return false;
    if (!CreatePerFrameAllocators(m_transitionAllocators, m_transitionList, "transition")) return false;
    for (uint32_t i = 0; i < kStampLists; ++i)
        if (!CreatePerFrameAllocators(m_stampAllocators[i], m_stampLists[i], "timestamp")) return false;

    // ── Dedicated upload allocator ─────────────────────────────────────────
    if (FAILED(m_device->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_uploadAllocator)))) return false;
    if (FAILED(m_device->CreateCommandList(
        0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_uploadAllocator.Get(), nullptr,
        IID_PPV_ARGS(&m_uploadList)))) return false;
    m_uploadList->Close();

    return true;
}

bool D3D12Renderer::CreateFence() {
    if (FAILED(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)))) return false;

    m_fenceValue = 1;
    for (uint64_t& v: m_frameFenceValues) v = 0;

    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return m_fenceEvent != nullptr;
}

void D3D12Renderer::WaitForGPU() {
    // Hard full flush — used on resize/shutdown only, not per-frame
    const uint64_t value = m_fenceValue;
    m_commandQueue->Signal(m_fence.Get(), value);
    ++m_fenceValue;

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

void D3D12Renderer::TransitionBarrier(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                                      D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    list->ResourceBarrier(1, &barrier);
}

bool D3D12Renderer::CreatePerFrameAllocators(ComPtr<ID3D12CommandAllocator> outAllocators[FRAME_COUNT],
                                             ComPtr<ID3D12GraphicsCommandList>& outList, const char* debugName) const {
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&outAllocators[i])))) {
            printf("Renderer: failed to create %s allocator %u\n", debugName, i);
            return false;
        }
    }

    if (FAILED(m_device->CreateCommandList(
        0, D3D12_COMMAND_LIST_TYPE_DIRECT, outAllocators[0].Get(), nullptr, IID_PPV_ARGS(&outList)))) {
        printf("Renderer: failed to create %s command list\n", debugName);
        return false;
    }

    outList->Close();
    return true;
}

// ── GPU timing ─────────────────────────────────────────────────────────────

bool D3D12Renderer::CreateTimestampQueryHeap() {
    // ── Query heap ─────────────────────────────────────────────────────────
    D3D12_QUERY_HEAP_DESC heap_desc = {};
    heap_desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    heap_desc.Count = TIMESTAMPS_PER_FRAME * FRAME_COUNT;

    if (FAILED(m_device->CreateQueryHeap(&heap_desc, IID_PPV_ARGS(&m_timestampHeap)))) {
        printf("Renderer: CreateQueryHeap failed\n");
        return false;
    }

    // ── Readback buffer ────────────────────────────────────────────────────
    // One uint64_t per timestamp slot, persistently mapped.
    const uint64_t buffer_size = sizeof(uint64_t) * TIMESTAMPS_PER_FRAME * FRAME_COUNT;

    D3D12_HEAP_PROPERTIES heap_props = {};
    heap_props.Type = D3D12_HEAP_TYPE_READBACK;

    D3D12_RESOURCE_DESC res_desc = {};
    res_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    res_desc.Width = buffer_size;
    res_desc.Height = 1;
    res_desc.DepthOrArraySize = 1;
    res_desc.MipLevels = 1;
    res_desc.SampleDesc = {1, 0};
    res_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(m_device->CreateCommittedResource(
        &heap_props, D3D12_HEAP_FLAG_NONE, &res_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&
            m_timestampReadback)))) {
        printf("Renderer: timestamp readback buffer creation failed\n");
        return false;
    }

    // Persistent map — READBACK heaps are always CPU-readable, no range needed
    D3D12_RANGE read_range = {0, buffer_size};
    if (FAILED(m_timestampReadback->Map(0, &read_range, reinterpret_cast<void**>(&m_timestampData)))) {
        printf("Renderer: timestamp readback map failed\n");
        return false;
    }

    // ── GPU timestamp frequency ────────────────────────────────────────────
    if (FAILED(m_commandQueue->GetTimestampFrequency(&m_gpuTimestampFreq))) {
        printf("Renderer: GetTimestampFrequency failed\n");
        return false;
    }

    printf("Renderer: GPU timestamp frequency = %llu Hz\n", m_gpuTimestampFreq);
    return true;
}

void D3D12Renderer::MarkPass(const uint32_t pass) {
    if (!m_currentList || !m_timestampHeap || pass == m_currentPass) return;
    uint32_t& used = m_passMarkCount[m_frameIndex];
    // Full: this view keeps timing into its current pass (the end mark always fits)
    if (!nox::render::PassMarkFits(used, pass)) return;

    const uint32_t query = m_frameIndex * TIMESTAMPS_PER_FRAME + FRAME_TIMESTAMPS + used;
    m_currentList->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, query);
    m_passMarks[m_frameIndex][used++] = pass;
    m_currentPass                     = pass;
}

bool D3D12Renderer::GetPassTimings(PassTimings* out) const {
    if (!out) return false;
    *out = m_passTimings.Average();
    return out->frames > 0;
}

// ── DLL exports ────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IRenderer* CreateRenderer() { return new D3D12Renderer(); }
extern "C" __declspec(dllexport) void DestroyRenderer(const IRenderer* renderer) { delete renderer; }