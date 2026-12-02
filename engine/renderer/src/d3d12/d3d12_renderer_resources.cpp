#include "d3d12_renderer.hpp"
#include "d3d12_renderer_internal.hpp"

#include <cstdio>
#include <cstring>

// ── d3d12_renderer_resources.cpp ───────────────────────────────────────────
// GPU resources the caller owns by handle: mesh and texture upload and
// destroy, the texture heap with its fallbacks, and binding a material's
// textures for the mesh root signature.

using namespace nox::render::d3d12;

// ── Buffer upload ──────────────────────────────────────────────────────────

ComPtr<ID3D12Resource> D3D12Renderer::UploadToGPU(const void* data, uint64_t byteSize,
                                                  D3D12_RESOURCE_STATES finalState) {
    // ── Create destination resource (DEFAULT heap) ─────────────────────────
    D3D12_HEAP_PROPERTIES default_heap = {};
    default_heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC buf_desc = {};
    buf_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buf_desc.Width = byteSize;
    buf_desc.Height = 1;
    buf_desc.DepthOrArraySize = 1;
    buf_desc.MipLevels = 1;
    buf_desc.SampleDesc = {1, 0};
    buf_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> dest;
    if (FAILED(m_device->CreateCommittedResource(
        &default_heap, D3D12_HEAP_FLAG_NONE, &buf_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&dest)
    ))) { return nullptr; }

    // ── Create upload resource (UPLOAD heap) ───────────────────────────────
    D3D12_HEAP_PROPERTIES upload_heap = {};
    upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;

    ComPtr<ID3D12Resource> upload;
    if (FAILED(m_device->CreateCommittedResource(
        &upload_heap, D3D12_HEAP_FLAG_NONE, &buf_desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)
    ))) { return nullptr; }

    // ── Copy CPU data into upload heap ─────────────────────────────────────
    void* mapped = nullptr;
    D3D12_RANGE read_range = {0, 0};
    upload->Map(0, &read_range, &mapped);
    memcpy(mapped, data, byteSize);
    upload->Unmap(0, nullptr);

    // ── Record copy command and flush synchronously ────────────────────────
    // Use the dedicated upload allocator — never touches per-frame allocators.
    m_uploadAllocator->Reset();
    m_uploadList->Reset(m_uploadAllocator.Get(), nullptr);

    m_uploadList->CopyResource(dest.Get(), upload.Get());

    TransitionBarrier(m_uploadList.Get(), dest.Get(), D3D12_RESOURCE_STATE_COPY_DEST, finalState);

    m_uploadList->Close();

    ID3D12CommandList* lists[] = {m_uploadList.Get()};
    m_commandQueue->ExecuteCommandLists(1, lists);
    WaitForGPU();

    // upload goes out of scope and is released — dest stays alive (returned)
    return dest;
}

// ── Meshes ─────────────────────────────────────────────────────────────────

MeshHandle D3D12Renderer::UploadMesh(const Vertex* vertices, uint32_t vertexCount, const uint32_t* indices,
                                     uint32_t indexCount, const NoxSkinVertex* skin) {
    if (!vertices || vertexCount == 0 || !indices || indexCount == 0) return INVALID_MESH;

    // Find a free slot
    uint32_t slot = INVALID_MESH;
    for (uint32_t i = 0; i < MAX_MESHES; ++i) {
        if (!m_meshes[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot == INVALID_MESH) {
        printf("Renderer: UploadMesh — mesh pool full (%u slots)\n", MAX_MESHES);
        return INVALID_MESH;
    }

    GPUMesh& mesh = m_meshes[slot];

    // ── Upload vertex buffer ───────────────────────────────────────────────
    const uint64_t vb_size = sizeof(Vertex) * vertexCount;
    mesh.vertexBuffer = UploadToGPU(vertices, vb_size, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    if (!mesh.vertexBuffer) {
        printf("Renderer: VB upload failed\n");
        return INVALID_MESH;
    }

    mesh.vbv.BufferLocation = mesh.vertexBuffer->GetGPUVirtualAddress();
    mesh.vbv.SizeInBytes = static_cast<UINT>(vb_size);
    mesh.vbv.StrideInBytes = sizeof(Vertex);

    // ── Upload index buffer ────────────────────────────────────────────────
    const uint64_t ib_size = sizeof(uint32_t) * indexCount;
    mesh.indexBuffer = UploadToGPU(indices, ib_size, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    if (!mesh.indexBuffer) {
        printf("Renderer: IB upload failed\n");
        mesh = {}; // release the already-uploaded vertex buffer — prevents a GPU resource leak
        return INVALID_MESH;
    }

    mesh.ibv.BufferLocation = mesh.indexBuffer->GetGPUVirtualAddress();
    mesh.ibv.SizeInBytes = static_cast<UINT>(ib_size);
    mesh.ibv.Format = DXGI_FORMAT_R32_UINT;

    mesh.indexCount = indexCount;

    // ── Skin stream (Skeletal animation step 4): a second vertex buffer,
    // read by the skinned pipelines. A static mesh has none
    if (skin) {
        const uint64_t skin_size = sizeof(NoxSkinVertex) * vertexCount;
        mesh.skinBuffer = UploadToGPU(skin, skin_size, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        if (!mesh.skinBuffer) {
            printf("Renderer: skin stream upload failed\n");
            mesh = {}; // releases the vertex and index buffers too
            return INVALID_MESH;
        }
        mesh.skinVbv.BufferLocation = mesh.skinBuffer->GetGPUVirtualAddress();
        mesh.skinVbv.SizeInBytes    = static_cast<UINT>(skin_size);
        mesh.skinVbv.StrideInBytes  = sizeof(NoxSkinVertex);
    }

    // Object-space bounds, for picking — computed here because this is the
    // one place every mesh's vertices pass through (loads and hot reloads)
    mesh.boundsMin = {vertices[0].position[0], vertices[0].position[1], vertices[0].position[2]};
    mesh.boundsMax = mesh.boundsMin;
    for (uint32_t v = 1; v < vertexCount; ++v) {
        const float* p = vertices[v].position;
        if (p[0] < mesh.boundsMin.x) mesh.boundsMin.x = p[0];
        if (p[1] < mesh.boundsMin.y) mesh.boundsMin.y = p[1];
        if (p[2] < mesh.boundsMin.z) mesh.boundsMin.z = p[2];
        if (p[0] > mesh.boundsMax.x) mesh.boundsMax.x = p[0];
        if (p[1] > mesh.boundsMax.y) mesh.boundsMax.y = p[1];
        if (p[2] > mesh.boundsMax.z) mesh.boundsMax.z = p[2];
    }

    mesh.alive = true;

    printf("Renderer: UploadMesh slot=%u verts=%u indices=%u%s\n", slot, vertexCount, indexCount,
           skin ? " skinned" : "");
    return slot;
}

void D3D12Renderer::DestroyMesh(MeshHandle mesh) {
    if (mesh == INVALID_MESH || mesh >= MAX_MESHES || !m_meshes[mesh].alive) return;

    if (m_frameInFlight) {
        // Recorded lists may still draw it: free it at the end of EndFrame
        if (!m_meshes[mesh].pendingDestroy) {
            m_meshes[mesh].pendingDestroy = true;
            m_deferredMeshDestroys.push_back(mesh);
        }
        return;
    }

    WaitForGPU();
    m_meshes[mesh] = {}; // releases ComPtrs and resets alive=false
}

bool D3D12Renderer::GetMeshBounds(const MeshHandle mesh, vec3* outMin, vec3* outMax) const {
    if (mesh == INVALID_MESH || mesh >= MAX_MESHES || !m_meshes[mesh].alive) return false;
    if (outMin) *outMin = m_meshes[mesh].boundsMin;
    if (outMax) *outMax = m_meshes[mesh].boundsMax;
    return true;
}

// ── Texture heap ───────────────────────────────────────────────────────────

bool D3D12Renderer::CreateTextureHeap() {
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.NumDescriptors = TEXTURE_HEAP_SIZE; // textures, one outline-mask SRV per view, the debug font atlas
    desc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&m_srvHeap)))) return false;
    m_srvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return true;
}

bool D3D12Renderer::CreateWhiteTexture() {
    // 1.0 is 1.0 in either colour space; linear skips the decode. The default
    // for base colour, metallic-roughness (factors pass through), occlusion
    // (none) and emissive (the colour and intensity alone)
    const uint8_t white[4] = {255, 255, 255, 255};
    m_whiteTexture = UploadTexture(white, 1, 1, false);

    // The empty normal map: (0.5, 0.5, 1) decodes to +Z in tangent space, the
    // vertex normal unchanged. 128 rather than 127.5: the 0.002 tilt is far
    // below anything visible, and the shader renormalises
    const uint8_t flat[4] = {128, 128, 255, 255};
    m_flatNormalTexture = UploadTexture(flat, 1, 1, false);
    return m_whiteTexture != INVALID_TEXTURE && m_flatNormalTexture != INVALID_TEXTURE;
}

D3D12_GPU_DESCRIPTOR_HANDLE D3D12Renderer::TextureOr(const TextureHandle texture, const TextureHandle fallback) const {
    if (texture != INVALID_TEXTURE && texture < MAX_TEXTURES && m_textures[texture].alive &&
        !m_textures[texture].pendingDestroy)
        return m_textures[texture].gpuHandle;
    return m_textures[fallback].gpuHandle;
}

void D3D12Renderer::BindMaterialTextures(ID3D12GraphicsCommandList* list, const Material* material) const {
    const Material none;
    const Material& m = material ? *material : none;
    list->SetGraphicsRootDescriptorTable(kMeshSlotTexture, TextureOr(m.texture, m_whiteTexture));
    list->SetGraphicsRootDescriptorTable(kMeshSlotMetalRough, TextureOr(m.metallicRoughnessTexture, m_whiteTexture));
    list->SetGraphicsRootDescriptorTable(kMeshSlotNormal, TextureOr(m.normalTexture, m_flatNormalTexture));
    list->SetGraphicsRootDescriptorTable(kMeshSlotOcclusion, TextureOr(m.occlusionTexture, m_whiteTexture));
    list->SetGraphicsRootDescriptorTable(kMeshSlotEmissive, TextureOr(m.emissiveTexture, m_whiteTexture));
}

// ── Texture upload ──────────────────────────────────────────────────────────

ComPtr<ID3D12Resource> D3D12Renderer::UploadTexture2D(const uint8_t* pixels, const uint32_t width,
                                                      const uint32_t height, const DXGI_FORMAT format,
                                                      const uint32_t bytesPerPixel, const uint32_t mipCount) {
    // 16 levels covers 32768x32768, past D3D12's 16384 limit
    constexpr uint32_t kMaxMips = 16;
    if (!pixels || width == 0 || height == 0 || mipCount == 0 || mipCount > kMaxMips) return nullptr;

    D3D12_HEAP_PROPERTIES defaultHeap = {};
    defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC texDesc = {};
    texDesc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Width            = width;
    texDesc.Height           = height;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels        = static_cast<UINT16>(mipCount);
    texDesc.Format           = format;
    texDesc.SampleDesc       = {1, 0};
    texDesc.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;

    ComPtr<ID3D12Resource> texResource;
    if (FAILED(m_device->CreateCommittedResource(
        &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texResource)))) {
        printf("Renderer: texture CreateCommittedResource failed (%ux%u, %u mips)\n", width, height, mipCount);
        return nullptr;
    }

    // Where each level goes in the upload buffer. GetCopyableFootprints
    // applies both alignment rules: row pitch a multiple of 256 bytes
    // (D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, the F9 bug) and each level's
    // offset a multiple of 512 (D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT)
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprints[kMaxMips] = {};
    UINT                               rowCounts[kMaxMips]  = {};
    UINT64                             rowSizes[kMaxMips]   = {};
    UINT64                             uploadSize           = 0;
    m_device->GetCopyableFootprints(&texDesc, 0, mipCount, 0, footprints, rowCounts, rowSizes, &uploadSize);

    D3D12_HEAP_PROPERTIES uploadHeap = {};
    uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC bufDesc = {};
    bufDesc.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width            = uploadSize;
    bufDesc.Height           = 1;
    bufDesc.DepthOrArraySize = 1;
    bufDesc.MipLevels        = 1;
    bufDesc.SampleDesc       = {1, 0};
    bufDesc.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> uploadBuf;
    if (FAILED(m_device->CreateCommittedResource(
        &uploadHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&uploadBuf)))) {
        return nullptr;
    }

    void* mapped = nullptr;
    const D3D12_RANGE readRange = {0, 0};
    if (FAILED(uploadBuf->Map(0, &readRange, &mapped))) return nullptr;

    // Row by row into each level's footprint: the source rows are tightly
    // packed, the upload rows are padded to the pitch. A single memcpy
    // would put the padding in the image (F9)
    auto*          mappedBytes = static_cast<uint8_t*>(mapped);
    const uint8_t* level       = pixels;
    for (uint32_t mip = 0; mip < mipCount; ++mip) {
        const uint32_t levelWidth  = (width >> mip) > 0 ? (width >> mip) : 1;
        const uint32_t levelHeight = (height >> mip) > 0 ? (height >> mip) : 1;
        const uint64_t rowPitch    = static_cast<uint64_t>(levelWidth) * bytesPerPixel;

        uint8_t* dstLevel = mappedBytes + footprints[mip].Offset;
        for (uint32_t row = 0; row < levelHeight; ++row) {
            memcpy(dstLevel + static_cast<uint64_t>(row) * footprints[mip].Footprint.RowPitch,
                   level + static_cast<uint64_t>(row) * rowPitch,
                   rowPitch);
        }
        level += rowPitch * levelHeight;
    }
    uploadBuf->Unmap(0, nullptr);

    m_uploadAllocator->Reset();
    m_uploadList->Reset(m_uploadAllocator.Get(), nullptr);

    for (uint32_t mip = 0; mip < mipCount; ++mip) {
        D3D12_TEXTURE_COPY_LOCATION dst = {};
        dst.pResource        = texResource.Get();
        dst.Type             = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.SubresourceIndex = mip;

        D3D12_TEXTURE_COPY_LOCATION src = {};
        src.pResource       = uploadBuf.Get();
        src.Type            = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = footprints[mip];

        m_uploadList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    }

    // TransitionBarrier covers every subresource, so all levels at once
    TransitionBarrier(m_uploadList.Get(), texResource.Get(),
                      D3D12_RESOURCE_STATE_COPY_DEST,
                      D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    m_uploadList->Close();

    ID3D12CommandList* lists[] = {m_uploadList.Get()};
    m_commandQueue->ExecuteCommandLists(1, lists);
    WaitForGPU();

    return texResource;
}

TextureHandle D3D12Renderer::UploadTexture(const uint8_t* rgba, uint32_t width, uint32_t height, const bool srgb,
                                           const uint32_t mipCount) {
    if (!rgba || width == 0 || height == 0 || mipCount == 0) return INVALID_TEXTURE;

    // No more levels than a full chain down to 1x1
    uint32_t fullChain = 1;
    for (uint32_t w = width, h = height; w > 1 || h > 1; ++fullChain) {
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    if (mipCount > fullChain) return INVALID_TEXTURE;

    uint32_t slot = INVALID_TEXTURE;
    for (uint32_t i = 0; i < MAX_TEXTURES; ++i) {
        if (!m_textures[i].alive) { slot = i; break; }
    }
    if (slot == INVALID_TEXTURE) {
        printf("Renderer: UploadTexture — texture pool full\n");
        return INVALID_TEXTURE;
    }

    // sRGB colour: the _SRGB format makes the sampler decode to linear (and
    // filter in linear, which a decode in the shader can't do correctly).
    // The bytes are identical; only how they are read differs
    const DXGI_FORMAT format = srgb ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;

    ComPtr<ID3D12Resource> texResource = UploadTexture2D(rgba, width, height, format, 4, mipCount);
    if (!texResource) {
        printf("Renderer: UploadTexture failed\n");
        return INVALID_TEXTURE;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle = m_srvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle = m_srvHeap->GetGPUDescriptorHandleForHeapStart();
    cpuHandle.ptr += static_cast<uint64_t>(slot) * m_srvDescriptorSize;
    gpuHandle.ptr += static_cast<uint64_t>(slot) * m_srvDescriptorSize;

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format                    = format;
    srvDesc.ViewDimension             = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Shader4ComponentMapping   = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.Texture2D.MipLevels       = mipCount; // every level
    m_device->CreateShaderResourceView(texResource.Get(), &srvDesc, cpuHandle);

    GPUTexture& t = m_textures[slot];
    t.resource  = std::move(texResource);
    t.cpuHandle = cpuHandle;
    t.gpuHandle = gpuHandle;
    t.alive     = true;

    printf("Renderer: UploadTexture slot=%u %ux%u %u mips %s\n", slot, width, height, mipCount,
           srgb ? "sRGB" : "linear");
    return slot;
}

void D3D12Renderer::DestroyTexture(TextureHandle texture) {
    if (texture == INVALID_TEXTURE || texture >= MAX_TEXTURES) return;
    if (!m_textures[texture].alive) return;

    if (m_frameInFlight) {
        // Recorded lists may still sample it: free it at the end of EndFrame
        if (!m_textures[texture].pendingDestroy) {
            m_textures[texture].pendingDestroy = true;
            m_deferredTextureDestroys.push_back(texture);
        }
        return;
    }

    WaitForGPU();
    m_textures[texture] = {};
}