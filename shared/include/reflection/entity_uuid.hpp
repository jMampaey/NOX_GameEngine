#pragma once

#include "asset_id.hpp"

#include <cstddef>
#include <cstdint>

// ── EntityUUID ─────────────────────────────────────────────────────────────
//
// Permanent identity of an entity (Phase 20, Step 1): a random version-4
// UUID, given to every entity when it is created and saved with it in the
// .noxscene file (v4). Compare with EntityID, the runtime slot in the ECS,
// which changes whenever an entity is destroyed and recreated — a deleted
// subtree restored by undo, a scene reopened, Play → Stop.
//
// Anything that must find "the same entity" again later stores its
// EntityUUID and looks it up with IScene::FindEntityByUUID: undo commands
// now, prefab overrides (Phase 32) and saved entity references (the
// third-person camera's target, Phase 28) later.
//
// A separate type from AssetID on purpose — an entity UUID can never be
// passed where an asset is expected — but the same generator and text form
// (8-4-4-4-12, lowercase), so the inline functions below forward to AssetID.
// Calling them links engine.core.objects (asset_id.cpp); storing and
// comparing needs nothing but this header.
//
// 16-byte POD, safe across the DLL boundary. All-zero is INVALID_ENTITY_UUID.

struct EntityUUID {
    uint64_t hi = 0;
    uint64_t lo = 0;

    [[nodiscard]] constexpr bool IsValid() const { return hi != 0 || lo != 0; }

    constexpr bool operator==(const EntityUUID& other) const { return hi == other.hi && lo == other.lo; }
    constexpr bool operator!=(const EntityUUID& other) const { return !(*this == other); }

    // Length of the text form including the terminating NUL
    static constexpr uint32_t kStringSize = AssetID::kStringSize;

    // New random version-4 UUID. Never returns INVALID_ENTITY_UUID.
    [[nodiscard]] static EntityUUID Generate() {
        const AssetID id = AssetID::Generate();
        return {id.hi, id.lo};
    }

    // Same contract as AssetID::ToString / FromString
    bool ToString(char* out, const uint32_t size) const { return AssetID{hi, lo}.ToString(out, size); }

    static bool FromString(const char* str, EntityUUID* out) {
        AssetID id;
        if (!out || !AssetID::FromString(str, &id)) return false;
        *out = {id.hi, id.lo};
        return true;
    }
};

constexpr EntityUUID INVALID_ENTITY_UUID = {};

static_assert(sizeof(EntityUUID) == 16, "EntityUUID must stay a 16-byte POD");

// For unordered containers. The bits are random, so mixing the two halves is
// enough.
struct EntityUUIDHash {
    size_t operator()(const EntityUUID& id) const noexcept {
        return static_cast<size_t>(id.hi ^ (id.lo * 0x9E3779B97F4A7C15ull));
    }
};