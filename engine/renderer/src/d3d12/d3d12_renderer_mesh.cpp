#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include "color_math.hpp"
#include "math.hpp"

#include <cstdio>
#include <cstring>

// ── d3d12_renderer_mesh.cpp ────────────────────────────────────────────────
// The scene phase of a view: the constant ring (frame and draw constants),
// the mesh and depth prepass pipelines, camera / lighting / view mode state,
// DrawMesh and recording the queued draws (the shadow pass itself is in
// d3d12_renderer_shadows.cpp).

using namespace nox::render::d3d12;

// ── Constant buffers ───────────────────────────────────────────────────────

bool D3D12Renderer::CreateConstantBuffers() {
    // One UPLOAD buffer per frame in flight, mapped for the renderer's
    // lifetime (UPLOAD heaps may stay mapped; the CPU only ever writes them).
    // The GPU reads the constants straight from here, like the debug line
    // buffers. Buffers are 64 KB aligned, so the 256-byte CBV rule holds for
    // every offset the ring hands out.
    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width            = CONSTANT_RING_BYTES_PER_FRAME;
    desc.Height           = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels        = 1;
    desc.SampleDesc       = {1, 0};
    desc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    for (uint32_t i = 0; i < FRAME_COUNT; ++i) {
        if (FAILED(m_device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&m_constantBuffers[i])))) {
            printf("Renderer: constant buffer creation failed\n");
            return false;
        }
        m_constantBuffers[i]->SetName(i == 0 ? L"ConstantRing0" : L"ConstantRing1");

        const D3D12_RANGE read_range = {0, 0}; // CPU never reads it back
        if (FAILED(m_constantBuffers[i]->Map(0, &read_range, &m_constantMapped[i]))) {
            printf("Renderer: constant buffer map failed\n");
            return false;
        }
        if (!m_constantRings[i].Attach(m_constantMapped[i], m_constantBuffers[i]->GetGPUVirtualAddress(),
                                       CONSTANT_RING_BYTES_PER_FRAME)) {
            printf("Renderer: constant ring attach failed (GPU address not 256-byte aligned?)\n");
            return false;
        }
    }

    printf("Renderer: constant ring ready (%llu KB per frame)\n",
           static_cast<unsigned long long>(CONSTANT_RING_BYTES_PER_FRAME / 1024));
    return true;
}

void D3D12Renderer::ReportConstantOverflow() {
    if (m_constantOverflowWarned) return;
    m_constantOverflowWarned = true;
    printf("Renderer: constant ring full (%llu KB this frame) - remaining draws skipped\n",
           static_cast<unsigned long long>(CONSTANT_RING_BYTES_PER_FRAME / 1024));
}

bool D3D12Renderer::EnsureFrameConstants() {
    if (!m_currentList) return false;
    if (m_frameConstantsAddress != 0) return true;

    nox::render::FrameConstants frame = nox::render::MakeFrameConstants(m_viewMatrix, m_projMatrix);
    nox::render::ApplyLighting(frame, m_lighting);
    frame.viewMode = static_cast<uint32_t>(m_viewMode);

    // The point lights first: culling them against this view sets the count
    // the frame constants carry. Never an empty allocation, so t1 always
    // points at valid memory even with no lights (the shader reads none).
    nox::render::GpuPointLight lights[nox::render::kMaxPointLightsPerView];
    const uint32_t lightCount = nox::render::BuildPointLights(frame, m_lighting, lights);
    const uint64_t lightBytes = sizeof(nox::render::GpuPointLight) * (lightCount > 0 ? lightCount : 1);

    nox::render::UploadRing&           ring        = m_constantRings[m_frameIndex];
    const nox::render::RingAllocation  lightsAlloc = ring.Allocate(lightBytes);
    const nox::render::RingAllocation  frameAlloc  = ring.Push(frame);
    if (!lightsAlloc.IsValid() || !frameAlloc.IsValid()) {
        ReportConstantOverflow();
        return false;
    }
    if (lightCount > 0) std::memcpy(lightsAlloc.cpu, lights, sizeof(nox::render::GpuPointLight) * lightCount);
    else std::memset(lightsAlloc.cpu, 0, lightBytes);

    m_pointLightsAddress    = lightsAlloc.gpu;
    m_frameConstantsAddress = frameAlloc.gpu;
    return true;
}

D3D12_GPU_VIRTUAL_ADDRESS D3D12Renderer::PushDrawConstants(const mat4& worldMatrix, const Material& material) {
    const nox::render::RingAllocation a =
        m_constantRings[m_frameIndex].Push(nox::render::MakeDrawConstants(worldMatrix, material));
    if (!a.IsValid()) {
        ReportConstantOverflow();
        return 0;
    }
    return a.gpu;
}

// ── Mesh pipelines ─────────────────────────────────────────────────────────

bool D3D12Renderer::CreateMeshPipeline() {
    // ── Root signature ─────────────────────────────────────────────────────
    // Slot 0: root CBV b0 — FrameConstants (camera), vertex + pixel
    // Slot 1: descriptor table — t0, base colour texture, pixel-only
    // Slot 2: root CBV b1 — DrawConstants (world, normal matrix, material factors), vertex + pixel
    // Slot 3: root SRV t5 — the view's point lights (StructuredBuffer), pixel-only
    // Slots 4-7: descriptor tables — t1 metallic-roughness, t2 normal, t3
    //            occlusion, t4 emissive, pixel-only
    // Slot 8: root CBV b2 — ShadowConstants, pixel-only (Shadows step 4)
    // Slot 9: descriptor table — t6, the shadow map array, pixel-only
    // Slot 10: root SRV t7 — a skinned draw's joint matrices, vertex-only
    //          (Skeletal animation step 4)
    // Slot 11: root CBV b3 — EnvironmentConstants, pixel-only (HDR environment maps, step 3b)
    // Slots 12-13: descriptor tables — t8 the environment cube, t9 the BRDF LUT, pixel-only
    // Each texture table points at that texture's own SRV in the texture
    // heap: no per-draw descriptor copies. Total DWORD cost: 2 + 1 + 2 + 2 +
    // 4 + 2 + 1 + 2 + 2 + 1 + 1 = 20 (limit: 64). Root CBVs point straight into the upload ring, so no
    // descriptors are needed for constants. The slot numbers predate PBR
    // step 3 (0-3), so the new tables go after them.
    D3D12_ROOT_PARAMETER root_params[kMeshRootParams] = {};

    root_params[kMeshSlotFrame].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[kMeshSlotFrame].Descriptor.ShaderRegister = 0; // b0
    root_params[kMeshSlotFrame].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotFrame].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

    // One single-SRV range per texture slot: t0-t4
    D3D12_DESCRIPTOR_RANGE srv_ranges[5] = {};
    for (UINT i = 0; i < 5; ++i) {
        srv_ranges[i].RangeType                         = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srv_ranges[i].NumDescriptors                    = 1;
        srv_ranges[i].BaseShaderRegister                = i;
        srv_ranges[i].RegisterSpace                     = 0;
        srv_ranges[i].OffsetInDescriptorsFromTableStart = 0;
    }
    const UINT textureSlots[5] = {kMeshSlotTexture, kMeshSlotMetalRough, kMeshSlotNormal, kMeshSlotOcclusion,
                                  kMeshSlotEmissive};
    for (UINT i = 0; i < 5; ++i) {
        D3D12_ROOT_PARAMETER& param               = root_params[textureSlots[i]];
        param.ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable.NumDescriptorRanges = 1;
        param.DescriptorTable.pDescriptorRanges   = &srv_ranges[i];
        param.ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;
    }

    root_params[kMeshSlotDraw].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[kMeshSlotDraw].Descriptor.ShaderRegister = 1; // b1
    root_params[kMeshSlotDraw].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotDraw].ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

    // A root SRV, like the CBVs: points straight into the upload ring (a
    // StructuredBuffer needs no descriptor this way). t5: t0-t4 are the
    // material's textures
    root_params[kMeshSlotLights].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_SRV;
    root_params[kMeshSlotLights].Descriptor.ShaderRegister = 5; // t5
    root_params[kMeshSlotLights].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotLights].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;

    // Shadows step 4: the receivers' constants (b2) and the shadow map (t6).
    // Bound once per view for the shading pass (BindShadowReceiving); the
    // depth, shadow and outline pipelines don't read them
    root_params[kMeshSlotShadow].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[kMeshSlotShadow].Descriptor.ShaderRegister = 2; // b2
    root_params[kMeshSlotShadow].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotShadow].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_DESCRIPTOR_RANGE shadow_range            = {};
    shadow_range.RangeType                         = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    shadow_range.NumDescriptors                    = 1;
    shadow_range.BaseShaderRegister                = 6; // t6
    shadow_range.RegisterSpace                     = 0;
    shadow_range.OffsetInDescriptorsFromTableStart = 0;
    root_params[kMeshSlotShadowMap].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    root_params[kMeshSlotShadowMap].DescriptorTable.NumDescriptorRanges = 1;
    root_params[kMeshSlotShadowMap].DescriptorTable.pDescriptorRanges   = &shadow_range;
    root_params[kMeshSlotShadowMap].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;

    // Skeletal animation step 4: the joint matrices, a root SRV into the
    // upload ring like the point lights. Only the NOX_SKINNED vertex shader
    // reads it
    root_params[kMeshSlotJoints].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_SRV;
    root_params[kMeshSlotJoints].Descriptor.ShaderRegister = 7; // t7
    root_params[kMeshSlotJoints].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotJoints].ShaderVisibility          = D3D12_SHADER_VISIBILITY_VERTEX;


    // HDR environment maps (step 3b): the Environment constants (b3), the
    // cube (t8) and the BRDF LUT (t9). Bound once per view with the shadows
    // (BindEnvironment); only PSMain reads them
    root_params[kMeshSlotEnvironment].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    root_params[kMeshSlotEnvironment].Descriptor.ShaderRegister = 3; // b3
    root_params[kMeshSlotEnvironment].Descriptor.RegisterSpace  = 0;
    root_params[kMeshSlotEnvironment].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_DESCRIPTOR_RANGE env_ranges[2] = {};
    for (UINT i = 0; i < 2; ++i) {
        env_ranges[i].RangeType                         = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        env_ranges[i].NumDescriptors                    = 1;
        env_ranges[i].BaseShaderRegister                = 8 + i; // t8, t9
        env_ranges[i].RegisterSpace                     = 0;
        env_ranges[i].OffsetInDescriptorsFromTableStart = 0;
    }
    const UINT envSlots[2] = {kMeshSlotEnvCube, kMeshSlotBrdfLut};
    for (UINT i = 0; i < 2; ++i) {
        D3D12_ROOT_PARAMETER& param               = root_params[envSlots[i]];
        param.ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable.NumDescriptorRanges = 1;
        param.DescriptorTable.pDescriptorRanges   = &env_ranges[i];
        param.ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;
    }

    // Static samplers. s0: anisotropic wrap, sharp textures at grazing
    // angles now that every texture has mips (PBR step 1). s1: the shadow
    // map's comparison sampler (Shadows step 4): bilinear PCF (each lookup
    // compares four texels and blends the results), LESS_EQUAL (lit when the
    // pixel is no further from the light than the stored depth), and outside
    // the map the white border reads as lit
    D3D12_STATIC_SAMPLER_DESC  samplers[3] = {};
    D3D12_STATIC_SAMPLER_DESC& sampler     = samplers[0];
    sampler.Filter           = D3D12_FILTER_ANISOTROPIC;
    sampler.AddressU         = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressV         = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.AddressW         = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    sampler.MipLODBias       = 0.f;
    sampler.MaxAnisotropy    = 8;
    sampler.ComparisonFunc   = D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MinLOD           = 0.f;
    sampler.MaxLOD           = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister   = 0; // s0
    sampler.RegisterSpace    = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC& shadowSampler = samplers[1];
    shadowSampler.Filter           = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    shadowSampler.AddressU         = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    shadowSampler.AddressV         = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    shadowSampler.AddressW         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; // the slice index
    shadowSampler.MipLODBias       = 0.f;
    shadowSampler.MaxAnisotropy    = 1;
    shadowSampler.ComparisonFunc   = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    shadowSampler.BorderColor      = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    shadowSampler.MinLOD           = 0.f;
    shadowSampler.MaxLOD           = 0.f;
    shadowSampler.ShaderRegister   = 1; // s1
    shadowSampler.RegisterSpace    = 0;
    shadowSampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;


    // s2: trilinear clamp for the environment cube (the roughness picks a
    // mip between two) and the BRDF LUT (texel-centre bilinear, edges clamped,
    // as BrdfLut::Sample on the CPU)
    D3D12_STATIC_SAMPLER_DESC& envSampler = samplers[2];
    envSampler.Filter           = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    envSampler.AddressU         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    envSampler.AddressV         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    envSampler.AddressW         = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    envSampler.MipLODBias       = 0.f;
    envSampler.MaxAnisotropy    = 1;
    envSampler.ComparisonFunc   = D3D12_COMPARISON_FUNC_ALWAYS;
    envSampler.MinLOD           = 0.f;
    envSampler.MaxLOD           = D3D12_FLOAT32_MAX;
    envSampler.ShaderRegister   = 2; // s2
    envSampler.RegisterSpace    = 0;
    envSampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC rs_desc = {};
    rs_desc.NumParameters     = _countof(root_params);
    rs_desc.pParameters       = root_params;
    rs_desc.NumStaticSamplers = _countof(samplers);
    rs_desc.pStaticSamplers   = samplers;
    rs_desc.Flags             = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> rs_blob, rs_error;
    if (FAILED(D3D12SerializeRootSignature(&rs_desc, D3D_ROOT_SIGNATURE_VERSION_1, &rs_blob, &rs_error))) {
        if (rs_error) printf("Renderer: RS serialise error: %s\n", static_cast<char*>(rs_error->GetBufferPointer()));
        return false;
    }

    if (FAILED(m_device->CreateRootSignature(0, rs_blob->GetBufferPointer(),
        rs_blob->GetBufferSize(), IID_PPV_ARGS(&m_rootSignature)))) {
        printf("Renderer: CreateRootSignature failed\n");
        return false;
    }

    // ── Compile shaders from file ──────────────────────────────────────────
    // mesh_shader.hlsl lives next to the renderer DLL in the bin directory,
    // and is looked up there by absolute path (not via the working directory).
    // Compiled at runtime, so the shader can be edited without rebuilding the
    // DLL. Its #include "color_common.hlsl" resolves next to the DLL too
    // (CMake copies every .hlsl there); CompileShaderFile strips any BOM.
    ComPtr<ID3DBlob> vs_blob, ps_blob, err_blob;

    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "VSMain", "vs_5_0", &vs_blob, &err_blob))) {
        if (err_blob) printf("Renderer: VS compile error: %s\n", static_cast<char*>(err_blob->GetBufferPointer()));
        else printf("Renderer: %ls not found\n", PathNextToRenderer(L"mesh_shader.hlsl").c_str());
        return false;
    }
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSMain", "ps_5_0", &ps_blob, &err_blob))) {
        if (err_blob) printf("Renderer: PS compile error: %s\n", static_cast<char*>(err_blob->GetBufferPointer()));
        return false;
    }

    // ── Skinned vertex shader (Skeletal animation step 4) ──────────────────
    // VSMain with NOX_SKINNED: the skin stream in slot 1, joints in t7. Not
    // fatal: without it every mesh draws in its bind pose
    {
        const D3D_SHADER_MACRO skinDefines[] = {{"NOX_SKINNED", "1"}, {nullptr, nullptr}};
        ComPtr<ID3DBlob>       skin_err;
        if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "VSMain", "vs_5_0", &m_meshSkinnedVS, &skin_err,
                                     skinDefines))) {
            printf("Renderer: skinned VS compile error: %s - skinned meshes draw in bind pose\n",
                   skin_err ? static_cast<char*>(skin_err->GetBufferPointer()) : "file not found");
            m_meshSkinnedVS.Reset();
        }
    }

    // ── Input layout matching Vertex struct ────────────────────────────────
    // position(12) + normal(12) + uv(8) + colour(4) + tangent(16) = 52 bytes
    // (kMeshInputLayout); the skinned twin adds the skin stream in slot 1
    static_assert(sizeof(Vertex) == 52, "kMeshInputLayout must match Vertex");
    static_assert(sizeof(NoxSkinVertex) == 8, "kSkinnedMeshInputLayout must match NoxSkinVertex");

    // ── Pipeline state object ──────────────────────────────────────────────
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso_desc = {};
    pso_desc.pRootSignature = m_rootSignature.Get();
    pso_desc.VS = {vs_blob->GetBufferPointer(), vs_blob->GetBufferSize()};
    pso_desc.PS = {ps_blob->GetBufferPointer(), ps_blob->GetBufferSize()};
    pso_desc.InputLayout = {kMeshInputLayout, _countof(kMeshInputLayout)};
    m_meshVS = vs_blob; // the outline mask PSOs reuse it
    pso_desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso_desc.NumRenderTargets = 1;
    pso_desc.RTVFormats[0] = HDR_FORMAT; // linear scene colour; the tonemap pass makes it displayable
    pso_desc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso_desc.SampleMask = UINT_MAX;
    pso_desc.SampleDesc = {1, 0};

    // Default rasterizer
    pso_desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso_desc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    pso_desc.RasterizerState.FrontCounterClockwise = TRUE;
    pso_desc.RasterizerState.DepthClipEnable = TRUE;

    // Default blend — opaque
    pso_desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

    // Depth test — standard less-equal, write enabled
    pso_desc.DepthStencilState.DepthEnable = TRUE;
    pso_desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso_desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;

    if (FAILED(m_device->CreateGraphicsPipelineState(&pso_desc, IID_PPV_ARGS(&m_meshPSO)))) {
        printf("Renderer: CreateGraphicsPipelineState failed\n");
        return false;
    }
    m_meshSkinnedPSO = CreateSkinnedVariant(pso_desc, "mesh");

    // ── Masked pipeline (PBR step 7): the same state, PSMain with the alpha
    // test. Only Mask materials use it, so opaque draws keep early depth
    // testing. Without it, Mask materials draw as opaque (logged here)
    {
        const D3D_SHADER_MACRO maskDefines[] = {{"NOX_ALPHA_MASK", "1"}, {nullptr, nullptr}};
        ComPtr<ID3DBlob>       masked_ps, masked_err;
        if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSMain", "ps_5_0", &masked_ps, &masked_err, maskDefines))) {
            printf("Renderer: masked PS compile error: %s - Mask materials draw as opaque\n",
                   masked_err ? static_cast<char*>(masked_err->GetBufferPointer()) : "file not found");
        } else {
            pso_desc.PS = {masked_ps->GetBufferPointer(), masked_ps->GetBufferSize()};
            if (FAILED(m_device->CreateGraphicsPipelineState(&pso_desc, IID_PPV_ARGS(&m_meshMaskedPSO))))
                printf("Renderer: masked mesh pipeline failed - Mask materials draw as opaque\n");
            else
                m_meshMaskedSkinnedPSO = CreateSkinnedVariant(pso_desc, "masked mesh");
        }
    }

    printf("Renderer: mesh pipeline ready\n");
    return true;
}

bool D3D12Renderer::CreateDepthPrepassPipelines() {
    if (!m_meshVS || !m_rootSignature) return false;

    // The mesh pipeline's state, VS bytecode and input layout: bit-identical
    // depth in both passes is what makes EQUAL exact
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
    pso.pRootSignature        = m_rootSignature.Get();
    pso.VS                    = {m_meshVS->GetBufferPointer(), m_meshVS->GetBufferSize()};
    pso.InputLayout           = {kMeshInputLayout, _countof(kMeshInputLayout)};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.DSVFormat             = DXGI_FORMAT_D32_FLOAT;
    pso.SampleMask            = UINT_MAX;
    pso.SampleDesc            = {1, 0};
    pso.RasterizerState.FillMode              = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode              = D3D12_CULL_MODE_BACK; // same as the mesh pass
    pso.RasterizerState.FrontCounterClockwise = TRUE;
    pso.RasterizerState.DepthClipEnable       = TRUE;
    pso.DepthStencilState.DepthEnable    = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_LESS_EQUAL;

    // ── Depth opaque: no pixel shader, no colour target ────────────────────
    pso.NumRenderTargets = 0;
    pso.RTVFormats[0]    = DXGI_FORMAT_UNKNOWN;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_depthOpaquePSO)))) {
        printf("Renderer: depth prepass opaque PSO failed\n");
        return false;
    }
    m_depthOpaqueSkinnedPSO = CreateSkinnedVariant(pso, "depth prepass opaque");

    // ── Depth masked: PSDepthMask clips the cut-out pixels ─────────────────
    ComPtr<ID3DBlob> mask_ps, err;
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSDepthMask", "ps_5_0", &mask_ps, &err))) {
        printf("Renderer: PSDepthMask compile error: %s\n",
               err ? static_cast<char*>(err->GetBufferPointer()) : "file not found");
        m_depthOpaquePSO.Reset();
        return false;
    }
    pso.PS = {mask_ps->GetBufferPointer(), mask_ps->GetBufferSize()};
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_depthMaskedPSO)))) {
        printf("Renderer: depth prepass masked PSO failed\n");
        m_depthOpaquePSO.Reset();
        return false;
    }
    m_depthMaskedSkinnedPSO = CreateSkinnedVariant(pso, "depth prepass masked");

    // ── Shading after the prepass: PSMain without the clip, EQUAL, no write ─
    // A Mask material's cut-out pixels wrote no depth, so they fail EQUAL:
    // no clip needed, and the GPU keeps early depth testing for every draw
    ComPtr<ID3DBlob> ps;
    if (FAILED(CompileShaderFile(L"mesh_shader.hlsl", "PSMain", "ps_5_0", &ps, &err))) {
        printf("Renderer: prepass shading PS compile error: %s\n",
               err ? static_cast<char*>(err->GetBufferPointer()) : "file not found");
        m_depthOpaquePSO.Reset();
        m_depthMaskedPSO.Reset();
        return false;
    }
    pso.PS                               = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pso.NumRenderTargets                 = 1;
    pso.RTVFormats[0]                    = HDR_FORMAT;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.DepthStencilState.DepthFunc      = D3D12_COMPARISON_FUNC_EQUAL;
    if (FAILED(m_device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&m_meshEqualPSO)))) {
        printf("Renderer: prepass shading PSO failed\n");
        m_depthOpaquePSO.Reset();
        m_depthMaskedPSO.Reset();
        return false;
    }
    m_meshEqualSkinnedPSO = CreateSkinnedVariant(pso, "prepass shading");

    printf("Renderer: depth prepass ready\n");
    return true;
}

// ── Skinned pipelines (Skeletal animation step 4) ──────────────────────────

ComPtr<ID3D12PipelineState> D3D12Renderer::CreateSkinnedVariant(D3D12_GRAPHICS_PIPELINE_STATE_DESC desc,
                                                                const char* name) {
    if (!m_meshSkinnedVS) return nullptr; // logged when it failed to compile
    desc.VS          = {m_meshSkinnedVS->GetBufferPointer(), m_meshSkinnedVS->GetBufferSize()};
    desc.InputLayout = {kSkinnedMeshInputLayout, _countof(kSkinnedMeshInputLayout)};

    ComPtr<ID3D12PipelineState> pso;
    if (FAILED(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pso)))) {
        printf("Renderer: skinned %s PSO failed - skinned meshes draw in bind pose there\n", name);
        return nullptr;
    }
    return pso;
}

bool D3D12Renderer::DrawsSkinned(const nox::render::MeshDrawItem& item) const {
    return item.joints != 0 && m_meshSkinnedVS && item.mesh < MAX_MESHES && m_meshes[item.mesh].Skinned();
}

void D3D12Renderer::BindMeshForItem(ID3D12GraphicsCommandList* list, const nox::render::MeshDrawItem& item,
                                    const bool skinned) const {
    const GPUMesh& gm = m_meshes[item.mesh];
    if (skinned) {
        const D3D12_VERTEX_BUFFER_VIEW streams[2] = {gm.vbv, gm.skinVbv};
        list->IASetVertexBuffers(0, 2, streams);
    } else {
        list->IASetVertexBuffers(0, 1, &gm.vbv);
    }
    list->IASetIndexBuffer(&gm.ibv);
    // Every root parameter must hold a valid address at draw time; a static
    // draw's VS never reads t7, so its own draw constants stand in
    list->SetGraphicsRootShaderResourceView(kMeshSlotJoints, item.joints != 0 ? item.joints : item.drawConstants);
}

// ── View state: camera, lighting, view mode ────────────────────────────────

void D3D12Renderer::SetCamera(const mat4& view, const mat4& proj) {
    m_viewMatrix = view;
    m_projMatrix = proj;
    m_culler.SetViewProj(Math::MatMul(view, proj)); // the frustum DrawMesh culls against
    // A new camera means new FrameConstants and new shadow cascades for the draws that follow
    m_frameConstantsAddress = 0;
    m_shadowCascadesDirty   = true;
}

void D3D12Renderer::SetLighting(const SceneLighting& lighting) {
    // Copied: the caller's point-light array only lives for the call
    m_pointLights.assign(lighting.pointLights,
                         lighting.pointLights ? lighting.pointLights + lighting.pointLightCount : lighting.pointLights);
    m_lighting                 = lighting;
    m_lighting.pointLights     = m_pointLights.empty() ? nullptr : m_pointLights.data();
    m_lighting.pointLightCount = static_cast<uint32_t>(m_pointLights.size());

    // Exposure drives this view's tonemap (clamped like nox.Environment's
    // field; NaN falls back to 0 EV)
    const float ev = lighting.exposure;
    m_exposureEV   = !(ev == ev) ? 0.f : (ev < -16.f ? -16.f : (ev > 16.f ? 16.f : ev));

    // New lighting means new FrameConstants (and cascades: the light may have
    // turned) for the draws that follow
    m_frameConstantsAddress = 0;
    m_shadowCascadesDirty   = true;
}

void D3D12Renderer::SetViewMode(const ViewMode mode) {
    if (!m_currentList || static_cast<uint32_t>(mode) >= kViewModeCount) return;
    if (mode == m_viewMode) return;
    m_viewMode = mode;
    // The mode is in FrameConstants: the draws that follow get new ones
    m_frameConstantsAddress = 0;
}

// ── DrawMesh and the mesh queue ────────────────────────────────────────────

void D3D12Renderer::DrawMesh(MeshHandle mesh, const mat4& worldMatrix, const Material& material,
                             const MeshRange range, const bool castShadows, const mat4* joints,
                             const uint32_t jointCount) {
    if (mesh == INVALID_MESH || mesh >= MAX_MESHES || !m_meshes[mesh].alive || m_meshes[mesh].pendingDestroy) return;
    if (!m_rootSignature || !m_meshPSO || !m_currentList) return; // outside BeginView/EndView

    // The scene phase is over once an overlay was drawn: the HDR target has
    // already been tonemapped, so a mesh drawn now would never be seen
    if (m_viewTonemapped) {
        if (!m_lateMeshWarned) {
            printf("Renderer: DrawMesh after an overlay in view %u - dropped (draw meshes before "
                   "DrawOutline / DrawDebugLines / DrawDebugText)\n", m_currentView);
            m_lateMeshWarned = true;
        }
        return;
    }

    const GPUMesh& gm = m_meshes[mesh];

    // The submesh to draw (glTF import step 3): the whole mesh by default; a
    // range past the last index draws nothing (checked without overflow)
    const uint32_t firstIndex = range.indexCount == 0 ? 0 : range.firstIndex;
    const uint32_t indexCount = range.indexCount == 0 ? gm.indexCount : range.indexCount;
    if (firstIndex > gm.indexCount || indexCount > gm.indexCount - firstIndex) return;

    // Frustum culling decides camera visibility (and the culling stats keep
    // meaning exactly that). A mesh outside the camera may still cast a shadow
    // into what the camera sees (Shadows step 3): it is tested against each
    // cascade's caster volume (the cascade's box stretched towards the light)
    // and queued for the shadow pass only. Neither: nothing written or queued.
    //
    // Skeletal animation step 4: a skinned draw (joints, and a mesh with a
    // skin stream) is culled with the bounds of its pose (SkinnedBounds),
    // since an arm swung out leaves the bind-pose box
    const bool skinned = joints && jointCount > 0 && jointCount <= MAX_SKIN_JOINTS && gm.Skinned();
    vec3       boundsMin = gm.boundsMin, boundsMax = gm.boundsMax;
    if (skinned) nox::render::SkinnedBounds(gm.boundsMin, gm.boundsMax, joints, jointCount, &boundsMin, &boundsMax);

    const bool     visible    = m_culler.ShouldDraw(boundsMin, boundsMax, worldMatrix);
    const uint32_t casterMask = castShadows && ShadowsActiveForView()
                                    ? nox::render::CascadeCasterMask(m_shadowCascades, boundsMin, boundsMax,
                                                                     worldMatrix)
                                    : 0u;
    if (nox::render::ClassifyDraw(visible, casterMask) == nox::render::DrawQueueing::Skip) return;

    if (!EnsureFrameConstants()) return; // ring full (logged)

    const D3D12_GPU_VIRTUAL_ADDRESS drawConstants = PushDrawConstants(worldMatrix, material);
    if (drawConstants == 0) return; // ring full (logged)

    // The joint matrices, copied into the ring: one StructuredBuffer per
    // draw (t7), read by every pass that draws it this frame
    D3D12_GPU_VIRTUAL_ADDRESS jointsAddress = 0;
    if (skinned) {
        const uint64_t                    bytes = sizeof(mat4) * jointCount;
        const nox::render::RingAllocation a     = m_constantRings[m_frameIndex].Allocate(bytes);
        if (!a.IsValid()) {
            ReportConstantOverflow();
            return;
        }
        std::memcpy(a.cpu, joints, bytes);
        jointsAddress = a.gpu;
    }

    // Recorded when the scene phase ends (RecordMeshQueue), with the frame
    // constants this draw saw: a later SetCamera / SetViewMode doesn't change it
    nox::render::MeshDrawItem item;
    item.mesh           = mesh;
    item.firstIndex     = firstIndex;
    item.indexCount     = indexCount;
    item.frameConstants = m_frameConstantsAddress;
    item.pointLights    = m_pointLightsAddress;
    item.drawConstants  = drawConstants;
    item.joints         = jointsAddress;
    item.material       = material;
    item.visible        = visible;
    item.shadowCascades = casterMask;
    m_meshQueue.Push(item);
}

void D3D12Renderer::RecordMeshQueue() {
    if (!m_currentList || m_meshQueue.Empty()) {
        m_meshQueue.Clear();
        return;
    }
    ID3D12GraphicsCommandList* list = m_currentList;

    // State every draw shares, set once for both passes
    list->SetGraphicsRootSignature(m_rootSignature.Get());
    ID3D12DescriptorHeap* heaps[] = {m_srvHeap.Get()};
    list->SetDescriptorHeaps(1, heaps);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // The shadow maps first (Shadows step 3): every cascade this view uses,
    // before the depth prepass. Leaves the HDR target, depth and viewport
    // bound as BeginView left them; does nothing without shadows
    RecordShadowPass();

    // What the shading pass reads to receive them (b2, t6). The depth prepass
    // doesn't read them, so binding once here covers both passes. Ring full:
    // this view draws no meshes this frame (logged once)
    if (!BindShadowReceiving() || !BindEnvironment()) {
        m_meshQueue.Clear();
        return;
    }

    // With the prepass: depth first (every visible pixel's depth is known),
    // then shading with EQUAL, so each pixel runs the light loop once
    // The depth pass binds no colour target (its PSOs have none), then the
    // HDR target goes back for shading, as BeginView left it
    const bool prepass = DepthPrepassActive();
    if (prepass) {
        const RenderView&                 v      = m_views[m_currentView];
        const D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv = v.hdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
        const D3D12_CPU_DESCRIPTOR_HANDLE dsv    = v.dsvHeap->GetCPUDescriptorHandleForHeapStart();
        list->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
        MarkPass(RenderPass::DepthPrepass);
        RecordMeshPass(true, true);
        MarkPass(RenderPass::Shading);
        list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
    }
    RecordMeshPass(false, prepass);

    m_meshQueue.Clear();
}

void D3D12Renderer::RecordMeshPass(const bool depthOnly, const bool prepass) {
    ID3D12GraphicsCommandList* list = m_currentList;

    // Only what changes between draws is set again; root bindings survive a
    // PSO change (same root signature), so this pass starts from nothing bound
    ID3D12PipelineState*      boundPso    = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS boundFrame  = 0;
    D3D12_GPU_VIRTUAL_ADDRESS boundLights = 0;

    const nox::render::MeshDrawItem* items = m_meshQueue.Items();
    for (uint32_t i = 0; i < m_meshQueue.Count(); ++i) {
        const nox::render::MeshDrawItem& item = items[i];
        if (!item.visible) continue; // a shadow-only caster: the shadow pass drew it
        // Still alive: a mesh destroyed mid-frame stays alive until EndFrame
        // (pendingDestroy), so a draw queued before that still draws, as before
        if (item.mesh >= MAX_MESHES || !m_meshes[item.mesh].alive) continue;

        // The skinned twin when the draw is skinned and the twin exists. Only
        // then is the skin stream bound: the skinned PSOs need it in slot 1,
        // the static ones have no slot 1
        const bool skinned    = DrawsSkinned(item);
        bool       psoSkinned = false;
        auto pick = [&](const ComPtr<ID3D12PipelineState>& staticPso, const ComPtr<ID3D12PipelineState>& skinnedPso) {
            psoSkinned = skinned && skinnedPso;
            return PickPso(staticPso, skinnedPso, skinned);
        };
        ID3D12PipelineState* pso = nullptr;
        if (depthOnly) {
            pso = nox::render::DepthPipelineFor(item.material.alphaMode) == nox::render::DepthPipeline::Masked
                      ? pick(m_depthMaskedPSO, m_depthMaskedSkinnedPSO)
                      : pick(m_depthOpaquePSO, m_depthOpaqueSkinnedPSO);
        } else {
            switch (nox::render::ShadingPipelineFor(item.material.alphaMode, prepass)) {
                case nox::render::ShadingPipeline::Equal: pso = pick(m_meshEqualPSO, m_meshEqualSkinnedPSO); break;
                case nox::render::ShadingPipeline::Masked:
                    pso = m_meshMaskedPSO ? pick(m_meshMaskedPSO, m_meshMaskedSkinnedPSO)
                                          : pick(m_meshPSO, m_meshSkinnedPSO);
                    break;
                default: pso = pick(m_meshPSO, m_meshSkinnedPSO); break;
            }
        }
        if (pso != boundPso) {
            list->SetPipelineState(pso);
            boundPso = pso;
        }
        if (item.frameConstants != boundFrame) {
            list->SetGraphicsRootConstantBufferView(kMeshSlotFrame, item.frameConstants);
            boundFrame = item.frameConstants;
        }
        if (item.pointLights != boundLights) {
            list->SetGraphicsRootShaderResourceView(kMeshSlotLights, item.pointLights);
            boundLights = item.pointLights;
        }
        list->SetGraphicsRootConstantBufferView(kMeshSlotDraw, item.drawConstants);
        // The depth pass reads only the base colour alpha (PSDepthMask), but
        // every table is bound either way: a table left unset is invalid
        BindMaterialTextures(list, &item.material);

        // Per draw: two draws of one mesh may have different joints
        BindMeshForItem(list, item, psoSkinned);
        ++m_drawCalls;
        list->DrawIndexedInstanced(item.indexCount, 1, item.firstIndex, 0, 0);
    }
}