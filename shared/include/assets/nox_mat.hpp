#pragma once
#include <cstdint>

#include "asset_id.hpp"

/// @file
/// Materials: the .noxmat source format and the .noxmtl cooked format.
///
/// ## Source: .noxmat
/// `<name>.noxmat` in game/assets is small JSON that a person can read, diff
/// and merge. It's written by the editor and read by the cooker only:
/// @code{.json}
/// {
///   "format": "noxmat",
///   "version": 1,
///   "texture": "e40e…-…" | null,
///   "tint": "FFFFFFFF"
/// }
/// @endcode
/// The material's name is its file name, like every asset. Unknown keys are
/// an error, so a typo doesn't silently fall back to a default.
///
/// ## Cooked: .noxmtl
/// `<cookedDir>/<uuid>.noxmtl` is one fixed 48-byte NoxMatFile and nothing
/// else. It's binary rather than a copy of the JSON because the runtime side
/// (MaterialRegistry in engine.core) is kept free of nlohmann-json, and
/// because the magic/version header lets the scanner spot stale cooks the
/// same way it does for .noxmesh and .noxtex. The cooked extension differs
/// from the source's, so the two can never be mistaken for each other.
///
/// ## Versioning
/// Bump NOXMAT_SOURCE_VERSION when the JSON changes (the cooker rejects newer
/// files with a clear message). Bump NOX_MAT_VERSION when the binary layout
/// changes (stale cooks are redone).

/// File extension of material source files.
constexpr const char* NOXMAT_SOURCE_EXTENSION = ".noxmat";
/// Current .noxmat (JSON) version.
constexpr uint32_t    NOXMAT_SOURCE_VERSION   = 1;

/// Magic number at the start of every .noxmtl file ('NMAT' in little-endian).
constexpr uint32_t NOX_MAT_MAGIC   = 0x54414D4E;
/// Current .noxmtl (binary) version.
constexpr uint32_t NOX_MAT_VERSION = 1;

/// The whole contents of a cooked .noxmtl file.
struct NoxMatFile {
    uint32_t magic;    ///< Must equal NOX_MAT_MAGIC.
    uint32_t version;  ///< Must equal NOX_MAT_VERSION.
    AssetID  id;       ///< The material this file was cooked from.
    AssetID  texture;  ///< Texture asset; INVALID_ASSET = untextured.
    uint32_t tint;     ///< Packed RGBA (Math::PackRGBA layout).
    uint32_t reserved; ///< Always 0; keeps the struct a multiple of 8.
};
static_assert(sizeof(NoxMatFile) == 48, "NoxMatFile must be 48 bytes");