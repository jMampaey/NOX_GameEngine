#pragma once

#include <cstdint>

// ── AssetID ────────────────────────────────────────────────────────────────
//
// Permanent identity of an asset: a random version-4 UUID (RFC 9562) that is
// generated once, stored in the asset's .meta file and never changes — not on
// rename, move, re-cook or restart. Compare with MeshHandle / TextureHandle,
// which are runtime slot indices that change on every hot reload and are
// never written to disk (Phase 13, Decision 1).
//
// 16-byte POD: safe across the DLL boundary, two integer compares to test for
// equality. The all-zero value is INVALID_ASSET.
//
// Bit layout, matching the text form 8-4-4-4-12:
//   hi = time_low (32) | time_mid (16) | version (4) + time_hi (12)
//   lo = variant (2) + clock_seq (14) | node (48)
// Generated IDs have version = 0100 and variant = 10.
//
// Text form: lowercase "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47" (36 chars + NUL).
// ToString always writes lowercase; FromString also accepts uppercase — strict
// in what we write, liberal in what we read.
//
// The functions are implemented in engine/core/src/assets/asset_id.cpp, so any
// target that calls them links engine.core.objects. Code that only stores or
// compares IDs needs nothing but this header.

struct AssetID {
    uint64_t hi = 0;
    uint64_t lo = 0;

    [[nodiscard]] constexpr bool IsValid() const { return hi != 0 || lo != 0; }

    constexpr bool operator==(const AssetID& other) const { return hi == other.hi && lo == other.lo; }
    constexpr bool operator!=(const AssetID& other) const { return !(*this == other); }

    // Length of the text form including the terminating NUL
    static constexpr uint32_t kStringSize = 37;

    // New random version-4 UUID. Never returns INVALID_ASSET.
    // Thread-safe: each thread has its own generator.
    [[nodiscard]] static AssetID Generate();

    // Writes the lowercase 8-4-4-4-12 form. Returns false (and writes an empty
    // string when size > 0) if out is null or size < kStringSize.
    bool ToString(char* out, uint32_t size) const;

    // Parses the 8-4-4-4-12 form, upper- or lowercase. Returns false and
    // leaves *out untouched for a null or malformed string. Does not require
    // version/variant bits — any well-formed UUID is accepted, including the
    // all-zero one (check IsValid() if that matters to the caller).
    static bool FromString(const char* str, AssetID* out);
};

constexpr AssetID INVALID_ASSET = {};

static_assert(sizeof(AssetID) == 16, "AssetID must stay a 16-byte POD");

enum class AssetType : uint32_t {
    Mesh,
    Texture,
    Material, // Phase 19: .noxmat source → .noxmtl cooked
};

// Builds the cooked file path for an asset: "<cookedRoot>/<uuid>.noxmesh",
// ".noxtex" or ".noxmtl". No separator is added if cookedRoot already ends in '/' or '\'.
// Returns false (and writes an empty string when size > 0) for a null root,
// an invalid ID, an unknown type, or a buffer that is too small — never a
// truncated path.
bool MakeCookedPath(char* out, uint32_t size, const char* cookedRoot, AssetID id, AssetType type);