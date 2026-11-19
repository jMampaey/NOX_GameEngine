#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include "debug_line_budget.hpp"
#include "math.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

// ── d3d12_renderer_debug_draw.cpp ──────────────────────────────────────────
// Debug overlays: DrawDebugLines (solid-colour line lists) and DrawDebugText
// (instanced glyph quads from a baked font atlas). Both have a depth-off and
// a depth-tested PSO and a per-frame budget shared by every view.

using namespace nox::render::d3d12;

namespace {
    // Debug text: pixel height at scale 1, the scale range, and how far a
    // label is pulled towards the camera so one anchored on a surface doesn't
    // z-fight with it (world units, at most half the distance to the camera)
    constexpr float kDebugTextBaseSize = 16.0f;
    constexpr float kDebugTextMinScale = 0.5f;
    constexpr float kDebugTextMaxScale = 4.0f;
    constexpr float kDebugTextDepthBias = 0.05f;

    // The debug font next to the DLL: nox::debugtext::kFontFileName, wide
    constexpr const wchar_t* kDebugFontFileName = L"JetBrainsMono-Regular.ttf";
}

// ── Debug lines ────────────────────────────────────────────────────────────

bool D3D12Renderer::CreateDebugPipeline() {
    // HLSL compiled from memory — avoids a separate file and the CWD path problem.
    // VS transforms positions with a precomputed WVP; PS outputs a solid colour.
    static const char* k_src = R"hlsl(
cbuffer PerDraw : register(b0) { row_major float4x4 gWVP; };
cbuffer PerColor : register(b1) { float3 gColor; float gPad; };
float4 VSMain(float3 pos : POSITION) : SV_POSITION { return mul(float4(pos,1.f),gWVP); }
float4 PSMain()                      : SV_TARGET    { return float4(gColor,1.f); }
)hlsl";

    ComPtr<ID3DBlob> vs, ps, err;

    if (FAILED(D3DCompile(k_src, strlen(k_src), "debug_shader", nullptr, nullptr,
                          "VSMain", "vs_5_0", kShaderCompileFlags, 0, &vs, &err))) {
        if (err) printf("Renderer: debug VS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(D3DCompile(k_src, strlen(k_src), "debug_shader", nullptr, nullptr,
                          "PSMain", "ps_5_0", kShaderCompileFlags, 0, &ps, &err))) {
        if (err) printf("Renderer: debug PS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    // Root signature: slot 0 = 16 floats (WVP, vertex), slot 1 = 4 floats (RGB + pad, pixel)
    // Total: 20 DWORDs — well within the 64-DWORD limit.
    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.RegisterSpace  = 0;
    params[0].Constants.Num32BitValues = 16; // float4x4 WVP
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_VERTEX;

    params[1].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants.ShaderRegister = 1;
    params[1].Constants.RegisterSpace  = 0;
    params[1].Constants.Num32BitValues = 4; // float3 color + 1 pad (matches cbuffer layout)
    params[1].ShaderVisibility         = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
    rsDesc.NumParameters = 2;
    rsDesc.pParameters   = params;
    rsDesc.Flags         = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> rsBlob, rsErr;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &rsErr))) {
        if (rsErr) printf("Renderer: debug RS error: %s\n", static_cast<char*>(rsErr->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_debugRootSig)))) return false;

    // Input layout: POSITION float3 only (no normals, UVs, or colours needed)
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature     = m_debugRootSig.Get();
    pso.VS                 = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS                 = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.InputLayout        = {layout, 1};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    pso.NumRenderTargets   = 1;
    pso.RTVFormats[0]      = DXGI_FORMAT_R8G8B8A8_UNORM; // matches offscreen target
    pso.DSVFormat          = DXGI_FORMAT_D32_FLOAT;
    pso.SampleMask         = UINT_MAX; // must be non-zero; 0 discards all pixel output
    pso.SampleDesc.Count   = 1;

    // Opaque blend (no transparency needed for debug lines)
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    // No culling — lines have no winding order
    pso.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;

    // Depth disabled — colliders always visible through scene geometry
    pso.DepthStencilState.DepthEnable    = FALSE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_debugPSO)))) {
        printf("Renderer: debug PSO creation failed\n");
        return false;
    }

    // Depth-tested variant: same shader and layout, hidden behind scene geometry.
    // Depth writes stay off so debug lines never occlude each other or later draws.
    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL; // matches the mesh PSO
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_debugPSODepth)))) {
        printf("Renderer: depth-tested debug PSO creation failed\n");
        return false;
    }

    // ── Dynamic line buffers (DrawDebugLines) ──────────────────────────────
    // UPLOAD heap, mapped for the renderer's lifetime. The GPU reads vertices
    // straight from here — fine for debug-scale data, avoids a copy per frame.
    static_assert(sizeof(vec3) == 3 * sizeof(float), "vec3 must be tightly packed for the line VB");

    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC line_desc = {};
    line_desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    line_desc.Width            = static_cast<UINT64>(MAX_DEBUG_LINE_VERTS) * sizeof(vec3);
    line_desc.Height           = 1;
    line_desc.DepthOrArraySize = 1;
    line_desc.MipLevels        = 1;
    line_desc.SampleDesc       = {1, 0};
    line_desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &line_desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&m_debugLineBuffers[i])))) {
            printf("Renderer: debug line buffer creation failed\n");
            return false;
        }
        m_debugLineBuffers[i]->SetName(L"DebugLineBuffer");

        void* mapped = nullptr;
        const D3D12_RANGE read_range = {0, 0}; // CPU never reads it back
        if (FAILED(m_debugLineBuffers[i]->Map(0, &read_range, &mapped))) {
            printf("Renderer: debug line buffer map failed\n");
            return false;
        }
        m_debugLineMapped[i] = static_cast<vec3*>(mapped);
    }

    printf("Renderer: debug pipeline ready\n");
    return true;
}

void D3D12Renderer::DrawDebugLines(const vec3* points, uint32_t pointCount, const vec3& color,
                                   const bool depthTest) {
    ID3D12PipelineState* pso = depthTest ? m_debugPSODepth.Get() : m_debugPSO.Get();
    if (!m_currentList || !pso || !points) return; // outside BeginView/EndView
    TonemapCurrentView(); // an overlay: the scene phase ends here
    MarkPass(RenderPass::DebugLines);
    vec3* dst = m_debugLineMapped[m_frameIndex];
    if (!dst) return;

    // Whole segments only, cut to the remaining per-frame budget (debug_line_budget.hpp)
    pointCount = nox::render::DebugLinePointsToDraw(pointCount, m_debugLineUsed, MAX_DEBUG_LINE_VERTS);
    if (pointCount == 0) return;

    memcpy(dst + m_debugLineUsed, points, pointCount * sizeof(vec3));

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = m_debugLineBuffers[m_frameIndex]->GetGPUVirtualAddress() +
                         static_cast<UINT64>(m_debugLineUsed) * sizeof(vec3);
    vbv.SizeInBytes    = pointCount * static_cast<UINT>(sizeof(vec3));
    vbv.StrideInBytes  = sizeof(vec3);

    m_debugLineUsed += pointCount;

    // Points are already in world space, so WVP is just view * projection
    const mat4 vp = Math::MatMul(m_viewMatrix, m_projMatrix);

    m_currentList->SetPipelineState(pso);
    m_currentList->SetGraphicsRootSignature(m_debugRootSig.Get());
    m_currentList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    m_currentList->IASetVertexBuffers(0, 1, &vbv);

    m_currentList->SetGraphicsRoot32BitConstants(0, 16, &vp.m[0][0], 0);
    const float colorData[4] = {color.x, color.y, color.z, 0.f};
    m_currentList->SetGraphicsRoot32BitConstants(1, 4, colorData, 0);

    ++m_drawCalls;
    m_currentList->DrawInstanced(pointCount, 1, 0, 0);
}

// ── Debug text ─────────────────────────────────────────────────────────────

bool D3D12Renderer::CreateDebugTextPipeline() {
    // One instance per glyph (or shadow); the 4 corners of its quad come from
    // SV_VertexID as a triangle strip. The anchor is projected, snapped to a
    // whole pixel, and the glyph's pixel rectangle added in pixels, so every
    // pixel of the label has the anchor's depth and the atlas texels land
    // exactly on screen pixels (point sampling, never scaled: sharp).
    static const char* k_src = R"hlsl(
cbuffer Text : register(b0) {
    row_major float4x4 gViewProj;
    float3 gCamPos;
    float  gBias;      // world units towards the camera
    float2 gViewport;  // pixels
    float2 gPad;
};
Texture2D<float> gAtlas : register(t0);
SamplerState     gPoint : register(s0);

struct Glyph {
    float3 anchor : ANCHOR;
    float3 color  : COLOR;
    float4 rect   : RECT;    // x0, y0, x1, y1 in pixels from the anchor, y down
    float4 uv     : UVRECT;  // u0, v0, u1, v1
};
struct V2P {
    float4 pos   : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float3 color : COLOR;
};

V2P VSText(uint id : SV_VertexID, Glyph g) {
    V2P o;
    const float2 corner = float2(id & 1, id >> 1); // strip: (0,0) (1,0) (0,1) (1,1)
    o.uv    = lerp(g.uv.xy, g.uv.zw, corner);
    o.color = g.color;

    // Pulled a little towards the camera: a label on a surface stays in front of it
    const float3 toCam = gCamPos - g.anchor;
    const float  dist  = length(toCam);
    const float3 a     = dist > 1e-4 ? g.anchor + toCam * (min(gBias, dist * 0.5) / dist) : g.anchor;

    const float4 clip = mul(float4(a, 1.0), gViewProj);
    if (clip.w <= 1e-5) { // behind the camera: outside the clip volume, nothing drawn
        o.pos = float4(0.0, 0.0, -1.0, 1.0);
        return o;
    }

    const float2 ndc   = clip.xy / clip.w;
    float2       pixel = floor(float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * gViewport + 0.5);
    pixel += lerp(g.rect.xy, g.rect.zw, corner);

    const float2 outNdc = float2(pixel.x / gViewport.x * 2.0 - 1.0, 1.0 - pixel.y / gViewport.y * 2.0);
    o.pos = float4(outNdc * clip.w, clip.z, clip.w);
    return o;
}

float4 PSText(V2P i) : SV_TARGET {
    const float coverage = gAtlas.Sample(gPoint, i.uv);
    if (coverage <= 0.0) discard;
    return float4(i.color, coverage);
}
)hlsl";

    ComPtr<ID3DBlob> vs, ps, err;
    if (FAILED(D3DCompile(k_src, strlen(k_src), "debug_text", nullptr, nullptr, "VSText", "vs_5_0",
                          kShaderCompileFlags, 0, &vs, &err)) ||
        FAILED(D3DCompile(k_src, strlen(k_src), "debug_text", nullptr, nullptr, "PSText", "ps_5_0",
                          kShaderCompileFlags, 0, &ps, &err))) {
        if (err) printf("Renderer: debug text shader error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    // Slot 0: 24 root constants — viewProj(16) + camPos(3) + bias(1) + viewport(2) + pad(2), vertex
    // Slot 1: the atlas SRV (t0), pixel. Point-clamp static sampler at s0
    D3D12_DESCRIPTOR_RANGE range = {};
    range.RangeType          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors     = 1;
    range.BaseShaderRegister = 0;

    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.Num32BitValues = 24;
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_VERTEX;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = &range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter           = D3D12_FILTER_MIN_MAG_MIP_POINT;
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
        if (err) printf("Renderer: debug text RS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_debugTextRootSig))))
        return false;

    // Per-instance data only: DebugTextInstance
    static_assert(sizeof(DebugTextInstance) == 14 * sizeof(float), "DebugTextInstance must match the input layout");
    D3D12_INPUT_ELEMENT_DESC layout[] = {
        {"ANCHOR", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"COLOR",  0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"RECT",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"UVRECT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 40, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature        = m_debugTextRootSig.Get();
    pso.VS                    = {vs->GetBufferPointer(), vs->GetBufferSize()};
    pso.PS                    = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.InputLayout           = {layout, _countof(layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets      = 1;
    pso.RTVFormats[0]         = DXGI_FORMAT_R8G8B8A8_UNORM;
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

    // Depth off — always visible
    pso.DepthStencilState.DepthEnable    = FALSE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_debugTextPSO)))) {
        printf("Renderer: debug text PSO creation failed\n");
        return false;
    }

    // Depth tested, no depth write: hidden behind meshes, never hides anything
    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_debugTextPSODepth)))) {
        printf("Renderer: depth-tested debug text PSO creation failed\n");
        return false;
    }

    // ── Instance buffers: a glyph and its shadow per budget slot ───────────
    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width            = static_cast<UINT64>(MAX_DEBUG_TEXT_GLYPHS) * 2 * sizeof(DebugTextInstance);
    desc.Height           = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.SampleDesc       = {1, 0};
    desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&m_debugTextBuffers[i])))) {
            printf("Renderer: debug text buffer creation failed\n");
            return false;
        }
        m_debugTextBuffers[i]->SetName(L"DebugTextBuffer");

        void* mapped = nullptr;
        const D3D12_RANGE read_range = {0, 0}; // CPU never reads it back
        if (FAILED(m_debugTextBuffers[i]->Map(0, &read_range, &mapped))) {
            printf("Renderer: debug text buffer map failed\n");
            return false;
        }
        m_debugTextMapped[i] = static_cast<DebugTextInstance*>(mapped);
    }

    printf("Renderer: debug text pipeline ready\n");
    return true;
}

bool D3D12Renderer::BakeDebugTextAtlas() {
    namespace dt = nox::debugtext;
    if (m_debugFontMissing) return false;

    if (m_debugFontFile.empty()) {
        const std::wstring path = PathNextToRenderer(kDebugFontFileName);
        if (!ReadFileW(path, m_debugFontFile)) {
            printf("Renderer: debug font %ls not found - debug text is off\n", path.c_str());
            m_debugFontMissing = true;
            return false;
        }
    }

    const float     pixelSize = std::floor(kDebugTextBaseSize * m_debugTextScale + 0.5f);
    dt::DebugFont   font;
    dt::DebugAtlas  atlas;
    if (!dt::BakeDebugFont(m_debugFontFile.data(), m_debugFontFile.size(), pixelSize, font, atlas)) {
        printf("Renderer: debug font could not be baked at %.0f px - debug text is off\n", pixelSize);
        m_debugFont = {};
        m_debugTextAtlas.Reset();
        return false;
    }

    ComPtr<ID3D12Resource> texture =
        UploadTexture2D(atlas.pixels.data(), atlas.width, atlas.height, DXGI_FORMAT_R8_UNORM, 1);
    if (!texture) {
        printf("Renderer: debug font atlas upload failed - debug text is off\n");
        m_debugFont = {};
        m_debugTextAtlas.Reset();
        return false;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE srv = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    srv.ptr += static_cast<SIZE_T>(DEBUG_TEXT_ATLAS_SLOT) * m_srvDescriptorSize;

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format                  = DXGI_FORMAT_R8_UNORM;
    srvDesc.ViewDimension           = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels     = 1;
    m_device->CreateShaderResourceView(texture.Get(), &srvDesc, srv);

    m_debugTextAtlas = std::move(texture);
    m_debugFont      = font;
    printf("Renderer: debug text at %.0f px, atlas %ux%u\n", pixelSize, atlas.width, atlas.height);
    return true;
}

void D3D12Renderer::SetDebugTextScale(float scale) {
    if (!(scale >= kDebugTextMinScale)) scale = kDebugTextMinScale; // NaN too
    if (scale > kDebugTextMaxScale) scale = kDebugTextMaxScale;
    if (std::fabs(scale - m_debugTextScale) < 1e-3f) return;
    if (m_frameInFlight) {
        printf("Renderer: SetDebugTextScale called between BeginFrame and EndFrame - ignored\n");
        return;
    }

    m_debugTextScale = scale;
    // Before Init (or without the pipeline) the scale is only stored: Init bakes with it
    if (!m_device || !m_debugTextPSO || !m_srvHeap) return;

    WaitForGPU(); // the old atlas may still be sampled by the last frame
    BakeDebugTextAtlas();
}

void D3D12Renderer::DrawDebugText(const vec3& anchor, const char* text, const vec3& color, const bool depthTest) {
    DrawTextGlyphs(anchor, text, color, depthTest, false);
}

// Screen text (stats overlay) goes through the same shader: with an identity
// view-projection the anchor *is* its NDC position, the camera sits on the
// anchor (so no depth bias), and the layout starts at the top-left corner
// instead of being centred on the anchor
void D3D12Renderer::DrawScreenText(const float x, const float y, const char* text, const vec3& color) {
    if (!m_currentList) return;
    const RenderView& v = m_views[m_currentView];
    if (v.width == 0 || v.height == 0) return;
    const vec3 ndc = {std::floor(x) / static_cast<float>(v.width) * 2.f - 1.f,
                      1.f - std::floor(y) / static_cast<float>(v.height) * 2.f, 0.f};
    DrawTextGlyphs(ndc, text, color, false, true);
}

void D3D12Renderer::DrawTextGlyphs(const vec3& anchor, const char* text, const vec3& color, const bool depthTest,
                                   const bool screen) {
    namespace dt = nox::debugtext;
    ID3D12PipelineState* pso = depthTest ? m_debugTextPSODepth.Get() : m_debugTextPSO.Get();
    if (!m_currentList || !pso || !text || !m_debugFont.IsValid() || !m_debugTextAtlas) return;
    TonemapCurrentView(); // an overlay: the scene phase ends here
    MarkPass(RenderPass::DebugText);
    DebugTextInstance* dst = m_debugTextMapped[m_frameIndex];
    if (!dst) return;

    // The whole label or nothing: LayoutDebugText drops it if it doesn't fit
    const uint32_t       remaining = MAX_DEBUG_TEXT_GLYPHS - m_debugTextGlyphs;
    dt::DebugGlyphQuad   quads[dt::kMaxTextLength];
    const uint32_t count = dt::LayoutDebugText(m_debugFont, text, quads,
                                               remaining < dt::kMaxTextLength ? remaining : dt::kMaxTextLength,
                                               screen ? dt::TextAlign::TopLeft : dt::TextAlign::Center);
    if (count == 0) return;

    // Shadows first (1 px right and down, black), then the glyphs over them
    const uint32_t     first = m_debugTextGlyphs * 2;
    DebugTextInstance* out   = dst + first;
    for (uint32_t i = 0; i < count; ++i) {
        const dt::DebugGlyphQuad& q = quads[i];
        DebugTextInstance glyph = {
            {anchor.x, anchor.y, anchor.z},
            {color.x, color.y, color.z},
            {q.x0, q.y0, q.x1, q.y1},
            {q.u0, q.v0, q.u1, q.v1},
        };
        DebugTextInstance shadow = glyph;
        shadow.color[0] = shadow.color[1] = shadow.color[2] = 0.f;
        shadow.rect[0] += 1.f;
        shadow.rect[1] += 1.f;
        shadow.rect[2] += 1.f;
        shadow.rect[3] += 1.f;
        out[i]         = shadow;
        out[count + i] = glyph;
    }
    m_debugTextGlyphs += count;

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = m_debugTextBuffers[m_frameIndex]->GetGPUVirtualAddress() +
                         static_cast<UINT64>(first) * sizeof(DebugTextInstance);
    vbv.SizeInBytes    = count * 2 * static_cast<UINT>(sizeof(DebugTextInstance));
    vbv.StrideInBytes  = sizeof(DebugTextInstance);

    // Camera position: the translation row of the inverse view matrix (row-major)
    const mat4       vp      = screen ? Math::Identity() : Math::MatMul(m_viewMatrix, m_projMatrix);
    const mat4       invView = Math::Inverse(m_viewMatrix);
    const RenderView& v      = m_views[m_currentView];
    float constants[24] = {};
    memcpy(constants, vp.m, sizeof(vp.m)); // the whole 4x4 (16 floats)
    constants[16] = screen ? anchor.x : invView.m[3][0];
    constants[17] = screen ? anchor.y : invView.m[3][1];
    constants[18] = screen ? anchor.z : invView.m[3][2];
    constants[19] = screen ? 0.f : kDebugTextDepthBias;
    constants[20] = static_cast<float>(v.width);
    constants[21] = static_cast<float>(v.height);

    D3D12_GPU_DESCRIPTOR_HANDLE atlasSrv = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    atlasSrv.ptr += static_cast<UINT64>(DEBUG_TEXT_ATLAS_SLOT) * m_srvDescriptorSize;

    m_currentList->SetPipelineState(pso);
    m_currentList->SetGraphicsRootSignature(m_debugTextRootSig.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    m_currentList->SetDescriptorHeaps(1, heaps);
    m_currentList->SetGraphicsRootDescriptorTable(1, atlasSrv);
    m_currentList->SetGraphicsRoot32BitConstants(0, 24, constants, 0);
    m_currentList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    m_currentList->IASetVertexBuffers(0, 1, &vbv);
    ++m_drawCalls;
    m_currentList->DrawInstanced(4, count * 2, 0, 0);
}