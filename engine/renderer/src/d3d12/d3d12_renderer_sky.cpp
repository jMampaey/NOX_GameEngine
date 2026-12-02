#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include "sky_constants.hpp"

#include <cstdio>

// ── d3d12_renderer_sky.cpp ─────────────────────────────────────────────────
// HDR environment maps and sky, step 4: the environment map drawn behind the
// scene (sky.hlsl). Recorded at the end of a view's scene phase, after the
// opaque meshes and before the tonemap (TonemapCurrentView), into the HDR
// target with the scene's depth.

using namespace nox::render::d3d12;

bool D3D12Renderer::CreateSkyPipeline() {
    // Slot 0: root CBV b0 — SkyConstants, pixel-only
    // Slot 1: descriptor table — t0, the environment cube
    // s0: linear clamp (static)
    D3D12_DESCRIPTOR_RANGE range            = {};
    range.RangeType                         = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors                    = 1;
    range.BaseShaderRegister                = 0;
    range.RegisterSpace                     = 0;
    range.OffsetInDescriptorsFromTableStart = 0;

    D3D12_ROOT_PARAMETER params[2]          = {};
    params[0].ParameterType                 = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister     = 0;
    params[0].Descriptor.RegisterSpace      = 0;
    params[0].ShaderVisibility              = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = &range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter                    = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU                  = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV                  = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW                  = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxAnisotropy             = 1;
    sampler.ComparisonFunc            = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MaxLOD                    = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister            = 0;
    sampler.ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters             = _countof(params);
    rs.pParameters               = params;
    rs.NumStaticSamplers         = 1;
    rs.pStaticSamplers           = &sampler;

    ComPtr<ID3DBlob> rs_blob, err;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &err))) {
        if (err) printf("Renderer: sky RS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_skyRootSig)))) {
        printf("Renderer: sky CreateRootSignature failed\n");
        return false;
    }

    ComPtr<ID3DBlob> vs, ps;
    if (FAILED(CompileShaderFile(L"sky.hlsl", "VSMain", "vs_5_0", &vs, &err)) ||
        FAILED(CompileShaderFile(L"sky.hlsl", "PSMain", "ps_5_0", &ps, &err))) {
        printf("Renderer: sky shader compile error: %s\n",
               err ? static_cast<char*>(err->GetBufferPointer()) : "sky.hlsl not found");
        m_skyRootSig.Reset();
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature                     = m_skyRootSig.Get();
    pso.VS                                 = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS                                 = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.PrimitiveTopologyType              = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets                   = 1;
    pso.RTVFormats[0]                      = HDR_FORMAT;
    pso.DSVFormat                          = DXGI_FORMAT_D32_FLOAT;
    pso.SampleMask                         = UINT_MAX;
    pso.SampleDesc                         = {1, 0};
    pso.RasterizerState.FillMode           = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode           = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable    = TRUE;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    // Depth 1 passes LESS_EQUAL only where the clear value is still there
    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL;

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_skyPSO)))) {
        printf("Renderer: sky PSO creation failed\n");
        m_skyRootSig.Reset();
        return false;
    }

    printf("Renderer: sky pipeline ready\n");
    return true;
}

void D3D12Renderer::RecordSkyPass() {
    if (!m_currentList || !m_skyPSO) return;
    const GPUEnvironment* env = ViewEnvironment();
    // env is checked here too (not only through ShouldDrawSky) so /analyze sees it can't be null below
    if (!env || !nox::render::ShouldDrawSky(m_lighting, true, m_viewMode)) return;

    const nox::render::RingAllocation alloc =
        m_constantRings[m_frameIndex].Push(nox::render::MakeSkyConstants(m_viewMatrix, m_projMatrix, m_lighting));
    if (!alloc.IsValid()) {
        ReportConstantOverflow();
        return;
    }

    // The HDR target, depth and viewport are still bound as the scene phase
    // left them (BeginView, or RecordMeshQueue after its passes)
    ID3D12GraphicsCommandList* list = m_currentList;
    list->SetPipelineState(m_skyPSO.Get());
    list->SetGraphicsRootSignature(m_skyRootSig.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootConstantBufferView(0, alloc.gpu);
    list->SetGraphicsRootDescriptorTable(1, env->gpuHandle);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ++m_drawCalls;
    list->DrawInstanced(3, 1, 0, 0);
}