#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include "color_math.hpp"

#include <cstdio>

// ── d3d12_renderer_tonemap.cpp ─────────────────────────────────────────────
// The end of a view's scene phase: the queued meshes are recorded, the HDR
// target is tonemapped into the display target, and the overlays draw on
// top of that.

using namespace nox::render::d3d12;

bool D3D12Renderer::CreateTonemapPipeline() {
    // Slot 0: 4 root constants — exposure scale + pad (b0), pixel
    // Slot 1: descriptor table — the view's HDR SRV (t0), pixel
    // No sampler: the pass Loads exact pixels (HDR target and view are the same size)
    D3D12_DESCRIPTOR_RANGE range = {};
    range.RangeType          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors     = 1;
    range.BaseShaderRegister = 0;

    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.Num32BitValues = 4;
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = &range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters = 2;
    rs.pParameters   = params;

    ComPtr<ID3DBlob> rs_blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &err))) {
        if (err) printf("Renderer: tonemap RS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_tonemapRootSig))))
        return false;

    // From file, like the mesh shader: it shares color_common.hlsl with it
    ComPtr<ID3DBlob> vs, ps;
    if (FAILED(CompileShaderFile(L"tonemap.hlsl", "VSTonemap", "vs_5_0", &vs, &err))) {
        if (err) printf("Renderer: tonemap VS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        else printf("Renderer: %ls not found\n", PathNextToRenderer(L"tonemap.hlsl").c_str());
        return false;
    }
    if (FAILED(CompileShaderFile(L"tonemap.hlsl", "PSTonemap", "ps_5_0", &ps, &err))) {
        if (err) printf("Renderer: tonemap PS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature        = m_tonemapRootSig.Get();
    pso.VS                    = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS                    = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets      = 1;
    pso.RTVFormats[0]         = VIEW_FORMAT;
    pso.DSVFormat             = DXGI_FORMAT_UNKNOWN; // no depth: it covers every pixel
    pso.SampleMask            = UINT_MAX;
    pso.SampleDesc            = {1, 0};
    pso.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL; // opaque

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_tonemapPSO)))) {
        printf("Renderer: tonemap PSO creation failed\n");
        return false;
    }

    printf("Renderer: tonemap pipeline ready\n");
    return true;
}

void D3D12Renderer::TonemapCurrentView() {
    if (!m_currentList || m_viewTonemapped) return;
    m_viewTonemapped = true;

    // The scene phase ends here: its draws are recorded now (RecordMeshQueue
    // marks Depth prepass and Shading; without the prepass they stay in the
    // Shading pass BeginView marked)
    RecordMeshQueue();
    // The sky behind the meshes (HDR environment maps, step 4): after them,
    // so the depth test leaves it only the uncovered pixels. Timed with Shading
    RecordSkyPass();
    MarkPass(RenderPass::Tonemap); // the overlay that called this marks its own pass next

    RenderView&                v    = m_views[m_currentView];
    ID3D12GraphicsCommandList* list = m_currentList;

    // The scene is done: its HDR colour becomes the pass's input
    TransitionBarrier(list, v.hdr.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    const D3D12_CPU_DESCRIPTOR_HANDLE viewRtv = v.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv     = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();
    list->OMSetRenderTargets(1, &viewRtv, FALSE, nullptr);

    D3D12_GPU_DESCRIPTOR_HANDLE hdrSrv = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    hdrSrv.ptr += static_cast<UINT64>(HDR_SRV_SLOT_BASE + m_currentView) * m_srvDescriptorSize;

    // Unlit / Normals: exact colours, so no exposure and no ACES (gRawColor)
    const bool  raw          = ViewModeSkipsTonemap(m_viewMode);
    const float constants[4] = {raw ? 1.f : nox::render::ExposureScale(m_exposureEV), raw ? 1.f : 0.f, 0.f, 0.f};

    list->SetPipelineState(m_tonemapPSO.Get());
    list->SetGraphicsRootSignature(m_tonemapRootSig.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRoot32BitConstants(0, 4, constants, 0);
    list->SetGraphicsRootDescriptorTable(1, hdrSrv);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ++m_drawCalls;
    list->DrawInstanced(3, 1, 0, 0);

    // The overlay phase: the display target, with the scene's depth for the
    // depth-tested overlays
    list->OMSetRenderTargets(1, &viewRtv, FALSE, &dsv);
}