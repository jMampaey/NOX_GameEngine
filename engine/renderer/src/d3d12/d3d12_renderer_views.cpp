#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include <cstdio>
#include <cstring>

// ── d3d12_renderer_views.cpp ───────────────────────────────────────────────
// Offscreen views: creating, resizing and destroying their targets,
// BeginView / EndView, PresentView and handing their SRVs to the editor.

using namespace nox::render::d3d12;

ViewHandle D3D12Renderer::CreateView(uint32_t width, uint32_t height) {
    if (m_frameInFlight) {
        printf("Renderer: CreateView called between BeginFrame and EndFrame - ignored\n");
        return INVALID_VIEW;
    }
    if (width == 0) width = 1;
    if (height == 0) height = 1;

    for (ViewHandle handle = 0; handle < MAX_VIEWS; ++handle) {
        RenderView& view = m_views[handle];
        if (view.alive) continue;

        char name[32];
        snprintf(name, sizeof(name), "view %u", handle);
        if (!CreatePerFrameAllocators(view.allocators, view.list, name) || !CreateViewTargets(view, width, height)) {
            printf("Renderer: CreateView %ux%u failed\n", width, height);
            view = {};
            return INVALID_VIEW;
        }
        view.alive = true;
        return handle;
    }

    printf("Renderer: CreateView failed - all %u views in use\n", MAX_VIEWS);
    return INVALID_VIEW;
}

void D3D12Renderer::DestroyView(const ViewHandle view) {
    if (!IsLiveView(view) || view == DEFAULT_VIEW) return;
    if (m_frameInFlight) {
        printf("Renderer: DestroyView called between BeginFrame and EndFrame - ignored\n");
        return;
    }
    WaitForGPU(); // its list may still be executing
    m_views[view] = {};
}

bool D3D12Renderer::ViewNeedsResize(const ViewHandle view, uint32_t width, uint32_t height) const {
    if (!IsLiveView(view)) return false;
    if (width == 0) width = 1;
    if (height == 0) height = 1;
    const RenderView& v = m_views[view];
    return !v.target || v.width != width || v.height != height;
}

bool D3D12Renderer::ResizeView(const ViewHandle view, uint32_t width, uint32_t height) {
    if (!IsLiveView(view)) return false;
    if (!ViewNeedsResize(view, width, height)) return true;
    if (m_frameInFlight) {
        printf("Renderer: ResizeView called between BeginFrame and EndFrame - ignored\n");
        return false;
    }
    if (width == 0) width = 1;
    if (height == 0) height = 1;

    WaitForGPU(); // the old target may still be sampled by an in-flight frame
    RenderView& v = m_views[view];
    v.target.Reset();
    v.rtvHeap.Reset();
    v.srvHeap.Reset();
    v.hdr.Reset();
    v.hdrRtvHeap.Reset();
    v.depth.Reset();
    v.dsvHeap.Reset();
    v.mask.Reset();
    v.maskRtvHeap.Reset();
    return CreateViewTargets(v, width, height);
}

void D3D12Renderer::BeginView(const ViewHandle view) {
    if (m_currentList) {
        printf("Renderer: BeginView(%u) while view %u is still open - call EndView first\n", view, m_currentView);
        return;
    }
    if (!IsLiveView(view) || !m_views[view].target) return;

    RenderView& v = m_views[view];

    // Its allocator is reset below: a second BeginView in the same frame would
    // reset it while the first recording is still waiting to execute
    if (v.lastBegunFrame == m_fenceValue) {
        printf("Renderer: BeginView(%u) called twice in one frame - ignored\n", view);
        return;
    }
    v.lastBegunFrame = m_fenceValue;

    v.allocators[m_frameIndex]->Reset();
    v.list->Reset(v.allocators[m_frameIndex].Get(), nullptr);

    // Both colour targets become render targets: the HDR one now, the display
    // one when TonemapCurrentView writes it (every pixel, so no clear needed)
    TransitionBarrier(v.list.Get(), v.target.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);
    TransitionBarrier(v.list.Get(), v.hdr.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);

    // The scene phase: meshes draw into the HDR target
    D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = v.hdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv    = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();

    v.list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
    v.list->ClearRenderTargetView(hdrRtv, kHdrClearColor, 0, nullptr);
    v.list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

    D3D12_VIEWPORT vp = {0, 0, (float) v.width, (float) v.height, 0, 1};
    D3D12_RECT scissor = {0, 0, (LONG) v.width, (LONG) v.height};
    v.list->RSSetViewports(1, &vp);
    v.list->RSSetScissorRects(1, &scissor);

    m_currentList = v.list.Get();
    m_currentView = view;
    m_viewTonemapped = false;
    m_viewMode       = ViewMode::Lit; // per view: SetViewMode follows if the view wants another
    m_culler.ResetView();             // no culling until this view's SetCamera
    m_meshQueue.Clear();              // this view's draws only
    m_currentPass    = nox::render::kPassMarkEnd;
    MarkPass(RenderPass::Shading); // the clears, and the whole scene phase without the prepass

    // Each view writes its own FrameConstants and builds its own shadow
    // cascades (its camera follows in SetCamera)
    m_frameConstantsAddress = 0;
    m_shadowCascadesDirty   = true;
}

void D3D12Renderer::EndView() {
    if (!m_currentList) return;
    RenderView& v = m_views[m_currentView];

    // A view without overlays still needs its scene in the display target
    TonemapCurrentView();
    MarkPass(nox::render::kPassMarkEnd); // before the close: the view's last timestamp

    TransitionBarrier(m_currentList, v.target.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_currentList->Close();

    // Inserted after the back buffer clear list, before ImGui
    if (m_pendingListCount < MAX_PENDING_LISTS) m_pendingListData[m_pendingListCount++] = m_currentList;
    else printf("Renderer: too many command lists this frame - view %u dropped\n", m_currentView);

    m_currentList = nullptr;
    m_currentView = INVALID_VIEW;
    m_viewTonemapped = false;
    m_frameConstantsAddress = 0;
}

void D3D12Renderer::CopyViewSRVTo(const ViewHandle view, void* outCpuHandle) const {
    if (!IsLiveView(view) || !m_views[view].srvHeap || !outCpuHandle) return;
    // The view's SRV heap is NOT shader-visible, so it is CPU-readable and valid as a copy source
    const auto src = m_views[view].srvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE dst;
    memcpy(&dst, outCpuHandle, sizeof(D3D12_CPU_DESCRIPTOR_HANDLE));
    m_device->CopyDescriptorsSimple(1, dst, src, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
}

void D3D12Renderer::PresentView(const ViewHandle view) {
    if (!m_frameInFlight) {
        printf("Renderer: PresentView called outside BeginFrame/EndFrame - ignored\n");
        return;
    }
    m_presentView = view;
}

void D3D12Renderer::GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle) const {
    if (!IsLiveView(DEFAULT_VIEW) || !m_views[DEFAULT_VIEW].srvHeap) return;
    auto cpu = m_views[DEFAULT_VIEW].srvHeap->GetCPUDescriptorHandleForHeapStart();
    auto gpu = m_views[DEFAULT_VIEW].srvHeap->GetGPUDescriptorHandleForHeapStart();
    memcpy(outCpuHandle, &cpu, sizeof(D3D12_CPU_DESCRIPTOR_HANDLE));
    memcpy(outGpuHandle, &gpu, sizeof(D3D12_GPU_DESCRIPTOR_HANDLE));
}

void D3D12Renderer::CopyOffscreenSRVTo(void* outCpuHandle) const { CopyViewSRVTo(DEFAULT_VIEW, outCpuHandle); }

bool D3D12Renderer::CreateViewTargets(RenderView& view, const uint32_t width, const uint32_t height) const {
    // ── Texture ────────────────────────────────────────────────────────────
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc = {1, 0};
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

    D3D12_CLEAR_VALUE clear_value = {};
    clear_value.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    clear_value.Color[0] = 0.1f;
    clear_value.Color[1] = 0.1f;
    clear_value.Color[2] = 0.15f;
    clear_value.Color[3] = 1.0f;

    D3D12_HEAP_PROPERTIES heap_props = {};
    heap_props.Type = D3D12_HEAP_TYPE_DEFAULT;

    HRESULT hr = m_device->CreateCommittedResource(&heap_props, D3D12_HEAP_FLAG_NONE, &desc,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear_value,
                                                   IID_PPV_ARGS(&view.target));

    if (FAILED(hr)) {
        printf("CreateViewTargets: CreateCommittedResource failed 0x%08lX for %ux%u\n", hr, width, height);
        // Reset dimensions so ResizeView's early-out doesn't block a future retry
        view.width  = 0;
        view.height = 0;
        return false;
    }

    // Only record the dimensions after the resource is confirmed alive
    view.width  = width;
    view.height = height;

    // ── RTV heap — for rendering into the texture ──────────────────────────
    D3D12_DESCRIPTOR_HEAP_DESC rtv_desc = {};
    rtv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtv_desc.NumDescriptors = 1;
    rtv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(m_device->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&view.rtvHeap)))) return false;

    m_device->CreateRenderTargetView(view.target.Get(), nullptr,
                                     view.rtvHeap->GetCPUDescriptorHandleForHeapStart());

    // ── SRV heap — CPU-readable staging heap, used as CopyDescriptorsSimple source.
    //    Must NOT be shader-visible: shader-visible heaps are CPU write-only,
    //    making them invalid as a copy source (error #654).
    //    The actual shader-visible descriptor lives in the shared srv_heap in main.cpp.
    D3D12_DESCRIPTOR_HEAP_DESC srv_desc = {};
    srv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srv_desc.NumDescriptors = 1;
    srv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE; // NOT shader-visible
    if (FAILED(m_device->CreateDescriptorHeap(&srv_desc, IID_PPV_ARGS(&view.srvHeap)))) return false;

    m_device->CreateShaderResourceView(view.target.Get(), nullptr,
                                       view.srvHeap->GetCPUDescriptorHandleForHeapStart());

    // ── HDR scene colour (same size) ───────────────────────────────────────
    // Starts in PIXEL_SHADER_RESOURCE like the display target: BeginView
    // moves both to RENDER_TARGET, the tonemap pass moves this one back
    D3D12_RESOURCE_DESC hdr_desc = desc;
    hdr_desc.Format = HDR_FORMAT;

    D3D12_CLEAR_VALUE hdr_clear = {};
    hdr_clear.Format = HDR_FORMAT;
    for (int c = 0; c < 4; ++c) hdr_clear.Color[c] = kHdrClearColor[c];

    hr = m_device->CreateCommittedResource(&heap_props, D3D12_HEAP_FLAG_NONE, &hdr_desc,
                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &hdr_clear,
                                           IID_PPV_ARGS(&view.hdr));
    if (FAILED(hr)) {
        printf("CreateViewTargets: HDR target creation failed 0x%08lX\n", hr);
        return false;
    }
    view.hdr->SetName(L"ViewHDR");

    D3D12_DESCRIPTOR_HEAP_DESC hdr_rtv_desc = {};
    hdr_rtv_desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hdr_rtv_desc.NumDescriptors = 1;
    if (FAILED(m_device->CreateDescriptorHeap(&hdr_rtv_desc, IID_PPV_ARGS(&view.hdrRtvHeap)))) return false;
    m_device->CreateRenderTargetView(view.hdr.Get(), nullptr, view.hdrRtvHeap->GetCPUDescriptorHandleForHeapStart());

    // ── Depth buffer ───────────────────────────────────────────────────────
    D3D12_RESOURCE_DESC depth_desc = {};
    depth_desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    depth_desc.Width = width;
    depth_desc.Height = height;
    depth_desc.DepthOrArraySize = 1;
    depth_desc.MipLevels = 1;
    depth_desc.Format = DXGI_FORMAT_D32_FLOAT;
    depth_desc.SampleDesc = {1, 0};
    depth_desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE depth_clear = {};
    depth_clear.Format = DXGI_FORMAT_D32_FLOAT;
    depth_clear.DepthStencil.Depth = 1.0f;

    hr = m_device->CreateCommittedResource(&heap_props, D3D12_HEAP_FLAG_NONE, &depth_desc,
                                           D3D12_RESOURCE_STATE_DEPTH_WRITE, &depth_clear,
                                           IID_PPV_ARGS(&view.depth));

    if (FAILED(hr)) {
        printf("CreateViewTargets: depth buffer creation failed 0x%08lX\n", hr);
        return false;
    }

    // DSV heap
    D3D12_DESCRIPTOR_HEAP_DESC dsv_desc = {};
    dsv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsv_desc.NumDescriptors = 1;
    dsv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(m_device->CreateDescriptorHeap(&dsv_desc, IID_PPV_ARGS(&view.dsvHeap)))) return false;

    D3D12_DEPTH_STENCIL_VIEW_DESC dsv_view = {};
    dsv_view.Format = DXGI_FORMAT_D32_FLOAT;
    dsv_view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    m_device->CreateDepthStencilView(view.depth.Get(), &dsv_view,
                                     view.dsvHeap->GetCPUDescriptorHandleForHeapStart());

    // ── Outline mask (R8G8, same size) ─────────────────────────────────────
    D3D12_RESOURCE_DESC mask_desc = desc;
    mask_desc.Format = DXGI_FORMAT_R8G8_UNORM;

    D3D12_CLEAR_VALUE mask_clear = {};
    mask_clear.Format = DXGI_FORMAT_R8G8_UNORM;

    hr = m_device->CreateCommittedResource(&heap_props, D3D12_HEAP_FLAG_NONE, &mask_desc,
                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &mask_clear,
                                           IID_PPV_ARGS(&view.mask));
    if (FAILED(hr)) {
        printf("CreateViewTargets: outline mask creation failed 0x%08lX\n", hr);
        return false;
    }

    D3D12_DESCRIPTOR_HEAP_DESC mask_rtv_desc = {};
    mask_rtv_desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    mask_rtv_desc.NumDescriptors = 1;
    if (FAILED(m_device->CreateDescriptorHeap(&mask_rtv_desc, IID_PPV_ARGS(&view.maskRtvHeap)))) return false;
    m_device->CreateRenderTargetView(view.mask.Get(), nullptr, view.maskRtvHeap->GetCPUDescriptorHandleForHeapStart());

    // SRVs in the shader-visible texture heap, fixed slots per view: the
    // outline mask and the HDR scene colour
    if (m_srvHeap) {
        const auto viewIndex = static_cast<uint32_t>(&view - m_views);
        const D3D12_CPU_DESCRIPTOR_HANDLE heapStart = m_srvHeap->GetCPUDescriptorHandleForHeapStart();

        D3D12_CPU_DESCRIPTOR_HANDLE maskSrv = heapStart;
        maskSrv.ptr += static_cast<SIZE_T>(OUTLINE_MASK_SLOT_BASE + viewIndex) * m_srvDescriptorSize;
        m_device->CreateShaderResourceView(view.mask.Get(), nullptr, maskSrv);

        D3D12_CPU_DESCRIPTOR_HANDLE hdrSrv = heapStart;
        hdrSrv.ptr += static_cast<SIZE_T>(HDR_SRV_SLOT_BASE + viewIndex) * m_srvDescriptorSize;
        m_device->CreateShaderResourceView(view.hdr.Get(), nullptr, hdrSrv);
    } else {
        // Views are created after the texture heap (Init); without it the
        // tonemap pass would sample an empty descriptor
        printf("CreateViewTargets: no texture heap yet - view SRVs not created\n");
        return false;
    }

    return true;
}