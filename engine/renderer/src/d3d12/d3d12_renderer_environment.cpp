#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include "environment_constants.hpp"
#include "ibl_math.hpp"
#include "nox_env.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

// ── d3d12_renderer_environment.cpp ─────────────────────────────────────────
// HDR environment maps and sky, step 3b: environment cubes on the GPU, the
// BRDF lookup table, and binding both (plus the Environment constants, b3)
// for a view's shading pass.
//
// Heap slots (d3d12_renderer_types.hpp): one cube SRV per environment at
// ENVIRONMENT_SLOT_BASE + handle, a null cube SRV at ENVIRONMENT_NULL_SLOT
// (bound when the view has no environment, so t8 is always valid), and the
// LUT at BRDF_LUT_SLOT.

using namespace nox::render::d3d12;

namespace {
    // Fewer samples than the CPU reference (kBrdfLutSamples = 512): built at
    // every Init, and 256 is within 1e-3 of it at 128x128
    constexpr uint32_t kBrdfLutRuntimeSamples = 256;
} // namespace

// ── Descriptor slots ───────────────────────────────────────────────────────

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::SrvCpu(const uint32_t slot) const {
    D3D12_CPU_DESCRIPTOR_HANDLE handle = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(slot) * m_srvDescriptorSize;
    return handle;
}

D3D12_GPU_DESCRIPTOR_HANDLE D3D12Renderer::SrvGpu(const uint32_t slot) const {
    D3D12_GPU_DESCRIPTOR_HANDLE handle = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<UINT64>(slot) * m_srvDescriptorSize;
    return handle;
}

// ── BRDF LUT and the null cube (once, at Init) ─────────────────────────────

bool D3D12Renderer::CreateEnvironmentResources() {
    if (!m_srvHeap) return false;

    // A null cube SRV: what t8 reads without an environment (the shader
    // never samples it then, but the table must point at a valid descriptor)
    D3D12_SHADER_RESOURCE_VIEW_DESC nullCube = {};
    nullCube.Format                          = DXGI_FORMAT_R11G11B10_FLOAT;
    nullCube.ViewDimension                   = D3D12_SRV_DIMENSION_TEXTURECUBE;
    nullCube.Shader4ComponentMapping         = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    nullCube.TextureCube.MipLevels           = 1;
    m_device->CreateShaderResourceView(nullptr, &nullCube, SrvCpu(ENVIRONMENT_NULL_SLOT));

    // A null 2D SRV in the LUT's slot first, so t9 stays valid if the LUT fails
    D3D12_SHADER_RESOURCE_VIEW_DESC null2d = {};
    null2d.Format                          = DXGI_FORMAT_R32G32_FLOAT;
    null2d.ViewDimension                   = D3D12_SRV_DIMENSION_TEXTURE2D;
    null2d.Shader4ComponentMapping         = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    null2d.Texture2D.MipLevels             = 1;
    m_device->CreateShaderResourceView(nullptr, &null2d, SrvCpu(BRDF_LUT_SLOT));

    // The split-sum LUT (ibl_math.hpp): (scale, bias) per texel, N.V across,
    // roughness down, as the shader samples it
    const nox::render::BrdfLut lut = nox::render::GenerateBrdfLut(nox::render::kBrdfLutSize, kBrdfLutRuntimeSamples);
    if (lut.size == 0 || lut.rg.size() < static_cast<size_t>(lut.size) * lut.size * 2) {
        printf("Renderer: BRDF LUT generation failed\n");
        return false;
    }
    m_brdfLut = UploadTexture2D(reinterpret_cast<const uint8_t*>(lut.rg.data()), lut.size, lut.size,
                                DXGI_FORMAT_R32G32_FLOAT, 8, 1);
    if (!m_brdfLut) {
        printf("Renderer: BRDF LUT upload failed\n");
        return false;
    }
    m_brdfLut->SetName(L"BrdfLut");

    m_device->CreateShaderResourceView(m_brdfLut.Get(), &null2d, SrvCpu(BRDF_LUT_SLOT)); // same view, real resource

    printf("Renderer: BRDF LUT ready (%ux%u)\n", lut.size, lut.size);
    return true;
}

// ── Environments ───────────────────────────────────────────────────────────

EnvironmentHandle D3D12Renderer::UploadEnvironment(const EnvironmentData& data) {
    if (!m_device || !m_srvHeap || !data.texels) return INVALID_ENVIRONMENT;
    if (!NoxEnvIsValidFaceSize(data.faceSize) || data.mipCount != NoxEnvMipCount(data.faceSize))
        return INVALID_ENVIRONMENT;

    uint32_t slot = INVALID_ENVIRONMENT;
    for (uint32_t i = 0; i < MAX_ENVIRONMENTS; ++i) {
        if (!m_environments[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot == INVALID_ENVIRONMENT) {
        printf("Renderer: UploadEnvironment - environment pool full (%u slots)\n", MAX_ENVIRONMENTS);
        return INVALID_ENVIRONMENT;
    }

    // ── The cube: a 6-slice array, every mip ───────────────────────────────
    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type                  = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension           = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width               = data.faceSize;
    desc.Height              = data.faceSize;
    desc.DepthOrArraySize    = NOX_ENV_FACE_COUNT;
    desc.MipLevels           = static_cast<UINT16>(data.mipCount);
    desc.Format              = DXGI_FORMAT_R11G11B10_FLOAT;
    desc.SampleDesc          = {1, 0};
    desc.Layout              = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    ComPtr<ID3D12Resource> cube;
    if (FAILED(m_device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&cube)))) {
        printf("Renderer: environment CreateCommittedResource failed (%u, %u mips)\n", data.faceSize, data.mipCount);
        return INVALID_ENVIRONMENT;
    }
    cube->SetName(L"EnvironmentCube");

    // Subresource face * mipCount + mip: the .noxenv order exactly
    const UINT subresources = NOX_ENV_FACE_COUNT * data.mipCount;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(subresources);
    std::vector<UINT>                               rowCounts(subresources);
    std::vector<UINT64>                             rowBytes(subresources);
    UINT64                                          uploadBytes = 0;
    m_device->GetCopyableFootprints(&desc, 0, subresources, 0, footprints.data(), rowCounts.data(), rowBytes.data(),
                                    &uploadBytes);

    D3D12_HEAP_PROPERTIES uploadHeap = {};
    uploadHeap.Type                  = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC bufDesc      = {};
    bufDesc.Dimension                = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width                    = uploadBytes;
    bufDesc.Height                   = 1;
    bufDesc.DepthOrArraySize         = 1;
    bufDesc.MipLevels                = 1;
    bufDesc.SampleDesc               = {1, 0};
    bufDesc.Layout                   = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> uploadBuf;
    if (FAILED(m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                                                 D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                 IID_PPV_ARGS(&uploadBuf)))) {
        printf("Renderer: environment upload buffer failed\n");
        return INVALID_ENVIRONMENT;
    }

    void*             mapped    = nullptr;
    const D3D12_RANGE readRange = {0, 0};
    if (FAILED(uploadBuf->Map(0, &readRange, &mapped))) {
        printf("Renderer: environment upload buffer map failed\n");
        return INVALID_ENVIRONMENT;
    }
    auto* dst = static_cast<uint8_t*>(mapped);
    for (uint32_t face = 0; face < NOX_ENV_FACE_COUNT; ++face) {
        for (uint32_t mip = 0; mip < data.mipCount; ++mip) {
            const uint32_t sub      = face * data.mipCount + mip;
            const uint32_t size     = NoxEnvMipSize(data.faceSize, mip);
            const uint64_t rowPitch = static_cast<uint64_t>(size) * 4;
            const auto*    src      = reinterpret_cast<const uint8_t*>(
                data.texels + NoxEnvTexelOffset(data.faceSize, data.mipCount, face, mip));
            // Row by row: the footprint's pitch is 256-byte aligned
            for (uint32_t row = 0; row < size; ++row)
                std::memcpy(dst + footprints[sub].Offset + static_cast<uint64_t>(row) * footprints[sub].Footprint.RowPitch,
                            src + row * rowPitch, rowPitch);
        }
    }
    uploadBuf->Unmap(0, nullptr);

    m_uploadAllocator->Reset();
    m_uploadList->Reset(m_uploadAllocator.Get(), nullptr);
    for (UINT sub = 0; sub < subresources; ++sub) {
        D3D12_TEXTURE_COPY_LOCATION to = {};
        to.pResource                   = cube.Get();
        to.Type                        = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.SubresourceIndex            = sub;

        D3D12_TEXTURE_COPY_LOCATION from = {};
        from.pResource                   = uploadBuf.Get();
        from.Type                        = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint             = footprints[sub];

        m_uploadList->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    }
    TransitionBarrier(m_uploadList.Get(), cube.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_uploadList->Close();
    ID3D12CommandList* lists[] = {m_uploadList.Get()};
    m_commandQueue->ExecuteCommandLists(1, lists);
    WaitForGPU();

    // ── Its cube SRV ───────────────────────────────────────────────────────
    D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
    srv.Format                          = DXGI_FORMAT_R11G11B10_FLOAT;
    srv.ViewDimension                   = D3D12_SRV_DIMENSION_TEXTURECUBE;
    srv.Shader4ComponentMapping         = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.TextureCube.MostDetailedMip     = 0;
    srv.TextureCube.MipLevels           = data.mipCount;
    m_device->CreateShaderResourceView(cube.Get(), &srv, SrvCpu(ENVIRONMENT_SLOT_BASE + slot));

    GPUEnvironment& e = m_environments[slot];
    e.resource        = std::move(cube);
    e.gpuHandle       = SrvGpu(ENVIRONMENT_SLOT_BASE + slot);
    std::memcpy(e.info.irradianceSh, data.irradianceSh, sizeof(e.info.irradianceSh));
    e.info.mipCount   = data.mipCount;
    e.alive           = true;
    e.pendingDestroy  = false;

    printf("Renderer: UploadEnvironment slot=%u %u^2 x6, %u mips\n", slot, data.faceSize, data.mipCount);
    return slot;
}

void D3D12Renderer::DestroyEnvironment(const EnvironmentHandle environment) {
    if (environment == INVALID_ENVIRONMENT || environment >= MAX_ENVIRONMENTS) return;
    GPUEnvironment& e = m_environments[environment];
    if (!e.alive) return;

    if (m_frameInFlight) {
        // Recorded lists may still sample it: free it at the end of EndFrame
        if (!e.pendingDestroy) {
            e.pendingDestroy = true;
            m_deferredEnvironmentDestroys.push_back(environment);
        }
        return;
    }

    WaitForGPU();
    e = {};
}

const GPUEnvironment* D3D12Renderer::ViewEnvironment() const {
    const EnvironmentHandle h = m_lighting.environment;
    if (h == INVALID_ENVIRONMENT || h >= MAX_ENVIRONMENTS) return nullptr;
    // A destroy requested this frame still draws, like a mesh's (pendingDestroy)
    return m_environments[h].alive ? &m_environments[h] : nullptr;
}

// ── Binding (once per view, with the shadows) ──────────────────────────────

bool D3D12Renderer::BindEnvironment() {
    const GPUEnvironment* env = m_brdfLut ? ViewEnvironment() : nullptr; // no LUT: no IBL
    const nox::render::EnvironmentConstants constants =
        nox::render::MakeEnvironmentConstants(m_lighting, env ? &env->info : nullptr);

    const nox::render::RingAllocation alloc = m_constantRings[m_frameIndex].Push(constants);
    if (!alloc.IsValid()) {
        ReportConstantOverflow();
        return false;
    }
    m_currentList->SetGraphicsRootConstantBufferView(kMeshSlotEnvironment, alloc.gpu);
    // Always valid descriptors: the cube or the null cube, and the LUT (a
    // null slot too if it failed: hasEnvironment is 0 then)
    m_currentList->SetGraphicsRootDescriptorTable(kMeshSlotEnvCube,
                                                  env ? env->gpuHandle : SrvGpu(ENVIRONMENT_NULL_SLOT));
    m_currentList->SetGraphicsRootDescriptorTable(kMeshSlotBrdfLut, SrvGpu(BRDF_LUT_SLOT));
    return true;
}