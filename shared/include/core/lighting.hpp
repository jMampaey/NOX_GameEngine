#pragma once

#include "types.hpp"
#include "nox_env.hpp"

#include <cstdint>

/// @file
/// Lights and the scene environment: the component data (nox.DirectionalLight,
/// nox.PointLight, nox.Environment), environment maps as the renderer sees
/// them, and SceneLighting, what a frame is lit with.

/// @name Light components
/// The structs and their component names live here, next to each other (like
/// CharacterControllerDesc in types.hpp), so RenderSystem and game code can
/// `scene->Get<PointLightComponent>(e)` without seeing engine.scene's headers.
/// Their reflection is in engine/scene/src/components/.
///
/// Colours are packed RGBA8 (R in the low byte, Math::PackRGBA), authored in
/// sRGB with the same colour picker as material tints; alpha is ignored. The
/// renderer decodes them to linear before lighting with them.
/// @{

/// A sun-like light from one direction (nox.DirectionalLight).
///
/// The light travels along the entity's local -Z axis, the direction a camera
/// on the same entity would look: rotate the entity to aim it. Position and
/// scale don't matter. With several, the one with the lowest EntityID is used.
///
/// **Shadows** (cascaded shadow maps; quality is a project setting,
/// ProjectRenderingSettings). Both biases are in shadow-map texels, so one
/// value suits every cascade however large its texels are:
/// - #depthBias moves the depth a pixel is compared with towards the light:
///   more removes "shadow acne" (stripes on lit surfaces), too much lets
///   shadows detach from their casters ("peter-panning").
/// - #normalBias moves the point that is looked up along the surface normal:
///   it fixes acne on surfaces at a grazing angle to the light, where a depth
///   bias alone would need to be very large.
struct DirectionalLightDesc {
    uint32_t color       = 0xFFFFFFFF; ///< Packed RGBA8, sRGB.
    float    intensity   = 1.f;        ///< Multiplier on the colour; 1 suits the ACES tonemap at 0 EV.
    bool     castShadows = true;       ///< Whether the light casts shadows (and the project has them on).
    float    depthBias   = 1.f;        ///< Shadow-map texels towards the light; 0-10.
    float    normalBias  = 1.f;        ///< Shadow-map texels along the surface normal; 0-10.
};

/// A light radiating from the entity's position (nox.PointLight).
///
/// Falls off with the inverse square of the distance, smoothly windowed so it
/// reaches exactly zero at #range.
struct PointLightDesc {
    uint32_t color     = 0xFFFFFFFF; ///< Packed RGBA8, sRGB.
    float    intensity = 2.f;        ///< Multiplier on the colour.
    float    range     = 10.f;       ///< Metres; no light at all beyond it.
};

/// Scene-wide lighting settings (nox.Environment), on one entity.
///
/// **Ambient light** comes from one of two places:
/// - an **environment map** (#environmentMap, an `.hdr` cooked to `.noxenv`):
///   image-based lighting, diffuse from its irradiance and reflections from
///   its prefiltered cube, scaled by #iblIntensity and turned by #rotation.
///   Step 4 of HDR environment maps also draws it as the sky (#showSky,
///   #skyIntensity).
/// - otherwise a **hemisphere**: surfaces facing up get #skyColor, facing
///   down #groundColor, blended in between, times #ambientIntensity. Also
///   what the frame uses while the map is still loading.
///
/// With several, the one with the lowest EntityID is used; with none, these
/// defaults apply (the hemisphere).
struct EnvironmentDesc {
    uint32_t skyColor         = 0xFFCCA68C; ///< Packed RGBA8, sRGB: soft blue (140, 166, 204).
    uint32_t groundColor      = 0xFF333840; ///< Packed RGBA8, sRGB: dark warm grey (64, 56, 51).
    float    ambientIntensity = 0.3f;       ///< Multiplier on both ambient colours.
    float    exposure         = 0.f;        ///< Camera exposure in EV (stops): +1 doubles the brightness.

    AssetID environmentMap;            ///< The environment (.hdr); none = the hemisphere.
    float   iblIntensity = 1.f;        ///< Multiplier on the environment map's light (diffuse and reflections).
    float   skyIntensity = 1.f;        ///< Multiplier on the visible sky only.
    float   rotation     = 0.f;        ///< Degrees around world +Y; turns the map (and its sun) around the scene.
    bool    showSky      = true;       ///< Draw the map behind the scene (HDR environment maps, step 4).
};

/// The component type name for DirectionalLightDesc.
using DirectionalLightComponent = DirectionalLightDesc;
/// The component type name for PointLightDesc.
using PointLightComponent = PointLightDesc;
/// The component type name for EnvironmentDesc.
using EnvironmentComponent = EnvironmentDesc;

/// @cond INTERNAL
[[maybe_unused]] constexpr const char* NoxComponentName(const DirectionalLightDesc*) { return "nox.DirectionalLight"; }
[[maybe_unused]] constexpr const char* NoxComponentName(const PointLightDesc*) { return "nox.PointLight"; }
[[maybe_unused]] constexpr const char* NoxComponentName(const EnvironmentDesc*) { return "nox.Environment"; }
/// @endcond

/// @}

/// @name Environment maps
/// @{

/// An environment map on the GPU, returned by IRenderer::UploadEnvironment.
/// Like every renderer handle it changes on hot reload and is never saved.
using EnvironmentHandle = uint32_t;
/// The invalid / unloaded environment.
constexpr auto INVALID_ENVIRONMENT = UINT32_MAX;

/// A cooked environment as IRenderer::UploadEnvironment takes it: the
/// `.noxenv` contents (nox_env.hpp), already checked by the loader.
struct EnvironmentData {
    uint32_t        faceSize = 0;       ///< Mip 0 of each face; a power of two.
    uint32_t        mipCount = 0;       ///< NoxEnvMipCount(faceSize).
    /// NoxEnvDataBytes(faceSize, mipCount) / 4 R11G11B10_FLOAT texels,
    /// face-major (nox_env.hpp). Only needs to live for the call.
    const uint32_t* texels = nullptr;
    float           irradianceSh[NOX_ENV_SH_FLOATS] = {}; ///< SH9 irradiance, NoxEnvHeader layout.
};

/// @}

/// @name Frame lighting
/// @{

/// One point light in world space, as handed to the renderer.
struct PointLight {
    vec3     position;              ///< World space.
    float    range     = 10.f;      ///< Metres.
    uint32_t color     = 0xFFFFFFFF; ///< Packed RGBA8, sRGB.
    float    intensity = 0.f;       ///< Multiplier on the colour.
};

/// Everything a frame is lit with, in world space: built from the scene by
/// RenderSystem::CollectLighting and passed to IRenderer::SetLighting.
///
/// The default value is "no lights, default environment".
struct SceneLighting {
    /// @name Directional light
    /// @{
    bool     hasDirectional       = false;            ///< False: no directional light this frame.
    vec3     directionalDirection = {0.f, -1.f, 0.f}; ///< Unit vector the light travels along.
    uint32_t directionalColor     = 0xFFFFFFFF;       ///< Packed RGBA8, sRGB.
    float    directionalIntensity = 0.f;              ///< Multiplier on the colour.
    /// The directional light casts shadows. False when there is no directional light.
    bool     directionalCastShadows = false;
    float    shadowDepthBias        = DirectionalLightDesc{}.depthBias;  ///< See DirectionalLightDesc::depthBias.
    float    shadowNormalBias       = DirectionalLightDesc{}.normalBias; ///< See DirectionalLightDesc::normalBias.
    /// @}

    /// @name Environment
    /// @{
    uint32_t skyColor         = EnvironmentDesc{}.skyColor;         ///< Packed RGBA8, sRGB: ambient from above.
    uint32_t groundColor      = EnvironmentDesc{}.groundColor;      ///< Packed RGBA8, sRGB: ambient from below.
    float    ambientIntensity = EnvironmentDesc{}.ambientIntensity; ///< Multiplier on both ambient colours.
    float    exposure         = EnvironmentDesc{}.exposure; ///< EV.

    /// The environment map asset (EnvironmentDesc::environmentMap), for
    /// reference; the renderer uses #environment.
    AssetID           environmentMap;
    /// The map on the GPU. INVALID_ENVIRONMENT (none, or not loaded yet): the
    /// hemisphere lights the frame.
    EnvironmentHandle environment         = INVALID_ENVIRONMENT;
    float             iblIntensity        = EnvironmentDesc{}.iblIntensity; ///< See EnvironmentDesc::iblIntensity.
    float             skyIntensity        = EnvironmentDesc{}.skyIntensity; ///< See EnvironmentDesc::skyIntensity.
    float             environmentRotation = 0.f;                            ///< Radians around +Y (EnvironmentDesc::rotation).
    bool              showSky             = EnvironmentDesc{}.showSky;      ///< See EnvironmentDesc::showSky.
    /// @}

    /// Every point light in the scene, unculled; the renderer picks the ones
    /// each view can see. Only valid during the call it is passed to.
    const PointLight* pointLights     = nullptr;
    uint32_t          pointLightCount = 0; ///< Number of entries in #pointLights.
};

/// @}