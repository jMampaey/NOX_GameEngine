#pragma once

#include "environment_registry.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"

/// @file
/// SceneAssets: requests every asset a scene refers to.

/// Makes sure every asset a scene refers to is, or will be, loaded.
///
/// Covers every AssetID field of every component, game components included,
/// routed to the right registry by the field's asset type. A material's
/// texture follows when the material loads (MaterialRegistry::FlushPending).
///
/// Nothing is loaded here directly: the IDs are requested, and the registries
/// load them at their next FlushPending. That keeps all GPU uploads at the one
/// safe point in the frame (outside BeginOffscreen / EndOffscreen), so this can
/// be called from anywhere on the main thread: after a scene load, after an
/// inspector change, after Stop. Already-loaded IDs are left alone, so calling
/// it again is cheap.
///
/// Nothing is ever unloaded here: assets stay resident until the registries
/// shut down. Reference counting isn't implemented.
///
/// Part of engine.systems.objects (editor, tests and game.exe).
namespace SceneAssets {

    /// Requests every asset the scene refers to.
    /// @param scene        Scene to scan.
    /// @param materials    Material registry, or null to skip materials.
    /// @param meshes       Mesh registry, or null to skip meshes.
    /// @param textures     Texture registry, or null to skip textures.
    /// @param environments Environment registry, or null to skip environment maps. EngineHost
    ///                     requests the scene's environment map every frame anyway (FlushAssets),
    ///                     so hosts built on it may leave this out.
    void EnsureLoaded(IScene* scene, MaterialRegistry* materials, MeshRegistry* meshes, TextureRegistry* textures,
                      EnvironmentRegistry* environments = nullptr);

} // namespace SceneAssets