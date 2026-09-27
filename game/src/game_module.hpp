#pragma once

#include "i_game_module.hpp"
#include "asset_events.hpp"

struct GameState {
    // Current position — written by physics each frame and used to detect
    // inspector position edits (scene pos ≠ lastPhys* → user edited it).
    float playerX = 0.0f;
    float playerY = 5.0f;
    float playerZ = 0.0f;

    // Last rotation returned by physics — compared against the scene entity's
    // rotation each frame to detect inspector edits (same pattern as position).
    float lastPhysRX = 0.0f;
    float lastPhysRY = 0.0f;
    float lastPhysRZ = 0.0f;

    int score = 0;
    int levelIndex = 0;
};

class GameModule : public IGameModule {
public:
    bool Init(const GameContext& context) override;
    void Shutdown() override;
    void Update(float deltaTime) override;
    void SaveState(StateBlob& blob) override;
    void LoadState(const StateBlob& blob) override;

private:
    static void AssetUpdatedCallback(const void* data, void* userPtr);
    void OnAssetUpdated(const void* eventData);

    // Resolves the entity's MaterialComponent through the MaterialRegistry and
    // folds in its per-entity tint override. Returns the white fallback when the
    // entity has no material or the registry is unavailable.
    [[nodiscard]] Material ResolveEntityMaterial(EntityID entity) const;

    // TEMPORARY (until Phase 14 stores AssetIDs in MaterialAsset):
    // TextureRegistry::FlushPending gives a hot-reloaded texture a NEW handle,
    // and the renderer reuses freed slots — so one texture's new handle can
    // equal another's old one. All handle changes are therefore collected
    // first and applied to the materials in a single pass against the OLD
    // handles; remapping texture by texture could remap a material twice.
    void SyncMaterialTextures();

    GameState m_state;
    GameContext m_ctx;

    BodyID m_floorBody = INVALID_BODY;
    BodyID m_boxBody = INVALID_BODY;
    EntityID m_floorEntity = INVALID_ENTITY;
    EntityID m_boxEntity = INVALID_ENTITY;

    // Materials this module created — destroyed again in Shutdown.
    // Not saved across hot reloads: Init recreates them along with the entities.
    MaterialHandle m_checkerMaterial = INVALID_MATERIAL;
    MaterialHandle m_gridMaterial    = INVALID_MATERIAL;

    // Last texture handles seen from the registry (see SyncMaterialTextures)
    TextureHandle m_lastCheckerTex = INVALID_TEXTURE;
    TextureHandle m_lastGridTex    = INVALID_TEXTURE;

    // Drives the free-standing debug shape demo in Update (not saved across
    // hot reloads — restarting the animation is harmless)
    float m_debugTime       = 0.f;
    float m_debugSpawnTimer = 0.f; // spawns the timed-shape demo once per second
    float m_debugTrailTimer = 0.f; // drops a trail marker every 0.05 s

    // Asset paths — registry owns the handles
    static constexpr const char* CUBE_MESH_PATH = "assets/cube.noxmesh";
    static constexpr const char* FLOOR_MESH_PATH = "assets/floor.noxmesh";
    static constexpr const char* CHECKER_TEXTURE_PATH = "assets/checkerboard.noxtex";
    static constexpr const char* GRID_TEXTURE_PATH = "assets/grid.noxtex";
};