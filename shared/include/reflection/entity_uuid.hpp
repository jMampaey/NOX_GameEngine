#pragma once

#include "asset_id.hpp"

#include <cstddef>
#include <cstdint>

/// @file
/// Permanent entity identity (EntityUUID).

/// Permanent identity of an entity: a random version-4 UUID.
///
/// Given to every entity when it is created and saved with it in the
/// .noxscene file. Compare with EntityID, the runtime slot in the ECS, which
/// changes whenever an entity is destroyed and recreated: a deleted subtree
/// restored by undo, a scene reopened, Play then Stop.
///
/// Anything that must find "the same entity" again later stores its
/// EntityUUID and looks it up with IScene::FindEntityByUUID: undo commands
/// today, and later prefab overrides and saved entity references.
///
/// A separate type from AssetID on purpose, so an entity UUID can never be
/// passed where an asset is expected. It uses the same generator and text
/// form (8-4-4-4-12, lowercase), so the functions forward to AssetID. Calling
/// them links engine.core.objects (asset_id.cpp); storing and comparing needs
/// nothing but this header.
///
/// A 16-byte POD, safe across the DLL boundary. All-zero is INVALID_ENTITY_UUID.
struct EntityUUID {
    uint64_t hi = 0; ///< High 64 bits; same layout as AssetID::hi.
    uint64_t lo = 0; ///< Low 64 bits; same layout as AssetID::lo.

    /// Returns whether this is a real UUID.
    /// @return False only for INVALID_ENTITY_UUID (all zero).
    [[nodiscard]] constexpr bool IsValid() const { return hi != 0 || lo != 0; }

    /// Compares two UUIDs.
    /// @param other UUID to compare with.
    /// @return True if both halves are equal.
    constexpr bool operator==(const EntityUUID& other) const { return hi == other.hi && lo == other.lo; }

    /// Compares two UUIDs.
    /// @param other UUID to compare with.
    /// @return True if the UUIDs differ.
    constexpr bool operator!=(const EntityUUID& other) const { return !(*this == other); }

    /// Length of the text form, including the terminating NUL.
    static constexpr uint32_t kStringSize = AssetID::kStringSize;

    /// Generates a new random version-4 UUID.
    /// @return A new UUID; never INVALID_ENTITY_UUID.
    [[nodiscard]] static EntityUUID Generate() {
        const AssetID id = AssetID::Generate();
        return {id.hi, id.lo};
    }

    /// Writes the lowercase 8-4-4-4-12 text form; same contract as AssetID::ToString.
    /// @param[out] out Receives the text.
    /// @param size     Size of @p out; at least #kStringSize.
    /// @return False if @p out is null or @p size is too small.
    bool ToString(char* out, const uint32_t size) const { return AssetID{hi, lo}.ToString(out, size); }

    /// Parses the 8-4-4-4-12 text form; same contract as AssetID::FromString.
    /// @param str      Text to parse.
    /// @param[out] out Receives the UUID; untouched on failure.
    /// @return False for a null or malformed string, or a null @p out.
    static bool FromString(const char* str, EntityUUID* out) {
        AssetID id;
        if (!out || !AssetID::FromString(str, &id)) return false;
        *out = {id.hi, id.lo};
        return true;
    }
};

/// The invalid entity UUID (all zero).
constexpr EntityUUID INVALID_ENTITY_UUID = {};

static_assert(sizeof(EntityUUID) == 16, "EntityUUID must stay a 16-byte POD");

/// Hash for EntityUUID in unordered containers.
///
/// The bits are random, so mixing the two halves is enough.
struct EntityUUIDHash {
    /// @param id UUID to hash.
    /// @return The hash.
    size_t operator()(const EntityUUID& id) const noexcept {
        return static_cast<size_t>(id.hi ^ (id.lo * 0x9E3779B97F4A7C15ull));
    }
};