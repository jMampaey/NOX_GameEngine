#pragma once

#include "i_renderer.hpp"
#include "nox_tex.hpp"
#include "types.hpp"

#include <string>
#include <vector>

// ── RecordingRenderer ──────────────────────────────────────────────────────
//
// Shared IRenderer fake for tests that need a renderer but no GPU. It hands
// out increasing handles, counts uploads and destroys, and records every
// DrawMesh call so tests can check WHAT would have been drawn.
//
// One shared fake instead of a hand-written stub per test file: every change
// to IRenderer used to mean editing each stub (DrawDebugBox removal, Phase 13
// review). Every renderer-free test uses this one.
//
// Uploads reject the same inputs the real renderer rejects (empty meshes, null
// or zero-sized textures, a mip count of 0 or beyond a full chain), so loader
// tests behave as they would on a GPU.

struct RecordingRenderer : IRenderer {
    struct DrawCall {
        MeshHandle        mesh;
        mat4              world;
        Material          material;
        MeshRange         range;              // {0, 0}: the whole mesh
        bool              castShadows = true; // DrawMesh's castShadows (roadmap: Shadows, step 2)
        std::vector<mat4> joints;             // DrawMesh's joints, copied; empty: none (Skeletal animation step 4)
    };

    // One DrawDebugText call. The text is copied, as the real renderer does
    struct TextCall {
        vec3        anchor;
        std::string text;
        vec3        color;
        bool        depthTest;
    };

    // One DrawDebugLines call, with its points copied (pairs, one segment each)
    struct LineCall {
        std::vector<vec3> points;
        vec3              color;
        bool              depthTest;
    };

    // One DrawBillboards call, with its items copied (the caller's array
    // only lives for the call, as with the real renderer)
    struct BillboardCall {
        TextureHandle          texture;
        std::vector<Billboard> items;
        float                  hiddenAlpha;
    };

    // ── Recorded state ─────────────────────────────────────────────────────
    uint32_t meshUploads     = 0;
    uint32_t textureUploads  = 0;
    uint32_t meshDestroys    = 0;
    uint32_t textureDestroys = 0;
    MeshHandle    nextMesh    = 0;
    TextureHandle nextTexture = 0;
    std::vector<DrawCall> draws;
    std::vector<TextCall> texts;          // DrawDebugText, in call order
    std::vector<LineCall> lines;          // DrawDebugLines, in call order
    std::vector<BillboardCall> billboards; // DrawBillboards, in call order
    float                 debugTextScale = 1.0f; // the last SetDebugTextScale

    // The most recent UploadMesh — what a loader actually parsed from disk
    uint32_t lastVertexCount = 0;
    uint32_t lastIndexCount  = 0;
    Vertex   firstVertex     = {};
    uint32_t firstIndex      = UINT32_MAX;

    // Skin streams (Skeletal animation step 4): how many uploads had one, and
    // the most recent one
    uint32_t                   skinnedUploads = 0;
    std::vector<NoxSkinVertex> lastSkin;

    // Colour space of every accepted UploadTexture, in call order (Lighting
    // step 3: the loader passes the cooked file's sRGB flag)
    std::vector<bool> textureSrgb;
    // Mip count of every accepted UploadTexture, in call order (PBR step 1)
    std::vector<uint32_t> textureMipCounts;
    // The pixels of the most recent accepted UploadTexture, every level
    std::vector<uint8_t> lastTexturePixels;

    // ── Resources ──────────────────────────────────────────────────────────
    MeshHandle UploadMesh(const Vertex* vertices, const uint32_t vertexCount, const uint32_t* indices,
                          const uint32_t indexCount, const NoxSkinVertex* skin = nullptr) override {
        if (!vertices || !indices || vertexCount == 0 || indexCount == 0) return INVALID_MESH;
        ++meshUploads;
        lastVertexCount = vertexCount;
        lastIndexCount  = indexCount;
        firstVertex     = vertices[0];
        firstIndex      = indices[0];
        if (skin) {
            ++skinnedUploads;
            lastSkin.assign(skin, skin + vertexCount);
        }
        return nextMesh++;
    }

    TextureHandle UploadTexture(const uint8_t* pixels, const uint32_t width, const uint32_t height,
                                const bool srgb = true, const uint32_t mipCount = 1) override {
        if (!pixels || width == 0 || height == 0) return INVALID_TEXTURE;
        if (mipCount == 0 || mipCount > NoxTexFullMipCount(width, height)) return INVALID_TEXTURE;
        ++textureUploads;
        textureSrgb.push_back(srgb);
        textureMipCounts.push_back(mipCount);
        lastTexturePixels.assign(pixels, pixels + NoxTexDataBytes(width, height, mipCount));
        return nextTexture++;
    }

    void DestroyMesh(const MeshHandle handle) override { if (handle != INVALID_MESH) ++meshDestroys; }
    void DestroyTexture(const TextureHandle handle) override { if (handle != INVALID_TEXTURE) ++textureDestroys; }


    // Environment maps (HDR environment maps, step 3): uploads are checked
    // like the real renderer would, counted, and the last one is kept
    EnvironmentHandle UploadEnvironment(const EnvironmentData& data) override {
        if (!data.texels || data.faceSize == 0 || data.mipCount == 0) return INVALID_ENVIRONMENT;
        ++environmentUploads;
        lastEnvironment        = data;
        lastEnvironment.texels = nullptr; // the caller's array only lives for the call
        lastEnvironmentTexels.assign(data.texels, data.texels + NoxEnvDataBytes(data.faceSize, data.mipCount) / 4);
        return nextEnvironment++;
    }
    void DestroyEnvironment(const EnvironmentHandle handle) override {
        if (handle != INVALID_ENVIRONMENT) ++environmentDestroys;
    }
    uint32_t              environmentUploads   = 0;
    uint32_t              environmentDestroys  = 0;
    EnvironmentHandle     nextEnvironment      = 0;
    EnvironmentData       lastEnvironment;
    std::vector<uint32_t> lastEnvironmentTexels;

    // ── Drawing ────────────────────────────────────────────────────────────
    // Joints are copied, like the real renderer copies them; above
    // MAX_SKIN_JOINTS they are ignored, as there
    void DrawMesh(const MeshHandle mesh, const mat4& world, const Material& material = {},
                  const MeshRange range = {}, const bool castShadows = true, const mat4* joints = nullptr,
                  const uint32_t jointCount = 0) override {
        DrawCall call{mesh, world, material, range, castShadows, {}};
        if (joints && jointCount <= MAX_SKIN_JOINTS) call.joints.assign(joints, joints + jointCount);
        draws.push_back(std::move(call));
    }
    void DrawDebugLines(const vec3* points, const uint32_t count, const vec3& color, const bool depthTest) override {
        if (points && count > 0) lines.push_back({std::vector<vec3>(points, points + count), color, depthTest});
    }
    void DrawDebugText(const vec3& anchor, const char* text, const vec3& color, const bool depthTest) override {
        if (text) texts.push_back({anchor, text, color, depthTest});
    }
    void DrawBillboards(const TextureHandle texture, const Billboard* items, const uint32_t count,
                        const float hiddenAlpha) override {
        if (!items || count == 0) return;
        billboards.push_back({texture, std::vector<Billboard>(items, items + count), hiddenAlpha});
    }
    void SetDebugTextScale(const float scale) override { debugTextScale = scale; }
    void SetCamera(const mat4&, const mat4&) override {}

    // Frustum culling: the switch is recorded, nothing is culled (every
    // DrawMesh is kept in draws), and there are no stats
    void SetFrustumCulling(const bool enabled) override {
        ++frustumCullingCalls;
        frustumCulling = enabled;
    }
    [[nodiscard]] bool IsFrustumCullingEnabled() const override { return frustumCulling; }
    bool     frustumCulling      = true;
    uint32_t frustumCullingCalls = 0;

    // Depth prepass: the switch is recorded (on by default, like the real
    // renderer); drawing is the same either way
    void SetDepthPrepass(const bool enabled) override {
        ++depthPrepassCalls;
        depthPrepass = enabled;
    }
    [[nodiscard]] bool IsDepthPrepassEnabled() const override { return depthPrepass; }
    bool     depthPrepass      = true;
    uint32_t depthPrepassCalls = 0;

    // Shadows (roadmap: Shadows, step 2): the settings are recorded clamped,
    // as the real renderer keeps them, and how often they were set
    void SetShadowSettings(const ShadowSettings& settings) override {
        ++shadowSettingsCalls;
        shadowSettings = settings.Clamped();
    }
    [[nodiscard]] ShadowSettings GetShadowSettings() const override { return shadowSettings; }
    ShadowSettings shadowSettings;
    uint32_t       shadowSettingsCalls = 0;

    // Records every SetLighting, with its point lights copied (the caller's
    // array only lives for the call, as with the real renderer)
    void SetLighting(const SceneLighting& value) override {
        ++lightingCalls;
        lighting = value;
        pointLights.assign(value.pointLights,
                           value.pointLights ? value.pointLights + value.pointLightCount : value.pointLights);
        lighting.pointLights = pointLights.empty() ? nullptr : pointLights.data();
    }
    uint32_t                lightingCalls = 0;

    SceneLighting           lighting;     // the last SetLighting
    std::vector<PointLight> pointLights;  // its point lights

    // The last SetViewMode, and how often it was called
    void SetViewMode(const ViewMode mode) override {
        ++viewModeCalls;
        viewMode = mode;
    }
    uint32_t viewModeCalls = 0;
    ViewMode viewMode      = ViewMode::Lit;

    // ── Lifecycle / frame — no-ops ─────────────────────────────────────────
    bool Init(void*, uint32_t, uint32_t) override { return true; }
    void Shutdown() override {}
    void BeginFrame() override {}
    void Clear(float, float, float) override {}
    ViewHandle CreateView(uint32_t, uint32_t) override { return m_nextView++; }
    void DestroyView(ViewHandle) override {}
    bool ResizeView(ViewHandle, uint32_t, uint32_t) override { return true; }
    [[nodiscard]] bool ViewNeedsResize(ViewHandle, uint32_t, uint32_t) const override { return false; }
    void BeginView(ViewHandle) override {}
    void EndView() override {}
    void CopyViewSRVTo(ViewHandle, void*) const override {}
    // Records the views shown in the window, in call order
    void PresentView(const ViewHandle view) override { presentedViews.push_back(view); }
    std::vector<ViewHandle> presentedViews;
    // No real vertex data is kept: tests that need bounds use Picking's
    // bounds callback directly
    bool GetMeshBounds(MeshHandle, vec3*, vec3*) const override { return false; }
    // Records how many meshes each outline covered, and the materials of the
    // last one (empty when it was drawn without materials)
    void DrawOutline(const MeshHandle*, const mat4*, const uint32_t count, const OutlineStyle&,
                     const Material* materials = nullptr) override {
        outlineCounts.push_back(count);
        outlineMaterials.assign(materials, materials ? materials + count : materials);
    }
    std::vector<uint32_t> outlineCounts;
    std::vector<Material> outlineMaterials;
    void BeginOffscreen() override {}
    void EndOffscreen() override {}
    bool ResizeOffscreen(uint32_t, uint32_t) override { return true; }
    void SubmitCommandList(void*) override {}
    void EndFrame() override {}
    void Resize(uint32_t, uint32_t) override {}
    [[nodiscard]] void* GetDevice() const override { return nullptr; }
    [[nodiscard]] uint32_t GetFrameIndex() const override { return 0; }
    void GetCurrentRTV(void*) const override {}
    void GetOffscreenSRV(void*, void*) const override {}
    void CopyOffscreenSRVTo(void*) const override {}
    [[nodiscard]] float GetLastGPUFrameTimeMs() const override { return 0.f; }

private:
    ViewHandle m_nextView = DEFAULT_VIEW + 1;
};