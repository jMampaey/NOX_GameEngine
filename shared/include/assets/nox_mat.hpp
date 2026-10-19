#pragma once
#include <cstdint>

#include "asset_id.hpp"

/// @file
/// Materials: what a material is (MaterialData), the .noxmat source format and
/// the .noxmtl cooked format.
///
/// ## The model
/// Metallic-roughness PBR, the glTF layout (also Unreal's and Unity's
/// standard shaders), so a glTF import maps 1:1. See MaterialData.
///
/// ## Source: .noxmat
/// `<name>.noxmat` in game/assets is small JSON that a person can read, diff
/// and merge. It's written by the editor and read by the cooker only. The
/// editor always writes version 2, every key, in this order:
/// @code{.json}
/// {
///   "format": "noxmat",
///   "version": 2,
///   "baseColor": "FFFFFFFF",
///   "baseColorTexture": null,
///   "metallic": 0,
///   "roughness": 0.5,
///   "metallicRoughnessTexture": null,
///   "normalTexture": null,
///   "normalStrength": 1,
///   "occlusionTexture": null,
///   "occlusionStrength": 1,
///   "emissive": "FFFFFFFF",
///   "emissiveIntensity": 0,
///   "emissiveTexture": null,
///   "alphaMode": "opaque",
///   "alphaCutoff": 0.5
/// }
/// @endcode
/// - Textures are an asset UUID or null. Colours are 8 hex digits, RRGGBBAA as
///   packed (Math::PackRGBA, sRGB). Numbers are written in their shortest form
///   that reads back to the same float, so a load and a save change no byte.
/// - Any key may be left out (its default). Unknown keys are an error, so a
///   typo doesn't silently fall back to a default; so is a value out of range.
/// - **Version 1** files (`"texture"` and `"tint"` only) still load: the
///   texture becomes the base colour texture, the tint the base colour, and
///   everything else is the default. The editor writes them back as version 2
///   on the next Save; nothing rewrites them on its own.
///
/// The material's name is its file name, like every asset.
///
/// ## Cooked: .noxmtl
/// `<cookedDir>/<uuid>.noxmtl` is one fixed NoxMatFile and nothing else. It's
/// binary rather than a copy of the JSON because the runtime side
/// (MaterialRegistry in engine.core) is kept free of nlohmann-json, and
/// because the magic/version header lets the scanner spot stale cooks the
/// same way it does for .noxmesh and .noxtex. The cooked extension differs
/// from the source's, so the two can never be mistaken for each other.
///
/// The registry still reads a version 1 cook (NoxMatFileV1) the way the
/// source format reads version 1, so nothing has to be recooked before it
/// loads; the scanner recooks it anyway, since its version is old.
///
/// ## Versioning
/// Bump NOXMAT_SOURCE_VERSION when the JSON changes (the cooker rejects newer
/// files with a clear message). Bump NOX_MAT_VERSION when the binary layout
/// changes (stale cooks are redone).

/// File extension of material source files.
constexpr const char* NOXMAT_SOURCE_EXTENSION = ".noxmat";
/// Current .noxmat (JSON) version. v2: the PBR fields (PBR step 3).
constexpr uint32_t    NOXMAT_SOURCE_VERSION   = 2;

/// Magic number at the start of every .noxmtl file ('NMAT' in little-endian).
constexpr uint32_t NOX_MAT_MAGIC   = 0x54414D4E;
/// Current .noxmtl (binary) version. v2: the PBR fields.
constexpr uint32_t NOX_MAT_VERSION = 2;

/// How a material's alpha is used.
enum class MaterialAlphaMode : uint32_t {
    Opaque, ///< Alpha ignored.
    Mask,   ///< Pixels with alpha below the cutoff are discarded; the rest are opaque.
};

/// Number of MaterialAlphaMode values.
constexpr uint32_t MATERIAL_ALPHA_MODE_COUNT = 2;

/// What a material is: the fields of a .noxmat, the cooked NoxMatFile
/// without its header, and what MaterialRegistry holds per material.
///
/// The defaults are a plain white, half-rough dielectric: what an empty
/// .noxmat and a version 1 file without a texture or tint load as.
///
/// `texture` and `tint` are the base colour's texture and factor. They keep
/// the names they had before the PBR fields existed, because every user of a
/// version 1 material (the Materials panel, migration, nox.Material's
/// tintOverride) means exactly the base colour by them.
struct MaterialData {
    /// @name Base colour
    /// @{
    AssetID  texture = INVALID_ASSET; ///< Base colour texture (sRGB); white when invalid.
    uint32_t tint    = 0xFFFFFFFF;    ///< Base colour factor, packed RGBA8, sRGB; alpha is the material's alpha.
    /// @}

    /// @name Metallic and roughness
    /// glTF packing: roughness in green, metallic in blue. An ORM texture
    /// (occlusion in red) can go in both this slot and occlusionTexture.
    /// @{
    AssetID metallicRoughnessTexture = INVALID_ASSET; ///< Linear; white when invalid.
    float   metallic  = 0.f;  ///< 0-1, multiplies the texture's blue channel.
    float   roughness = 0.5f; ///< 0-1 (perceptual), multiplies the texture's green channel.
    /// @}

    /// @name Normal map
    /// @{
    AssetID normalTexture  = INVALID_ASSET; ///< Tangent space, +Y; flat when invalid.
    float   normalStrength = 1.f;           ///< 0 or more; scales the map's X and Y (0 = flat).
    /// @}

    /// @name Ambient occlusion
    /// @{
    AssetID occlusionTexture  = INVALID_ASSET; ///< Linear, red channel; white when invalid.
    float   occlusionStrength = 1.f;           ///< 0-1; 0 = no occlusion.
    /// @}

    /// @name Emission
    /// @{
    AssetID  emissiveTexture   = INVALID_ASSET; ///< sRGB; white when invalid.
    uint32_t emissive          = 0xFFFFFFFF;    ///< Emissive colour, packed RGBA8, sRGB (alpha unused).
    float    emissiveIntensity = 0.f;           ///< 0 or more; 0 = no emission.
    /// @}

    /// @name Alpha
    /// @{
    MaterialAlphaMode alphaMode   = MaterialAlphaMode::Opaque; ///< How alpha is used.
    float             alphaCutoff = 0.5f;                      ///< 0-1; Mask only.
    /// @}

    /// Compares every field (exactly, floats included).
    /// @return True if all fields match.
    bool operator==(const MaterialData&) const = default;
};

/// Checks that every field is in its documented range (finite numbers, a
/// known alpha mode). The cooker refuses a .noxmat that fails it; the editor
/// only writes values that pass.
/// @param data Material to check.
/// @param[out] field Receives the first bad field's .noxmat key; may be null.
/// @return True if valid.
inline bool IsValidMaterial(const MaterialData& data, const char** field = nullptr) {
    auto inRange = [](const float v, const float lo, const float hi) { return v >= lo && v <= hi; };
    auto atLeast = [](const float v, const float lo) { return v >= lo && v <= 3.0e38f; }; // NaN and inf fail
    const char* bad = nullptr;
    if (!inRange(data.metallic, 0.f, 1.f)) bad = "metallic";
    else if (!inRange(data.roughness, 0.f, 1.f)) bad = "roughness";
    else if (!atLeast(data.normalStrength, 0.f)) bad = "normalStrength";
    else if (!inRange(data.occlusionStrength, 0.f, 1.f)) bad = "occlusionStrength";
    else if (!atLeast(data.emissiveIntensity, 0.f)) bad = "emissiveIntensity";
    else if (static_cast<uint32_t>(data.alphaMode) >= MATERIAL_ALPHA_MODE_COUNT) bad = "alphaMode";
    else if (!inRange(data.alphaCutoff, 0.f, 1.f)) bad = "alphaCutoff";
    if (field) *field = bad;
    return bad == nullptr;
}

/// The whole contents of a cooked .noxmtl file (version 2).
struct NoxMatFile {
    uint32_t magic;   ///< Must equal NOX_MAT_MAGIC.
    uint32_t version; ///< Must equal NOX_MAT_VERSION.
    AssetID  id;      ///< The material this file was cooked from.

    AssetID texture;                  ///< Base colour texture; INVALID_ASSET = none.
    AssetID metallicRoughnessTexture; ///< INVALID_ASSET = none.
    AssetID normalTexture;            ///< INVALID_ASSET = none.
    AssetID occlusionTexture;         ///< INVALID_ASSET = none.
    AssetID emissiveTexture;          ///< INVALID_ASSET = none.

    uint32_t tint;              ///< Base colour factor, packed RGBA8 (Math::PackRGBA layout).
    uint32_t emissive;          ///< Emissive colour, packed RGBA8.
    float    metallic;          ///< See MaterialData.
    float    roughness;         ///< See MaterialData.
    float    normalStrength;    ///< See MaterialData.
    float    occlusionStrength; ///< See MaterialData.
    float    emissiveIntensity; ///< See MaterialData.
    float    alphaCutoff;       ///< See MaterialData.
    uint32_t alphaMode;         ///< A MaterialAlphaMode.
    uint32_t reserved;          ///< Always 0; keeps the struct a multiple of 8.
};
static_assert(sizeof(NoxMatFile) == 144, "NoxMatFile must be 144 bytes");

/// A version 1 cooked .noxmtl, still read by MaterialRegistry.
struct NoxMatFileV1 {
    uint32_t magic;    ///< NOX_MAT_MAGIC.
    uint32_t version;  ///< 1.
    AssetID  id;       ///< The material this file was cooked from.
    AssetID  texture;  ///< Base colour texture; INVALID_ASSET = none.
    uint32_t tint;     ///< Base colour factor, packed RGBA8.
    uint32_t reserved; ///< 0.
};
static_assert(sizeof(NoxMatFileV1) == 48, "NoxMatFileV1 must be 48 bytes");

/// Copies a material's fields into a cooked record (magic, version and id are left alone).
/// @param data Material.
/// @param[out] out Record to fill.
inline void MaterialToCooked(const MaterialData& data, NoxMatFile& out) {
    out.texture                  = data.texture;
    out.metallicRoughnessTexture = data.metallicRoughnessTexture;
    out.normalTexture            = data.normalTexture;
    out.occlusionTexture         = data.occlusionTexture;
    out.emissiveTexture          = data.emissiveTexture;
    out.tint                     = data.tint;
    out.emissive                 = data.emissive;
    out.metallic                 = data.metallic;
    out.roughness                = data.roughness;
    out.normalStrength           = data.normalStrength;
    out.occlusionStrength        = data.occlusionStrength;
    out.emissiveIntensity        = data.emissiveIntensity;
    out.alphaCutoff              = data.alphaCutoff;
    out.alphaMode                = static_cast<uint32_t>(data.alphaMode);
    out.reserved                 = 0;
}

/// Reads a material's fields from a cooked record.
/// @param cooked Record (its header is not checked here).
/// @return The material.
inline MaterialData MaterialFromCooked(const NoxMatFile& cooked) {
    MaterialData data;
    data.texture                  = cooked.texture;
    data.metallicRoughnessTexture = cooked.metallicRoughnessTexture;
    data.normalTexture            = cooked.normalTexture;
    data.occlusionTexture         = cooked.occlusionTexture;
    data.emissiveTexture          = cooked.emissiveTexture;
    data.tint                     = cooked.tint;
    data.emissive                 = cooked.emissive;
    data.metallic                 = cooked.metallic;
    data.roughness                = cooked.roughness;
    data.normalStrength           = cooked.normalStrength;
    data.occlusionStrength        = cooked.occlusionStrength;
    data.emissiveIntensity        = cooked.emissiveIntensity;
    data.alphaCutoff              = cooked.alphaCutoff;
    data.alphaMode                = static_cast<MaterialAlphaMode>(cooked.alphaMode);
    return data;
}