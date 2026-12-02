#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>

#include <cstdint>
#include <string>
#include <vector>

// ── d3d12_renderer_internal.hpp ────────────────────────────────────────────
// What the D3D12Renderer source files share that isn't part of the class:
// the shader compile switch, the mesh root signature layout and input
// layouts, the view clear colour and the shader file helpers
// (d3d12_shader_compile.cpp). Only the renderer's .cpp files include this.

namespace nox::render::d3d12 {

    // Shader compile flags shared by every D3DCompile / CompileShaderFile call.
    // Debug:   embed debug info and skip optimisation, so RenderDoc and PIX can
    //          step through the HLSL source and inspect every variable.
    // Release: full optimisation, no debug info.
    // _DEBUG is set by MSVC's debug runtime (/MDd) — the same switch the D3D12
    // debug layer uses in CreateDevice.
#ifdef _DEBUG
    inline constexpr UINT kShaderCompileFlags = D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
    inline constexpr UINT kShaderCompileFlags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

    // Mesh root signature slots (CreateMeshPipeline). The outline mask PSOs
    // share this root signature.
    inline constexpr UINT kMeshSlotFrame      = 0;  // root CBV b0: FrameConstants
    inline constexpr UINT kMeshSlotTexture    = 1;  // descriptor table t0: base colour
    inline constexpr UINT kMeshSlotDraw       = 2;  // root CBV b1: DrawConstants
    inline constexpr UINT kMeshSlotLights     = 3;  // root SRV t5: the view's point lights
    inline constexpr UINT kMeshSlotMetalRough = 4;  // descriptor table t1: metallic-roughness
    inline constexpr UINT kMeshSlotNormal     = 5;  // descriptor table t2: normal map
    inline constexpr UINT kMeshSlotOcclusion  = 6;  // descriptor table t3: occlusion
    inline constexpr UINT kMeshSlotEmissive   = 7;  // descriptor table t4: emissive
    inline constexpr UINT kMeshSlotShadow     = 8;  // root CBV b2: ShadowConstants (Shadows step 4)
    inline constexpr UINT kMeshSlotShadowMap  = 9;  // descriptor table t6: the shadow map array
    inline constexpr UINT kMeshSlotJoints     = 10; // root SRV t7: a skinned draw's joint matrices (Skeletal animation step 4)
    inline constexpr UINT kMeshSlotEnvironment = 11; // root CBV b3: EnvironmentConstants (HDR environment maps, step 3b)
    inline constexpr UINT kMeshSlotEnvCube     = 12; // descriptor table t8: the environment cube (or a null cube)
    inline constexpr UINT kMeshSlotBrdfLut     = 13; // descriptor table t9: the BRDF LUT
    inline constexpr UINT kMeshRootParams      = 14;

    // The mesh pipelines' input layout: one Vertex (52 bytes) in slot 0.
    // An element the vertex shader doesn't read is allowed.
    inline constexpr D3D12_INPUT_ELEMENT_DESC kMeshInputLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    // The skinned pipelines' input layout (Skeletal animation step 4): the
    // same Vertex in slot 0, plus the skin stream (NoxSkinVertex, 8 bytes) in
    // slot 1: four joint indices (uint8) and four weights (unorm8)
    inline constexpr D3D12_INPUT_ELEMENT_DESC kSkinnedMeshInputLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 36, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 4, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };

    // Shadow pass rasterizer bias (Shadows step 3). D3D12 adds
    // SlopeScaledDepthBias * the triangle's depth slope to every depth the
    // shadow pass writes, so surfaces at a grazing angle to the light move
    // further away than ones facing it: that is where acne appears. The
    // constant part of the bias is on the light (DirectionalLightDesc::
    // depthBias, in texels) and applied by the receiver (step 4), so it stays
    // the same size in every cascade. Tuned in step 6 (shadow_validation).
    //
    // Clamped: a face almost parallel to the light (a box's side under a
    // high sun) has a huge slope, and without a limit its bias pushes it out
    // of the map entirely - only the top face casts, and the shadow starts a
    // gap away from the box (peter-panning). The cascade's depth range is
    // about kCasterReach + its diameter (~500+ m), so 1e-4 is roughly 5 cm.
    inline constexpr float kShadowSlopeScaledBias = 1.0f;
    inline constexpr float kShadowDepthBiasClamp  = 1.0e-4f;

    // The shadow pass's rasterizer state, shared by all four shadow PSOs
    // (opaque, masked and their skinned twins). A function of its own so
    // test_shadow_pass.cpp can check it without a device: the shadow-gap fix
    // (442d937) depends on every field here.
    inline D3D12_RASTERIZER_DESC ShadowRasterizerState() {
        D3D12_RASTERIZER_DESC r = {};
        r.FillMode = D3D12_FILL_MODE_SOLID;
        // No culling: a wall facing away from the light (the far side of a box)
        // is what fills the texels along the caster's silhouette. Culled, a box
        // on the ground casts from its top and lit sides only, and a texel-wide
        // lit line shows between its base and its shadow
        r.CullMode              = D3D12_CULL_MODE_NONE;
        r.FrontCounterClockwise = TRUE;
        // Off: a caster between the light and the cascade's near plane (up to
        // kCasterReach away) is clamped onto it instead of being clipped, so it
        // still shades what the cascade covers ("pancaking")
        r.DepthClipEnable      = FALSE;
        r.DepthBias            = 0;
        r.SlopeScaledDepthBias = kShadowSlopeScaledBias;
        r.DepthBiasClamp       = kShadowDepthBiasClamp;
        return r;
    }

    // DrawDebugLines' two PSOs differ only here. Depth off: always visible,
    // through walls (colliders, light ranges). Depth tested: hidden behind
    // meshes, LESS_EQUAL like the mesh PSO. Neither writes depth, so lines
    // never hide each other or anything drawn after them.
    inline D3D12_DEPTH_STENCIL_DESC DebugLineDepthState(const bool depthTest) {
        D3D12_DEPTH_STENCIL_DESC d = {};
        d.DepthEnable    = depthTest ? TRUE : FALSE;
        d.DepthFunc      = depthTest ? D3D12_COMPARISON_FUNC_LESS_EQUAL : D3D12_COMPARISON_FUNC_ALWAYS;
        d.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        return d;
    }

    // The background of every view, as linear scene colour: sRGB (0.1, 0.1,
    // 0.15), the old display clear colour, decoded. It goes through the
    // tonemap like everything else, so on screen it is a little darker.
    inline constexpr float kHdrClearColor[4] = {0.010023f, 0.010023f, 0.019608f, 1.0f};

    // Full path of a file next to THIS DLL (engine.renderer.dll). CMake copies
    // the shaders there. Resolving against the DLL — not the working
    // directory — means a changed working directory (a file dialog, a
    // different launcher, a test runner) can't make the shader "not found".
    std::wstring PathNextToRenderer(const wchar_t* fileName);

    // Whole file by wide path (the bin folder may have non-ASCII characters).
    // Same limits as nox::debugtext::LoadFontFile: not empty, at most 16 MB.
    bool ReadFileW(const std::wstring& path, std::vector<uint8_t>& out);

    // Compiles a shader file that lives next to this DLL. The file is read
    // here, any UTF-8 byte-order mark stripped, and compiled from memory:
    // neither D3DCompileFromFile nor the standard include handler skips a
    // BOM ("X3000: Illegal character" at 1,1), and editors on Windows add
    // one easily. Errors name the full path, like D3DCompileFromFile did.
    // A missing file returns ERROR_FILE_NOT_FOUND with no error blob.
    // defines: optional, null-terminated D3D_SHADER_MACRO list (the Masked
    // mesh pipeline builds PSMain with NOX_ALPHA_MASK=1, the skinned
    // pipelines VSMain with NOX_SKINNED=1)
    HRESULT CompileShaderFile(const wchar_t* fileName, const char* entryPoint, const char* target,
                              ID3DBlob** outCode, ID3DBlob** outErrors,
                              const D3D_SHADER_MACRO* defines = nullptr);

} // namespace nox::render::d3d12