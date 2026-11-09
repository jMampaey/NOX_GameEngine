#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include "gpu_constants.hpp"

#include <cstdio>

// ── d3d12_renderer_shadows.cpp ─────────────────────────────────────────────
// The directional light's cascaded shadow maps (roadmap: Shadows, step 3):
// the shadow map array and its DSVs / SRV, the two shadow PSOs, the open
// view's cascades (cascade_math.hpp), the shadow pass, and binding what the
// mesh shader reads to receive the shadows (step 4: shadow_constants.hpp, b2
// and t6; the lookup itself is ShadowFactor in mesh_shader.hlsl).

using namespace nox::render::d3d12;

// ── Pipelines ──────────────────────────────────────────────────────────────

bool D3D12Renderer::CreateShadowPipelines() {
    if (!m_meshVS || !m_rootSignature) return false;

    // The mesh pipeline's VS and input layout, like the depth prepass: casters
    // are placed exactly as the camera passes place them
    D3D12_INPUT_ELEMENT_DESC input_layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,  0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature        = m_rootSignature.Get();
    pso.VS                    = {m_meshVS->GetBufferPointer(), m_meshVS->GetBufferSize()};
    pso.InputLayout           = {input_layout, _countof(input_layout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets      = 0;
    pso.RTVFormats[0]         = DXGI_FORMAT_UNKNOWN;
    pso.DSVFormat             = DXGI_FORMAT_D32_FLOAT;
    pso.SampleMask            = UINT_MAX;
    pso.SampleDesc            = {1, 0};

    pso.RasterizerState.FillMode              = D3D12_FILL_MODE_SOLID;
    // No culling: a wall facing away from the light (the far side of a box)
    // is what fills the texels along the caster's silhouette. Culled, a box
    // on the ground casts from its top and lit sides only, and a texel-wide
    // lit line shows between its base and its shadow
    pso.RasterizerState.CullMode              = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.FrontCounterClockwise = TRUE;
    // Off: a caster between the light and the cascade's near plane (up to
    // kCasterReach away) is clamped onto it instead of being clipped, so it
    // still shades what the cascade covers ("pancaking")
    pso.RasterizerState.DepthClipEnable       = FALSE;
    pso.RasterizerState.DepthBias             = 0;
    pso.RasterizerState.SlopeScaledDepthBias  = kShadowSlopeScaledBias;
    pso.RasterizerState.DepthBiasClamp        = kShadowDepthBiasClamp;

    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL;

    // ── Opaque: no pixel shader ────────────────────────────────────────────
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_shadowOpaquePSO)))) {
        printf("Renderer: shadow opaque PSO failed\n");
        return false;
    }

    // ── Masked: PSDepthMask clips the cut-out pixels, both faces drawn too ─
    ComPtr<ID3DBlob> mask_ps, err;
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSDepthMask", "ps_5_0", &mask_ps, &err))) {
        printf("Renderer: shadow PSDepthMask compile error: %s\n",
               err ? static_cast<char*>(err->GetBufferPointer()) : "file not found");
        m_shadowOpaquePSO.Reset();
        return false;
    }
    pso.PS = {mask_ps->GetBufferPointer(), mask_ps->GetBufferSize()};
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_shadowMaskedPSO)))) {
        printf("Renderer: shadow masked PSO failed\n");
        m_shadowOpaquePSO.Reset();
        return false;
    }

    m_dsvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    printf("Renderer: shadow pipelines ready\n");
    return true;
}

// ── The shadow map array ───────────────────────────────────────────────────

void D3D12Renderer::WriteShadowMapSrv() {
    if (!m_srvHeap) return;
    D3D12_CPU_DESCRIPTOR_HANDLE slot = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    slot.ptr += static_cast<SIZE_T>(SHADOW_MAP_SLOT) * m_srvDescriptorSize;

    D3D12_SHADER_RESOURCE_VIEW_DESC srv  = {};
    srv.Format                           = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension                    = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    srv.Shader4ComponentMapping          = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2DArray.MostDetailedMip   = 0;
    srv.Texture2DArray.MipLevels         = 1;
    srv.Texture2DArray.FirstArraySlice   = 0;
    srv.Texture2DArray.ArraySize         = m_shadowMap ? m_shadowMapSlices : 1;
    srv.Texture2DArray.PlaneSlice        = 0;
    srv.Texture2DArray.ResourceMinLODClamp = 0.f;
    // A null resource gives a null SRV: reads return 0, binding it is valid
    m_device->CreateShaderResourceView(m_shadowMap.Get(), &srv, slot);
}

void D3D12Renderer::ReleaseShadowMap() {
    m_shadowMap.Reset();
    m_shadowDsvHeap.Reset();
    m_shadowMapResolution = 0;
    m_shadowMapSlices     = 0;
    m_shadowCascadesDirty = true;
    if (m_device) WriteShadowMapSrv();
}

void D3D12Renderer::UpdateShadowMap() {
    if (!m_device) return;

    // No pipelines: no shadows at all, so no memory for a map either
    const bool wanted = m_shadowSettings.enabled && m_shadowOpaquePSO && m_shadowMaskedPSO;
    if (!wanted) {
        if (m_shadowMap) {
            WaitForGPU(); // a frame in flight may still render or sample it
            ReleaseShadowMap();
            printf("Renderer: shadow map freed (shadows off)\n");
        }
        return;
    }

    // Creation failed with these settings: not retried every frame, only
    // after SetShadowSettings (which clears the flag)
    if (!m_shadowMap && m_shadowMapWarned) return;

    const uint32_t resolution = m_shadowSettings.resolution;
    const uint32_t slices     = m_shadowSettings.cascadeCount;
    if (m_shadowMap && m_shadowMapResolution == resolution && m_shadowMapSlices == slices) return;

    if (m_shadowMap) WaitForGPU();
    ReleaseShadowMap();

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width            = resolution;
    desc.Height           = resolution;
    desc.DepthOrArraySize = static_cast<UINT16>(slices);
    desc.MipLevels        = 1;
    desc.Format           = DXGI_FORMAT_R32_TYPELESS; // D32_FLOAT to render, R32_FLOAT to sample
    desc.SampleDesc       = {1, 0};
    desc.Flags            = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE clear  = {};
    clear.Format             = DXGI_FORMAT_D32_FLOAT;
    clear.DepthStencil.Depth = 1.0f;

    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type                  = D3D12_HEAP_TYPE_DEFAULT;

    // Rests in PIXEL_SHADER_RESOURCE between shadow passes, like the views' targets
    HRESULT hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
                                                   IID_PPV_ARGS(&m_shadowMap));
    if (FAILED(hr)) {
        if (!m_shadowMapWarned)
            printf("Renderer: shadow map %ux%u x%u creation failed 0x%08lX - no shadows\n", resolution, resolution,
                   slices, hr);
        m_shadowMapWarned = true;
        ReleaseShadowMap();
        return;
    }
    m_shadowMap->SetName(L"ShadowMapArray");

    D3D12_DESCRIPTOR_HEAP_DESC dsvHeap = {};
    dsvHeap.Type                       = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeap.NumDescriptors             = nox::render::kMaxShadowCascades;
    if (FAILED(m_device->CreateDescriptorHeap(&dsvHeap, IID_PPV_ARGS(&m_shadowDsvHeap)))) {
        printf("Renderer: shadow DSV heap creation failed - no shadows\n");
        m_shadowMapWarned = true;
        ReleaseShadowMap();
        return;
    }

    // One DSV per slice: the pass renders each cascade on its own
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_shadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t slice = 0; slice < slices; ++slice) {
        D3D12_DEPTH_STENCIL_VIEW_DESC view    = {};
        view.Format                           = DXGI_FORMAT_D32_FLOAT;
        view.ViewDimension                    = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray.MipSlice          = 0;
        view.Texture2DArray.FirstArraySlice   = slice;
        view.Texture2DArray.ArraySize         = 1;
        m_device->CreateDepthStencilView(m_shadowMap.Get(), &view, dsv);
        dsv.ptr += m_dsvDescriptorSize;
    }

    m_shadowMapResolution = resolution;
    m_shadowMapSlices     = slices;
    m_shadowMapWarned     = false;
    m_shadowCascadesDirty = true;
    WriteShadowMapSrv();

    printf("Renderer: shadow map %ux%u, %u cascade%s (%u MB)\n", resolution, resolution, slices,
           slices == 1 ? "" : "s",
           static_cast<uint32_t>((static_cast<uint64_t>(resolution) * resolution * 4 * slices) >> 20));
}

// ── Cascades of the open view ──────────────────────────────────────────────

void D3D12Renderer::EnsureShadowCascades() {
    if (!m_shadowCascadesDirty) return;
    m_shadowCascadesDirty = false;
    m_shadowCascades      = {};

    if (!m_shadowMap || !m_shadowSettings.enabled) return;
    if (!m_lighting.hasDirectional || !m_lighting.directionalCastShadows) return;

    // The map decides count and resolution: the settings may have changed
    // mid-frame, and the map only follows at the next BeginFrame
    nox::render::CascadeSettings settings;
    settings.cascadeCount = m_shadowMapSlices;
    settings.resolution   = m_shadowMapResolution;
    settings.maxDistance  = m_shadowSettings.maxDistance;
    settings.splitLambda  = m_shadowSettings.splitLambda;

    // directionalDirection is the way the light travels, as BuildShadowCascades takes it
    m_shadowCascades =
        nox::render::BuildShadowCascades(m_viewMatrix, m_projMatrix, m_lighting.directionalDirection, settings);
}

bool D3D12Renderer::ShadowsActiveForView() {
    if (!m_currentList || !m_shadowOpaquePSO || !m_shadowMaskedPSO || !m_shadowDsvHeap) return false;
    EnsureShadowCascades();
    return m_shadowCascades.valid && m_shadowCascades.count > 0;
}

// ── The shadow pass ────────────────────────────────────────────────────────

void D3D12Renderer::RecordShadowPass() {
    // Every slice is cleared even when nothing casts into it: step 4's
    // receivers read whatever the map holds, and an earlier view (or frame)
    // left its own shadows there
    if (!ShadowsActiveForView()) return;

    ID3D12GraphicsCommandList* list = m_currentList;
    const RenderView&          v    = m_views[m_currentView];

    MarkPass(RenderPass::Shadows);
    TransitionBarrier(list, m_shadowMap.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                      D3D12_RESOURCE_STATE_DEPTH_WRITE);

    const auto           size     = static_cast<float>(m_shadowMapResolution);
    const D3D12_VIEWPORT viewport = {0.f, 0.f, size, size, 0.f, 1.f};
    const D3D12_RECT     scissor  = {0, 0, static_cast<LONG>(m_shadowMapResolution),
                                     static_cast<LONG>(m_shadowMapResolution)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);

    // The view's frame constants with the cascade's matrix as viewProj:
    // VSMain transforms by gViewProj only, PSDepthMask reads no frame field
    const nox::render::FrameConstants viewFrame = nox::render::MakeFrameConstants(m_viewMatrix, m_projMatrix);

    const uint32_t                   casters = m_meshQueue.ShadowCascades();
    const nox::render::MeshDrawItem* items   = m_meshQueue.Items();
    D3D12_CPU_DESCRIPTOR_HANDLE      dsv     = m_shadowDsvHeap->GetCPUDescriptorHandleForHeapStart();

    for (uint32_t c = 0; c < m_shadowCascades.count; ++c, dsv.ptr += m_dsvDescriptorSize) {
        list->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
        list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        const uint32_t bit = 1u << c;
        if ((casters & bit) == 0) continue;

        nox::render::FrameConstants frame = viewFrame;
        frame.viewProj                    = m_shadowCascades.cascades[c].viewProj;
        const nox::render::RingAllocation alloc = m_constantRings[m_frameIndex].Push(frame);
        if (!alloc.IsValid()) {
            ReportConstantOverflow();
            continue; // the slice stays cleared: no shadow there, nothing wrong drawn
        }
        list->SetGraphicsRootConstantBufferView(kMeshSlotFrame, alloc.gpu);

        // Same "set only what changed" as RecordMeshPass, per cascade
        ID3D12PipelineState*      boundPso    = nullptr;
        D3D12_GPU_VIRTUAL_ADDRESS boundLights = 0;
        MeshHandle                boundMesh   = INVALID_MESH;

        for (uint32_t i = 0; i < m_meshQueue.Count(); ++i) {
            const nox::render::MeshDrawItem& item = items[i];
            if ((item.shadowCascades & bit) == 0) continue;
            if (item.mesh >= MAX_MESHES || !m_meshes[item.mesh].alive) continue;
            const GPUMesh& gm = m_meshes[item.mesh];

            ID3D12PipelineState* pso =
                nox::render::DepthPipelineFor(item.material.alphaMode) == nox::render::DepthPipeline::Masked
                    ? m_shadowMaskedPSO.Get()
                    : m_shadowOpaquePSO.Get();
            if (pso != boundPso) {
                list->SetPipelineState(pso);
                boundPso = pso;
            }
            // Never read by the shadow PSOs, but a root SRV left unset is invalid
            if (item.pointLights != boundLights) {
                list->SetGraphicsRootShaderResourceView(kMeshSlotLights, item.pointLights);
                boundLights = item.pointLights;
            }
            list->SetGraphicsRootConstantBufferView(kMeshSlotDraw, item.drawConstants);
            BindMaterialTextures(list, &item.material); // PSDepthMask reads the base colour alpha

            if (item.mesh != boundMesh) {
                list->IASetVertexBuffers(0, 1, &gm.vbv);
                list->IASetIndexBuffer(&gm.ibv);
                boundMesh = item.mesh;
            }
            list->DrawIndexedInstanced(item.indexCount, 1, item.firstIndex, 0, 0);
        }
    }

    TransitionBarrier(list, m_shadowMap.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

    // Back to the view as BeginView left it: its viewport, HDR target and depth
    const D3D12_VIEWPORT viewViewport = {0.f, 0.f, static_cast<float>(v.width), static_cast<float>(v.height), 0.f,
                                         1.f};
    const D3D12_RECT     viewScissor  = {0, 0, static_cast<LONG>(v.width), static_cast<LONG>(v.height)};
    list->RSSetViewports(1, &viewViewport);
    list->RSSetScissorRects(1, &viewScissor);
    const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv  = v.hdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
    const D3D12_CPU_DESCRIPTOR_HANDLE viewDsv = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();
    list->OMSetRenderTargets(1, &hdrRtv, FALSE, &viewDsv);
    MarkPass(RenderPass::Shading); // the prepass, if on, marks itself next
}

// ── Receiving (step 4) ─────────────────────────────────────────────────────

D3D12_GPU_DESCRIPTOR_HANDLE D3D12Renderer::ShadowMapSrvGpu() const {
    D3D12_GPU_DESCRIPTOR_HANDLE handle = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<UINT64>(SHADOW_MAP_SLOT) * m_srvDescriptorSize;
    return handle;
}

bool D3D12Renderer::BindShadowReceiving() {
    // The cascades the shadow pass just rendered (EnsureShadowCascades
    // doesn't rebuild them in between: nothing marked them stale), or none
    const nox::render::ShadowConstants constants =
        ShadowsActiveForView()
            ? nox::render::MakeShadowConstants(m_shadowCascades, m_shadowSettings.filter, m_lighting.shadowDepthBias,
                                               m_lighting.shadowNormalBias, m_shadowMapResolution)
            : nox::render::NoShadowConstants();

    const nox::render::RingAllocation alloc = m_constantRings[m_frameIndex].Push(constants);
    if (!alloc.IsValid()) {
        ReportConstantOverflow();
        return false;
    }
    m_currentList->SetGraphicsRootConstantBufferView(kMeshSlotShadow, alloc.gpu);
    // Always a valid descriptor: the map, or a null SRV (WriteShadowMapSrv)
    m_currentList->SetGraphicsRootDescriptorTable(kMeshSlotShadowMap, ShadowMapSrvGpu());
    return true;
}

// ── Debugging (step 5) ─────────────────────────────────────────────────────

bool D3D12Renderer::GetShadowCascadeBounds(const mat4& view, const mat4& proj, const vec3& lightDirection,
                                           ShadowCascadeBounds* out) const {
    if (out) *out = {};
    if (!out || !m_shadowSettings.enabled) return false;

    // As EnsureShadowCascades builds them for a view, with the settings (the
    // map follows them at the next BeginFrame): what a view with this camera
    // and light renders from the next frame on
    nox::render::CascadeSettings settings;
    settings.cascadeCount = m_shadowSettings.cascadeCount;
    settings.resolution   = m_shadowSettings.resolution;
    settings.maxDistance  = m_shadowSettings.maxDistance;
    settings.splitLambda  = m_shadowSettings.splitLambda;

    nox::render::MakeShadowCascadeBounds(nox::render::BuildShadowCascades(view, proj, lightDirection, settings), out);
    return out->count > 0;
}