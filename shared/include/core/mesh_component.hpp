#pragma once

#include "types.hpp"

/// @file
/// The nox.Mesh component's data: which mesh asset an entity draws, and
/// whether it casts shadows.
///
/// The struct and its component name live here, next to each other (like
/// the lights in lighting.hpp), so RenderSystem and game code can
/// `scene->Get<MeshComponent>(e)` without seeing engine.scene's headers. Its
/// reflection is in engine/scene/src/components/mesh.hpp.

/// The mesh an entity draws (nox.Mesh).
///
/// An AssetID, not a MeshHandle: handles change on every hot reload, the
/// asset's identity never does. An invalid ID ("(none)" in the Inspector)
/// draws nothing: IScene::GetMesh reports it as no mesh.
struct MeshComponent {
    AssetID mesh        = INVALID_ASSET; ///< The mesh asset.
    /// Whether the mesh casts a shadow from the directional light. Off for
    /// things that shouldn't darken anything (a sky dome, a glow card). The
    /// mesh still receives shadows either way.
    bool    castShadows = true;
};

/// @cond INTERNAL
[[maybe_unused]] constexpr const char* NoxComponentName(const MeshComponent*) { return "nox.Mesh"; }
/// @endcond