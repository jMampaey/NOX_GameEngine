#include <doctest/doctest.h>
#include "asset_drag_drop.hpp"
#include "environment_registry.hpp"
#include "environment_status.hpp"
#include "nox_env.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cstdio>
#include <filesystem>
#include <vector>

// ── Environment maps in the editor (HDR environment maps, step 5) ──────────
// Dragging an environment asset onto nox.Environment's field, and the status
// line the Inspector shows under it (EnvironmentMapStateOf).

namespace fs = std::filesystem;

namespace {

// A minimal valid .noxenv (8x8 faces, one mip), as in test_environment_lighting.cpp
bool WriteCookedEnvironment(const std::string& root, const AssetID id) {
    char path[1024];
    if (!MakeCookedPath(path, sizeof(path), root.c_str(), id, AssetType::Environment)) return false;

    NoxEnvHeader header{};
    header.magic    = NOX_ENV_MAGIC;
    header.version  = NOX_ENV_VERSION;
    header.id       = id;
    header.faceSize = 8;
    header.mipCount = NoxEnvMipCount(8);
    header.format   = NOX_ENV_FORMAT_R11G11B10F;

    const float           one[3] = {1.f, 1.f, 1.f};
    std::vector<uint32_t> texels(NoxEnvDataBytes(8, header.mipCount) / 4, NoxEnvPack(one));

    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || !f) return false;
    bool ok = fwrite(&header, sizeof(header), 1, f) == 1;
    ok      = ok && fwrite(texels.data(), 4, texels.size(), f) == texels.size();
    fclose(f);
    return ok;
}

} // namespace

TEST_SUITE("Environment - editor") {

    TEST_CASE("nox.Environment's field takes exactly one environment asset") {
        const AssetID    env = AssetID::Generate();
        AssetDragPayload one, texture, two;
        AssetDragDrop::Add(one, DraggedKind::Environment, env, "sky");
        AssetDragDrop::Add(texture, DraggedKind::Texture, AssetID::Generate(), "wood");
        AssetDragDrop::Add(two, DraggedKind::Environment, env, "sky");
        AssetDragDrop::Add(two, DraggedKind::Environment, AssetID::Generate(), "studio");

        AssetID out;
        CHECK(AssetDragDrop::AcceptsField(one, AssetType::Environment, &out));
        CHECK(out == env);
        CHECK_FALSE(AssetDragDrop::AcceptsField(texture, AssetType::Environment, nullptr));
        CHECK_FALSE(AssetDragDrop::AcceptsField(two, AssetType::Environment, nullptr));

        // ...and nothing else takes one
        CHECK_FALSE(AssetDragDrop::AcceptsField(one, AssetType::Texture, nullptr));
        CHECK_FALSE(AssetDragDrop::AcceptsField(one, AssetType::Material, nullptr));
        CHECK_FALSE(AssetDragDrop::AcceptsSceneView(one));
    }

    TEST_CASE("An environment dragged without an asset ID is refused") {
        AssetDragPayload payload;
        AssetDragDrop::Add(payload, DraggedKind::Environment, INVALID_ASSET, "sky");
        CHECK_FALSE(AssetDragDrop::AcceptsField(payload, AssetType::Environment, nullptr));
    }

    TEST_CASE("The status follows the map from none to loading to loaded") {
        TestFiles::ScratchDir dir("environment_editor");
        EnvironmentRegistry   environments;
        RecordingRenderer     renderer;
        environments.Init(dir.root.c_str());

        CHECK(EnvironmentMapStateOf(INVALID_ASSET, &environments) == EnvironmentMapState::None);

        const AssetID id = AssetID::Generate();
        REQUIRE(WriteCookedEnvironment(dir.root, id));
        CHECK(EnvironmentMapStateOf(id, &environments) == EnvironmentMapState::NotLoaded); // nobody asked yet

        environments.Request(id);
        CHECK(EnvironmentMapStateOf(id, &environments) == EnvironmentMapState::Loading);

        environments.FlushPending(&renderer);
        CHECK(EnvironmentMapStateOf(id, &environments) == EnvironmentMapState::Loaded);

        environments.MarkStale(id); // a hot reload keeps the old map until it runs
        CHECK(EnvironmentMapStateOf(id, &environments) == EnvironmentMapState::Loaded);

        environments.Shutdown(&renderer);
    }

    TEST_CASE("A map that isn't cooked reads as not loaded after its load") {
        TestFiles::ScratchDir dir("environment_editor_missing");
        EnvironmentRegistry   environments;
        RecordingRenderer     renderer;
        environments.Init(dir.root.c_str());

        const AssetID id = AssetID::Generate(); // no cooked file
        environments.Request(id);
        environments.FlushPending(&renderer);
        CHECK(EnvironmentMapStateOf(id, &environments) == EnvironmentMapState::NotLoaded);
        CHECK(renderer.environmentUploads == 0);

        environments.Shutdown(&renderer);
    }

    TEST_CASE("Without a registry a set map is not loaded") {
        CHECK(EnvironmentMapStateOf(AssetID::Generate(), nullptr) == EnvironmentMapState::NotLoaded);
        CHECK(EnvironmentMapStateOf(INVALID_ASSET, nullptr) == EnvironmentMapState::None);
    }
}