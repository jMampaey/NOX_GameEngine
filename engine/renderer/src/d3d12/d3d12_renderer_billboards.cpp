#include "d3d12_renderer.hpp"

#include "math.hpp"

#include <cstddef>
#include <cstdio>
#include <cstring>

// ── DrawBillboards (roadmap: Editor billboards, step 1) ────────────────────
// Kept out of d3d12_renderer.cpp, which is long enough already. Same pattern
// as debug text: per-frame instance buffers, a frame-wide budget, every pixel
// at the anchor's depth. The CPU half (instances, pixel rects) is in
// billboard_layout.hpp and tested without a GPU.

namespace {
    // Same switch as d3d12_renderer.cpp: debug info in Debug builds
#ifdef _DEBUG
    constexpr UINT kBillboardCompileFlags = D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    constexpr UINT kBillboardCompileFlags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    // How far an icon is pulled towards the camera (world units, at most half
    // the distance), so one at a surface isn't half hidden by it. As debug text
    constexpr float kBillboardDepthBias = 0.05f;

    // Root constants (b0): viewProj(16) + camPos(3) + bias(1) + viewport(2) + alphaScale(1) + pad(1)
    constexpr UINT kBillboardConstantCount = 24;
}

bool D3D12Renderer::CreateBillboardPipeline() {
    static const char* k_src = R"hlsl(
cbuffer Billboards : register(b0) {
    row_major float4x4 gViewProj;
    float3 gCamPos;
    float  gBias;       // world units towards the camera
    float2 gViewport;   // pixels
    float  gAlphaScale; // 1 for the visible pass, the hidden alpha for the hidden pass
    float  gPad;
};
Texture2D    gIcons  : register(t0);
SamplerState gLinear : register(s0);

struct Item {
    float3 anchor : ANCHOR;
    float4 tint   : TINT;
    float4 rect   : RECT;   // x0, y0, x1, y1 in pixels from the anchor, y down
    float4 uv     : UVRECT; // u0, v0, u1, v1
};
struct V2P {
    float4 pos  : SV_POSITION;
    float2 uv   : TEXCOORD0;
    float4 tint : COLOR;
};

V2P VSBillboard(uint id : SV_VertexID, Item b) {
    V2P o;
    const float2 corner = float2(id & 1, id >> 1); // strip: (0,0) (1,0) (0,1) (1,1)
    o.uv   = lerp(b.uv.xy, b.uv.zw, corner);
    o.tint = b.tint;

    const float3 toCam = gCamPos - b.anchor;
    const float  dist  = length(toCam);
    const float3 a     = dist > 1e-4 ? b.anchor + toCam * (min(gBias, dist * 0.5) / dist) : b.anchor;

    const float4 clip = mul(float4(a, 1.0), gViewProj);
    if (clip.w <= 1e-5) { // behind the camera: outside the clip volume, nothing drawn
        o.pos = float4(0.0, 0.0, -1.0, 1.0);
        return o;
    }

    const float2 ndc   = clip.xy / clip.w;
    float2       pixel = floor(float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * gViewport + 0.5);
    pixel += lerp(b.rect.xy, b.rect.zw, corner);

    const float2 outNdc = float2(pixel.x / gViewport.x * 2.0 - 1.0, 1.0 - pixel.y / gViewport.y * 2.0);
    o.pos = float4(outNdc * clip.w, clip.z, clip.w);
    return o;
}

float4 PSBillboard(V2P i) : SV_TARGET {
    float4 c = gIcons.Sample(gLinear, i.uv) * i.tint;
    c.a *= gAlphaScale;
    if (c.a <= 0.0) discard;
    return c;
}
)hlsl";

    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(k_src, strlen(k_src), "billboards", nullptr, nullptr, "VSBillboard", "vs_5_0",
                          kBillboardCompileFlags, 0, &vs, &err)) ||
        FAILED(D3DCompile(k_src, strlen(k_src), "billboards", nullptr, nullptr, "PSBillboard", "ps_5_0",
                          kBillboardCompileFlags, 0, &ps, &err))) {
        if (err) printf("Renderer: billboard shader error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    // Slot 0: root constants (b0), vertex + pixel (gAlphaScale is read in the PS)
    // Slot 1: the texture SRV (t0), pixel. Linear-clamp static sampler at s0
    D3D12_DESCRIPTOR_RANGE range = {};
    range.RangeType          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors     = 1;
    range.BaseShaderRegister = 0;

    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.Num32BitValues = kBillboardConstantCount;
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = &range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter           = D3D12_FILTER_MIN_MAG_MIP_LINEAR; // sizes need not match the baked cell
    sampler.AddressU         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxAnisotropy    = 1;
    sampler.ComparisonFunc   = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MaxLOD           = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister   = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters     = 2;
    rs.pParameters       = params;
    rs.NumStaticSamplers = 1;
    rs.pStaticSamplers   = &sampler;
    rs.Flags             = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> rs_blob;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &err))) {
        if (err) printf("Renderer: billboard RS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_billboardRootSig))))
        return false;

    // Per-instance data only: nox::render::BillboardInstance
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"ANCHOR", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"TINT",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"RECT",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 28, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"UVRECT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 44, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
    };
    static_assert(offsetof(nox::render::BillboardInstance, tint) == 12, "matches the TINT offset");
    static_assert(offsetof(nox::render::BillboardInstance, rect) == 28, "matches the RECT offset");
    static_assert(offsetof(nox::render::BillboardInstance, uv) == 44, "matches the UVRECT offset");

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature        = m_billboardRootSig.Get();
    pso.VS                    = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS                    = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.InputLayout           = {layout, _countof(layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets      = 1;
    pso.RTVFormats[0]         = VIEW_FORMAT;
    pso.DSVFormat             = DXGI_FORMAT_D32_FLOAT;
    pso.SampleMask            = UINT_MAX;
    pso.SampleDesc            = {1, 0};
    pso.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;

    D3D12_RENDER_TARGET_BLEND_DESC& blend = pso.BlendState.RenderTarget[0];
    blend.BlendEnable           = TRUE;
    blend.SrcBlend              = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend             = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp               = D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha         = D3D12_BLEND_ONE;
    blend.DestBlendAlpha        = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha          = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    // Hidden: only where scene geometry is in front of the anchor
    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_GREATER;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_billboardHiddenPSO)))) {
        printf("Renderer: hidden billboard PSO creation failed\n");
        return false;
    }

    // Visible: the rest, same test as the other depth-tested overlays
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_billboardVisiblePSO)))) {
        printf("Renderer: visible billboard PSO creation failed\n");
        return false;
    }

    // ── Instance buffers, one per frame in flight ──────────────────────────
    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width            = static_cast<UINT64>(MAX_BILLBOARDS) * sizeof(nox::render::BillboardInstance);
    desc.Height           = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.SampleDesc       = {1, 0};
    desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&m_billboardBuffers[i])))) {
            printf("Renderer: billboard buffer creation failed\n");
            return false;
        }
        m_billboardBuffers[i]->SetName(L"BillboardBuffer");

        void*             mapped     = nullptr;
        const D3D12_RANGE read_range = {0, 0}; // CPU never reads it back
        if (FAILED(m_billboardBuffers[i]->Map(0, &read_range, &mapped))) {
            printf("Renderer: billboard buffer map failed\n");
            return false;
        }
        m_billboardMapped[i] = static_cast<nox::render::BillboardInstance*>(mapped);
    }

    printf("Renderer: billboard pipeline ready\n");
    return true;
}

void D3D12Renderer::ReleaseBillboardPipeline() {
    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (m_billboardBuffers[i] && m_billboardMapped[i]) m_billboardBuffers[i]->Unmap(0, nullptr);
        m_billboardMapped[i] = nullptr;
        m_billboardBuffers[i].Reset();
    }
    m_billboardVisiblePSO.Reset();
    m_billboardHiddenPSO.Reset();
    m_billboardRootSig.Reset();
}

void D3D12Renderer::DrawBillboards(const TextureHandle texture, const Billboard* items, const uint32_t count,
                                   const float hiddenAlpha) {
    if (!m_currentList || !items || count == 0) return; // outside BeginView/EndView
    if (!m_billboardHiddenPSO || !m_billboardVisiblePSO) return;
    if (texture == INVALID_TEXTURE || texture >= MAX_TEXTURES || !m_textures[texture].alive ||
        m_textures[texture].pendingDestroy)
        return;

    TonemapCurrentView(); // an overlay: the scene phase ends here
    MarkPass(RenderPass::Billboards);

    nox::render::BillboardInstance* dst = m_billboardMapped[m_frameIndex];
    if (!dst) return;

    const uint32_t first   = m_billboardsUsed;
    const uint32_t written = nox::render::BuildBillboardInstances(items, count, dst + first,
                                                                  MAX_BILLBOARDS - m_billboardsUsed);
    if (written == 0) return;
    m_billboardsUsed += written;

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = m_billboardBuffers[m_frameIndex]->GetGPUVirtualAddress() +
                         static_cast<UINT64>(first) * sizeof(nox::render::BillboardInstance);
    vbv.SizeInBytes    = written * static_cast<UINT>(sizeof(nox::render::BillboardInstance));
    vbv.StrideInBytes  = sizeof(nox::render::BillboardInstance);

    // Camera position: the translation row of the inverse view matrix (row-major)
    const mat4        vp      = Math::MatMul(m_viewMatrix, m_projMatrix);
    const mat4        invView = Math::Inverse(m_viewMatrix);
    const RenderView& v       = m_views[m_currentView];
    float constants[kBillboardConstantCount] = {};
    memcpy(constants, vp.m, sizeof(vp.m)); // the whole 4x4 (16 floats)
    constants[16] = invView.m[3][0];
    constants[17] = invView.m[3][1];
    constants[18] = invView.m[3][2];
    constants[19] = kBillboardDepthBias;
    constants[20] = static_cast<float>(v.width);
    constants[21] = static_cast<float>(v.height);

    m_currentList->SetGraphicsRootSignature(m_billboardRootSig.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    m_currentList->SetDescriptorHeaps(1, heaps);
    m_currentList->SetGraphicsRootDescriptorTable(1, m_textures[texture].gpuHandle);
    m_currentList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    m_currentList->IASetVertexBuffers(0, 1, &vbv);

    // 1. Hidden parts, faded. Skipped entirely at 0
    const float hidden = nox::render::ClampHiddenAlpha(hiddenAlpha);
    if (hidden > 0.f) {
        constants[22] = hidden;
        m_currentList->SetPipelineState(m_billboardHiddenPSO.Get());
        m_currentList->SetGraphicsRoot32BitConstants(0, kBillboardConstantCount, constants, 0);
        ++m_drawCalls;
        m_currentList->DrawInstanced(4, written, 0, 0);
    }

    // 2. Visible parts on top
    constants[22] = 1.f;
    m_currentList->SetPipelineState(m_billboardVisiblePSO.Get());
    m_currentList->SetGraphicsRoot32BitConstants(0, kBillboardConstantCount, constants, 0);
    ++m_drawCalls;
    m_currentList->DrawInstanced(4, written, 0, 0);
}