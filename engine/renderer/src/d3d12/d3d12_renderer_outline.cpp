#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

// ── d3d12_renderer_outline.cpp ─────────────────────────────────────────────
// Selection outline: the mask PSOs (mesh root signature and VS, flat output
// into the view's R8G8 mask) and the full-screen edge pass, plus DrawOutline.

using namespace nox::render::d3d12;

bool D3D12Renderer::CreateOutlinePipeline() {
    if (!m_meshVS || !m_rootSignature) return false;

    // ── Mask: the mesh VS and root signature, mesh_shader.hlsl's PSMask ────
    // PSMask reads the base colour alpha and the material's alpha mode and
    // cutoff, so a Mask material's cut-out pixels are not outlined (PBR step 6)
    ComPtr<ID3DBlob> mask_ps, err;
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSMask", "ps_5_0", &mask_ps, &err))) {
        if (err) printf("Renderer: outline mask PS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    // Same input layout as the mesh pipeline: the mask PSOs reuse its VS
    D3D12_INPUT_ELEMENT_DESC input_layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,  0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC mask = {};
    mask.pRootSignature        = m_rootSignature.Get();
    mask.VS                    = {m_meshVS->GetBufferPointer(), m_meshVS->GetBufferSize()};
    mask.PS                    = {mask_ps->GetBufferPointer(), mask_ps->GetBufferSize()};
    mask.InputLayout           = {input_layout, _countof(input_layout)};
    mask.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    mask.NumRenderTargets      = 1;
    mask.RTVFormats[0]         = DXGI_FORMAT_R8G8_UNORM;
    mask.DSVFormat             = DXGI_FORMAT_D32_FLOAT;
    mask.SampleMask            = UINT_MAX;
    mask.SampleDesc            = {1, 0};
    mask.RasterizerState.FillMode              = D3D12_FILL_MODE_SOLID;
    mask.RasterizerState.CullMode              = D3D12_CULL_MODE_BACK; // same as the mesh pass
    mask.RasterizerState.FrontCounterClockwise = TRUE;
    mask.RasterizerState.DepthClipEnable       = TRUE;

    // "Visible": where the selection itself won the depth test in the scene
    // pass. Same VS + same vertices = bit-identical depth, so LESS_EQUAL is exact
    mask.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED;
    mask.DepthStencilState.DepthEnable    = TRUE;
    mask.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    mask.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    if (FAILED(m_device->CreateGraphicsPipelineState(&mask, IID_PPV_ARGS(&m_outlineMaskVisiblePSO)))) return false;

    // "Covered": the whole silhouette, hidden parts included
    mask.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_GREEN;
    mask.DepthStencilState.DepthEnable = FALSE;
    if (FAILED(m_device->CreateGraphicsPipelineState(&mask, IID_PPV_ARGS(&m_outlineMaskCoveredPSO)))) return false;

    // ── Edge: full-screen pass over the view ───────────────────────────────
    // b0: color(4) + width(1) + hiddenAlpha(1) + pad(2) = 8 root constants
    // t0: the view's mask
    D3D12_DESCRIPTOR_RANGE range = {};
    range.RangeType          = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors     = 1;
    range.BaseShaderRegister = 0;

    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.ShaderRegister = 0;
    params[0].Constants.Num32BitValues = 8;
    params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges   = &range;
    params[1].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs = {};
    rs.NumParameters = 2;
    rs.pParameters   = params;

    ComPtr<ID3DBlob> rs_blob;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &err))) {
        if (err) printf("Renderer: outline RS error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }
    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(), rs_blob->GetBufferSize(),
                                             IID_PPV_ARGS(&m_outlineEdgeRootSig))))
        return false;

    // Each pixel OUTSIDE the silhouette looks for silhouette pixels within
    // gWidth (a disc, so corners are round). Found: outline colour, full alpha
    // if any of them is visible, gHiddenAlpha if all are behind other geometry.
    // Load() on exact pixels: the mask and the view are the same size.
    static const char* k_edgeSrc = R"hlsl(
        cbuffer Outline : register(b0) {
            float4 gColor;
            float  gWidth;
            float  gHiddenAlpha;
            float2 gPad;
        };
        Texture2D<float2> gMask : register(t0);

        float4 VSEdge(uint id : SV_VertexID) : SV_POSITION {
            // Full-screen triangle: (-1,1), (3,1), (-1,-3)
            float2 uv = float2((id << 1) & 2, id & 2);
            return float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
        }

        float4 PSEdge(float4 pos : SV_POSITION) : SV_TARGET {
            uint w, h;
            gMask.GetDimensions(w, h);
            const int2 pixel = int2(pos.xy);

            // Inside the selection: no outline over the object itself
            if (gMask.Load(int3(pixel, 0)).g > 0.0) discard;

            const int   radius   = (int)ceil(gWidth);
            const float radiusSq = gWidth * gWidth + 0.5;
            float visible = 0.0, covered = 0.0;

            [loop] for (int y = -radius; y <= radius; ++y) {
                [loop] for (int x = -radius; x <= radius; ++x) {
                    if ((float)(x * x + y * y) > radiusSq) continue;
                    const int2   q = clamp(pixel + int2(x, y), int2(0, 0), int2(w, h) - 1);
                    const float2 m = gMask.Load(int3(q, 0));
                    visible = max(visible, m.r);
                    covered = max(covered, m.g);
                }
            }

            if (covered <= 0.0) discard;
            return float4(gColor.rgb, gColor.a * (visible > 0.0 ? 1.0 : gHiddenAlpha));
        }
    )hlsl";

    ComPtr<ID3DBlob> edge_vs, edge_ps;
    if (FAILED(D3DCompile(k_edgeSrc, strlen(k_edgeSrc), "outline_edge", nullptr, nullptr, "VSEdge", "vs_5_0",
                          kShaderCompileFlags, 0, &edge_vs, &err)) ||
        FAILED(D3DCompile(k_edgeSrc, strlen(k_edgeSrc), "outline_edge", nullptr, nullptr, "PSEdge", "ps_5_0",
                          kShaderCompileFlags, 0, &edge_ps, &err))) {
        if (err) printf("Renderer: outline edge shader error: %s\n", static_cast<char*>(err->GetBufferPointer()));
        return false;
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC edge = {};
    edge.pRootSignature        = m_outlineEdgeRootSig.Get();
    edge.VS                    = {edge_vs->GetBufferPointer(), edge_vs->GetBufferSize()};
    edge.PS                    = {edge_ps->GetBufferPointer(), edge_ps->GetBufferSize()};
    edge.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    edge.NumRenderTargets      = 1;
    edge.RTVFormats[0]         = DXGI_FORMAT_R8G8B8A8_UNORM;
    edge.DSVFormat             = DXGI_FORMAT_UNKNOWN; // no depth: the mask already knows what's hidden
    edge.SampleMask            = UINT_MAX;
    edge.SampleDesc            = {1, 0};
    edge.RasterizerState.FillMode        = D3D12_FILL_MODE_SOLID;
    edge.RasterizerState.CullMode        = D3D12_CULL_MODE_NONE;
    edge.RasterizerState.DepthClipEnable = TRUE;

    D3D12_RENDER_TARGET_BLEND_DESC& blend = edge.BlendState.RenderTarget[0];
    blend.BlendEnable           = TRUE;
    blend.SrcBlend              = D3D12_BLEND_SRC_ALPHA;
    blend.DestBlend             = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOp               = D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha         = D3D12_BLEND_ONE;
    blend.DestBlendAlpha        = D3D12_BLEND_INV_SRC_ALPHA;
    blend.BlendOpAlpha          = D3D12_BLEND_OP_ADD;
    blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    if (FAILED(m_device->CreateGraphicsPipelineState(&edge, IID_PPV_ARGS(&m_outlineEdgePSO)))) return false;

    printf("Renderer: outline pipeline ready\n");
    return true;
}

void D3D12Renderer::DrawOutline(const MeshHandle* meshes, const mat4* worldMatrices, const uint32_t count,
                                const OutlineStyle& style, const Material* materials) {
    if (!m_currentList || !meshes || !worldMatrices || count == 0) return;
    if (!m_outlineMaskVisiblePSO || !m_outlineMaskCoveredPSO || !m_outlineEdgePSO) return;
    TonemapCurrentView(); // an overlay: the scene phase ends here
    MarkPass(RenderPass::Outline);
    if (!EnsureFrameConstants()) return; // ring full (logged)

    RenderView& v = m_views[m_currentView];
    if (!v.mask) return;
    ID3D12GraphicsCommandList* list = m_currentList;

    // Each mesh's DrawConstants are written once and used by both mask
    // passes. With materials, the mask PS clips a Mask material's cut-out
    // pixels like the scene pass did; without, every mesh is the default
    // (opaque) material. 0 = skipped (dead mesh, or the ring is full)
    const Material                         kOpaque; // the default material: white, opaque
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> drawConstants(count, 0);
    for (uint32_t i = 0; i < count; ++i) {
        const MeshHandle mesh = meshes[i];
        if (mesh == INVALID_MESH || mesh >= MAX_MESHES || !m_meshes[mesh].alive) continue;
        drawConstants[i] = PushDrawConstants(worldMatrices[i], materials ? materials[i] : kOpaque);
    }

    const D3D12_CPU_DESCRIPTOR_HANDLE viewRtv = v.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE maskRtv = v.maskRtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv     = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();

    // ── 1. Mask: selection into R (visible parts) and G (all of it) ────────
    TransitionBarrier(list, v.mask.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float zero[4] = {0.f, 0.f, 0.f, 0.f};
    list->ClearRenderTargetView(maskRtv, zero, 0, nullptr);
    list->OMSetRenderTargets(1, &maskRtv, FALSE, &dsv); // the scene's depth, tested but not written

    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    list->SetGraphicsRootConstantBufferView(kMeshSlotFrame, m_frameConstantsAddress);
    list->SetGraphicsRootShaderResourceView(kMeshSlotLights, m_pointLightsAddress); // unread, never unset
    // Defaults first, so no table is ever unset; per mesh below when materials are given
    BindMaterialTextures(list, nullptr);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D12PipelineState* passes[] = {m_outlineMaskVisiblePSO.Get(), m_outlineMaskCoveredPSO.Get()};
    for (ID3D12PipelineState* pso : passes) {
        list->SetPipelineState(pso);
        for (uint32_t i = 0; i < count; ++i) {
            // drawConstants[i] != 0 already means a live mesh; the bound check
            // is repeated so /analyze can see the index is in range
            const MeshHandle mesh = meshes[i];
            if (drawConstants[i] == 0 || mesh >= MAX_MESHES) continue;
            const GPUMesh& gm = m_meshes[mesh];
            list->SetGraphicsRootConstantBufferView(kMeshSlotDraw, drawConstants[i]);
            if (materials) BindMaterialTextures(list, &materials[i]); // PSMask reads the base colour alpha
            list->IASetVertexBuffers(0, 1, &gm.vbv);
            list->IASetIndexBuffer(&gm.ibv);
            list->DrawIndexedInstanced(gm.indexCount, 1, 0, 0, 0);
        }
    }

    TransitionBarrier(list, v.mask.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    // ── 2. Edge: outline blended over the view ─────────────────────────────
    list->OMSetRenderTargets(1, &viewRtv, FALSE, nullptr);
    list->SetPipelineState(m_outlineEdgePSO.Get());
    list->SetGraphicsRootSignature(m_outlineEdgeRootSig.Get());

    D3D12_GPU_DESCRIPTOR_HANDLE maskSrv = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    maskSrv.ptr += static_cast<UINT64>(OUTLINE_MASK_SLOT_BASE + m_currentView) * m_srvDescriptorSize;
    list->SetGraphicsRootDescriptorTable(1, maskSrv);

    const float constants[8] = {style.color.x, style.color.y, style.color.z, style.color.w,
                                style.widthPixels < 0.f ? 0.f : (style.widthPixels > 16.f ? 16.f : style.widthPixels),
                                style.hiddenAlpha, 0.f, 0.f};
    list->SetGraphicsRoot32BitConstants(0, 8, constants, 0);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list->DrawInstanced(3, 1, 0, 0);

    // Leave the view as TonemapCurrentView set it, for anything drawn after (debug lines)
    list->OMSetRenderTargets(1, &viewRtv, FALSE, &dsv);
}