#include <doctest/doctest.h>
#include "environment_registry.hpp"
#include "render_system.hpp"
#include "scene_assets.hpp"
#include "scene_manager.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "nox_env.hpp"
#include "component_registry.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cstdio>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

// ── Environment lighting plumbing (HDR environment maps, step 3a) ──────────
// The .noxenv loader and EnvironmentRegistry against the RecordingRenderer,
// nox.Environment's new fields through CollectLighting, the handle lookup in
// RenderSystem::Draw and the request in SceneAssets. No GPU: what the
// renderer does with the map is step 3b.

namespace fs = std::filesystem;

namespace {

constexpr float kPi = 3.14159265358979f;

// A minimal valid .noxenv: 8x8 faces (one mip), every texel the same, SH band 0 set
bool WriteCookedEnvironment(const fs::path& path, const AssetID id, const float shValue = 1.f,
                            const uint32_t version = NOX_ENV_VERSION) {
    NoxEnvHeader header{};
    header.magic    = NOX_ENV_MAGIC;
    header.version  = version;
    header.id       = id;
    header.faceSize = 8;
    header.mipCount = NoxEnvMipCount(8);
    header.format   = NOX_ENV_FORMAT_R11G11B10F;
    header.irradianceSh[0] = header.irradianceSh[1] = header.irradianceSh[2] = shValue;

    const float           one[3] = {1.f, 1.f, 1.f};
    std::vector<uint32_t> texels(NoxEnvDataBytes(8, header.mipCount) / 4, NoxEnvPack(one));

    FILE* f = nullptr;
    if (fopen_s(&f, path.string().c_str(), "wb") != 0 || !f) return false;
    bool ok = fwrite(&header, sizeof(header), 1, f) == 1;
    ok      = ok && fwrite(texels.data(), 4, texels.size(), f) == texels.size();
    fclose(f);
    return ok;
}

fs::path CookedPath(const std::string& root, const AssetID id) {
    char path[1024];
    REQUIRE(MakeCookedPath(path, sizeof(path), root.c_str(), id, AssetType::Environment));
    return path;
}

struct World {
    TestFiles::ScratchDir dir;
    SceneManager          scene;
    MaterialRegistry      materials;
    MeshRegistry          meshes;
    TextureRegistry       textures;
    EnvironmentRegistry   environments;
    RecordingRenderer     renderer;

    explicit World(const char* folder = "environment_lighting") : dir(folder) {
        meshes.Init(dir.root.c_str());
        textures.Init(dir.root.c_str());
        materials.Init(dir.root.c_str());
        environments.Init(dir.root.c_str());
    }

    // A cooked environment asset, not loaded yet
    AssetID CookedEnvironment(const float shValue = 1.f) {
        const AssetID id = AssetID::Generate();
        REQUIRE(WriteCookedEnvironment(CookedPath(dir.root, id), id, shValue));
        return id;
    }

    EnvironmentComponent* AddEnvironment(const AssetID map = INVALID_ASSET) {
        const EntityID        e   = scene.CreateEntity("Environment");
        EnvironmentComponent* env = scene.Add<EnvironmentComponent>(e);
        REQUIRE(env != nullptr);
        env->environmentMap = map;
        return env;
    }

    void Draw(const bool withEnvironments = true) {
        RenderSystem::Draw(&scene, &meshes, &materials, &textures, &renderer, nullptr,
                           withEnvironments ? &environments : nullptr);
    }
};

} // namespace

TEST_SUITE("Environment - loader and registry") {

    TEST_CASE("A cooked environment uploads its faces, mips, texels and SH") {
        World         w;
        const AssetID id = w.CookedEnvironment(0.75f);

        const EnvironmentHandle handle =
            EnvironmentLoader::Load(CookedPath(w.dir.root, id).string().c_str(), &w.renderer, id);
        REQUIRE(handle != INVALID_ENVIRONMENT);
        CHECK(w.renderer.environmentUploads == 1);
        CHECK(w.renderer.lastEnvironment.faceSize == 8);
        CHECK(w.renderer.lastEnvironment.mipCount == 1);
        CHECK(w.renderer.lastEnvironment.irradianceSh[0] == 0.75f);
        CHECK(w.renderer.lastEnvironmentTexels.size() == NoxEnvDataBytes(8, 1) / 4);
    }

    TEST_CASE("Another asset's file, an old version and a short file are refused before upload") {
        World         w;
        const AssetID id   = w.CookedEnvironment();
        const auto    path = CookedPath(w.dir.root, id);

        CHECK(EnvironmentLoader::Load(path.string().c_str(), &w.renderer, AssetID::Generate()) == INVALID_ENVIRONMENT);

        REQUIRE(WriteCookedEnvironment(path, id, 1.f, NOX_ENV_VERSION + 1));
        CHECK(EnvironmentLoader::Load(path.string().c_str(), &w.renderer, id) == INVALID_ENVIRONMENT);

        REQUIRE(WriteCookedEnvironment(path, id));
        fs::resize_file(path, fs::file_size(path) - 4);
        CHECK(EnvironmentLoader::Load(path.string().c_str(), &w.renderer, id) == INVALID_ENVIRONMENT);

        CHECK(EnvironmentLoader::Load((fs::path(w.dir.root) / "missing.noxenv").string().c_str(), &w.renderer) ==
              INVALID_ENVIRONMENT);
        CHECK(EnvironmentLoader::Load(path.string().c_str(), nullptr) == INVALID_ENVIRONMENT);
        CHECK(w.renderer.environmentUploads == 0);
    }

    TEST_CASE("The registry loads on request and hot-reloads with a new handle") {
        World         w;
        const AssetID id = w.CookedEnvironment();

        w.environments.Request(id);
        CHECK(w.environments.Get(id) == INVALID_ENVIRONMENT); // only requested
        w.environments.FlushPending(&w.renderer);
        const EnvironmentHandle first = w.environments.Get(id);
        REQUIRE(first != INVALID_ENVIRONMENT);

        w.environments.MarkStale(id); // the watcher re-cooked it
        w.environments.FlushPending(&w.renderer);
        CHECK(w.environments.Get(id) != first);
        CHECK(w.renderer.environmentDestroys == 1); // the old one, after the new one was ready

        w.environments.Shutdown(&w.renderer);
        CHECK(w.renderer.environmentDestroys == 2);
    }

    TEST_CASE("A map requested before it was cooked loads once it is marked stale") {
        World         w;
        const AssetID id = AssetID::Generate();
        w.environments.Request(id);
        w.environments.FlushPending(&w.renderer);
        CHECK(w.environments.Get(id) == INVALID_ENVIRONMENT);

        REQUIRE(WriteCookedEnvironment(CookedPath(w.dir.root, id), id));
        w.environments.MarkStale(id); // EVENT_ASSET_ADDED
        w.environments.FlushPending(&w.renderer);
        CHECK(w.environments.Get(id) != INVALID_ENVIRONMENT);
    }
}

TEST_SUITE("Environment - lighting") {

    TEST_CASE("CollectLighting passes the environment fields through, rotation in radians") {
        World                 w;
        const AssetID         map = AssetID::Generate();
        EnvironmentComponent* env = w.AddEnvironment(map);
        env->iblIntensity = 2.f;
        env->skyIntensity = 0.5f;
        env->rotation     = 90.f;
        env->showSky      = false;

        SceneLighting           lighting;
        std::vector<PointLight> points;
        RenderSystem::CollectLighting(&w.scene, &points, &lighting);
        CHECK(lighting.environmentMap == map);
        CHECK(lighting.environment == INVALID_ENVIRONMENT); // Draw looks the handle up
        CHECK(lighting.iblIntensity == 2.f);
        CHECK(lighting.skyIntensity == 0.5f);
        CHECK(lighting.environmentRotation == doctest::Approx(kPi * 0.5f));
        CHECK_FALSE(lighting.showSky);
    }

    TEST_CASE("Negative or broken values can't reach the renderer") {
        World                 w;
        EnvironmentComponent* env = w.AddEnvironment();
        env->iblIntensity = -3.f;
        env->skyIntensity = std::numeric_limits<float>::quiet_NaN();
        env->rotation     = std::numeric_limits<float>::infinity();

        SceneLighting lighting;
        RenderSystem::CollectLighting(&w.scene, nullptr, &lighting);
        CHECK(lighting.iblIntensity == 0.f);
        CHECK(lighting.skyIntensity == 0.f);
        CHECK(lighting.environmentRotation == 0.f);
    }

    TEST_CASE("Without an environment component the defaults apply: no map, the hemisphere") {
        World         w;
        SceneLighting lighting;
        RenderSystem::CollectLighting(&w.scene, nullptr, &lighting);
        CHECK_FALSE(lighting.environmentMap.IsValid());
        CHECK(lighting.iblIntensity == 1.f);
        CHECK(lighting.showSky);
        CHECK(RenderSystem::EnvironmentMapOf(&w.scene) == INVALID_ASSET);

        w.Draw();
        CHECK(w.renderer.lighting.environment == INVALID_ENVIRONMENT);
    }

    TEST_CASE("Draw hands the renderer the loaded map's current handle") {
        World         w;
        const AssetID id = w.CookedEnvironment();
        w.AddEnvironment(id);

        w.Draw(); // requested by nobody yet: not loaded
        CHECK(w.renderer.lighting.environment == INVALID_ENVIRONMENT);

        w.environments.Request(id);
        w.environments.FlushPending(&w.renderer);
        w.Draw();
        CHECK(w.renderer.lighting.environment == w.environments.Get(id));
        CHECK(w.renderer.lighting.environmentMap == id);

        // After a hot reload, the new handle
        w.environments.MarkStale(id);
        w.environments.FlushPending(&w.renderer);
        w.Draw();
        CHECK(w.renderer.lighting.environment == w.environments.Get(id));

        // No registry given: the hemisphere
        w.Draw(false);
        CHECK(w.renderer.lighting.environment == INVALID_ENVIRONMENT);
    }

    TEST_CASE("The lowest EntityID's environment is the one used") {
        World         w;
        const AssetID first = AssetID::Generate(), second = AssetID::Generate();
        w.AddEnvironment(first);
        w.AddEnvironment(second);
        CHECK(RenderSystem::EnvironmentMapOf(&w.scene) == first);
    }

    TEST_CASE("EnsureLoaded requests the environment map") {
        World             w;
        ComponentRegistry registry; // the native components' descriptions, for the field walk
        w.scene.Init();
        w.scene.RegisterComponents(registry);
        w.scene.SetComponentRegistry(&registry);
        const AssetID id = w.CookedEnvironment();
        w.AddEnvironment(id);

        SceneAssets::EnsureLoaded(&w.scene, &w.materials, &w.meshes, &w.textures, &w.environments);
        CHECK(w.environments.Count() == 1);
        CHECK(w.environments.IsPending(id));

        // Without the registry argument (older call sites) environments are skipped
        World             x("environment_lighting_2");
        ComponentRegistry registry2;
        x.scene.Init();
        x.scene.RegisterComponents(registry2);
        x.scene.SetComponentRegistry(&registry2);
        x.AddEnvironment(id);
        SceneAssets::EnsureLoaded(&x.scene, &x.materials, &x.meshes, &x.textures);
        CHECK(x.environments.Count() == 0);
    }
}