#pragma once

#include <cstdint>

/// @file
/// Permanent asset identity (AssetID), asset types and cooked file paths.

/// Permanent identity of an asset: a random version-4 UUID (RFC 9562).
///
/// Generated once, stored in the asset's .meta file, and never changed: not on
/// rename, move, re-cook or restart. Compare with MeshHandle / TextureHandle,
/// which are runtime slot indices that change on every hot reload and are
/// never written to disk.
///
/// A 16-byte POD: safe across the DLL boundary, and two integer compares to
/// test for equality. The all-zero value is INVALID_ASSET.
///
/// **Bit layout**, matching the text form 8-4-4-4-12:
/// - #hi = time_low (32) | time_mid (16) | version (4) + time_hi (12)
/// - #lo = variant (2) + clock_seq (14) | node (48)
///
/// Generated IDs have version 0100 and variant 10.
///
/// **Text form:** lowercase, e.g. `3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47`
/// (36 characters + NUL). ToString() always writes lowercase; FromString()
/// also accepts uppercase: strict in what we write, liberal in what we read.
///
/// Generate(), ToString() and FromString() are implemented in
/// engine/core/src/assets/asset_id.cpp, so any target that calls them links
/// engine.core.objects. Code that only stores or compares IDs needs nothing
/// but this header.
struct AssetID {
    uint64_t hi = 0; ///< High 64 bits; see the bit layout above.
    uint64_t lo = 0; ///< Low 64 bits; see the bit layout above.

    /// Returns whether this is a real ID.
    /// @return False only for INVALID_ASSET (all zero).
    [[nodiscard]] constexpr bool IsValid() const { return hi != 0 || lo != 0; }

    /// Compares two IDs.
    /// @param other ID to compare with.
    /// @return True if both halves are equal.
    constexpr bool operator==(const AssetID& other) const { return hi == other.hi && lo == other.lo; }

    /// Compares two IDs.
    /// @param other ID to compare with.
    /// @return True if the IDs differ.
    constexpr bool operator!=(const AssetID& other) const { return !(*this == other); }

    /// Length of the text form, including the terminating NUL.
    static constexpr uint32_t kStringSize = 37;

    /// Generates a new random version-4 UUID.
    ///
    /// Thread-safe: each thread has its own generator.
    /// @return A new ID; never INVALID_ASSET.
    [[nodiscard]] static AssetID Generate();

    /// Writes the lowercase 8-4-4-4-12 text form.
    /// @param[out] out Receives the text.
    /// @param size     Size of @p out; at least #kStringSize.
    /// @return False (and an empty string when @p size > 0) if @p out is null
    ///         or @p size is less than #kStringSize.
    bool ToString(char* out, uint32_t size) const;

    /// Parses the 8-4-4-4-12 text form, upper- or lowercase.
    ///
    /// The version and variant bits are not checked: any well-formed UUID is
    /// accepted, including the all-zero one. Check IsValid() if that matters.
    /// @param str      Text to parse.
    /// @param[out] out Receives the ID; untouched on failure.
    /// @return False for a null or malformed string.
    static bool FromString(const char* str, AssetID* out);
};

/// The invalid asset ID (all zero).
constexpr AssetID INVALID_ASSET = {};

static_assert(sizeof(AssetID) == 16, "AssetID must stay a 16-byte POD");

/// Kind of asset.
///
/// New values go at the end: the numbers appear in event payloads.
enum class AssetType : uint32_t {
    Mesh,     ///< Cooked to .noxmesh.
    Texture,  ///< Cooked to .noxtex.
    Material, ///< .noxmat source, cooked to .noxmtl.
    /// A model file (.gltf / .glb) as a whole: a container for the assets
    /// inside it (meshes, skeletons, clips, materials, textures), which are
    /// listed in its .meta as sub-assets with their own IDs. Has no cooked
    /// file of its own and is never loaded at runtime.
    Model,
    /// A model's skin: its joint hierarchy, rest pose and inverse bind
    /// matrices. Always a sub-asset of a Model; cooked to .noxskel (nox_skel.hpp).
    Skeleton,
    /// One of a model's animations, resampled for one skeleton. Always a
    /// sub-asset of a Model; cooked to .noxanim (nox_anim.hpp).
    AnimationClip,
    /// An HDR environment (.hdr, equirectangular): image-based lighting and
    /// the sky. Cooked to .noxenv (nox_env.hpp).
    Environment,
};

/// Builds the cooked file path for an asset: the root, then `uuid.ext`.
///
/// Extensions: `.noxmesh`, `.noxtex`, `.noxmtl`, `.noxskel`, `.noxanim`, `.noxenv`.
/// No separator is added if @p cookedRoot already ends in a slash or a backslash.
/// Never writes a truncated path.
/// @param[out] out  Receives the path.
/// @param size      Size of @p out.
/// @param cookedRoot Folder holding the cooked assets.
/// @param id        The asset.
/// @param type      The asset's type, which picks the extension.
/// @return False (and an empty string when @p size > 0) for a null root, an
///         invalid ID, a type without a cooked file (AssetType::Model), an
///         unknown type, or a buffer that is too small.
bool MakeCookedPath(char* out, uint32_t size, const char* cookedRoot, AssetID id, AssetType type);