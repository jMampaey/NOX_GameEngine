#include "asset_id.hpp"

#include <cstdio>
#include <cstring>
#include <random>

// ── Generation ─────────────────────────────────────────────────────────────

AssetID AssetID::Generate() {
    // One generator per thread, seeded from the OS entropy source
    // (std::random_device is backed by the system CSPRNG on MSVC). Eight
    // 32-bit words give the 64-bit Mersenne Twister a properly random state
    // instead of a single 32-bit seed.
    thread_local std::mt19937_64 rng = [] {
        std::random_device device;
        std::seed_seq seed{device(), device(), device(), device(), device(), device(), device(), device()};
        return std::mt19937_64(seed);
    }();

    AssetID id;
    id.hi = rng();
    id.lo = rng();

    // Version 4: the top nibble of the third group (hi bits 15..12) = 0100
    id.hi = (id.hi & ~0x000000000000F000ull) | 0x0000000000004000ull;
    // Variant 10: the top two bits of the fourth group (lo bits 63..62)
    id.lo = (id.lo & ~0xC000000000000000ull) | 0x8000000000000000ull;

    // The version bit alone makes the ID non-zero, so it is always valid
    return id;
}

// ── Text form ──────────────────────────────────────────────────────────────

bool AssetID::ToString(char* out, const uint32_t size) const {
    if (!out) return false;
    if (size < kStringSize) {
        if (size > 0) out[0] = '\0';
        return false;
    }

    snprintf(out, size, "%08x-%04x-%04x-%04x-%012llx",
             static_cast<uint32_t>(hi >> 32),
             static_cast<uint32_t>((hi >> 16) & 0xFFFF),
             static_cast<uint32_t>(hi & 0xFFFF),
             static_cast<uint32_t>(lo >> 48),
             static_cast<unsigned long long>(lo & 0x0000FFFFFFFFFFFFull));
    return true;
}

namespace {
    // Value of one hex digit, or -1 if c isn't one
    int HexValue(const char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool IsHyphenPosition(const size_t i) { return i == 8 || i == 13 || i == 18 || i == 23; }
}

bool AssetID::FromString(const char* str, AssetID* out) {
    if (!str || !out) return false;
    if (strlen(str) != kStringSize - 1) return false;

    // 32 hex digits, most significant first; the first 16 fill hi, the rest lo
    AssetID parsed;
    uint32_t digitCount = 0;
    for (size_t i = 0; i < kStringSize - 1; ++i) {
        if (IsHyphenPosition(i)) {
            if (str[i] != '-') return false;
            continue;
        }

        const int value = HexValue(str[i]);
        if (value < 0) return false;

        uint64_t& half = digitCount < 16 ? parsed.hi : parsed.lo;
        half = (half << 4) | static_cast<uint64_t>(value);
        ++digitCount;
    }

    *out = parsed;
    return true;
}

// ── Cooked paths ───────────────────────────────────────────────────────────

bool MakeCookedPath(char* out, const uint32_t size, const char* cookedRoot, const AssetID id, const AssetType type) {
    if (!out || size == 0) return false;
    out[0] = '\0';
    if (!cookedRoot || !id.IsValid()) return false;

    const char* extension = nullptr;
    switch (type) {
        case AssetType::Mesh:          extension = ".noxmesh"; break;
        case AssetType::Texture:       extension = ".noxtex";  break;
        case AssetType::Material:      extension = ".noxmtl";  break;
        case AssetType::Model:         break; // a container: its sub-assets have the cooked files
        case AssetType::Skeleton:      extension = ".noxskel"; break;
        case AssetType::AnimationClip: extension = ".noxanim"; break;
        case AssetType::Environment:   extension = ".noxenv";  break;
    }
    if (!extension) return false; // a model, or an out-of-range enum value

    char uuid[AssetID::kStringSize];
    id.ToString(uuid, sizeof(uuid));

    const size_t rootLength = strlen(cookedRoot);
    const bool   hasSlash   = rootLength > 0 && (cookedRoot[rootLength - 1] == '/' || cookedRoot[rootLength - 1] == '\\');
    const char*  separator  = (rootLength == 0 || hasSlash) ? "" : "/";

    const int written = snprintf(out, size, "%s%s%s%s", cookedRoot, separator, uuid, extension);
    if (written < 0 || static_cast<uint32_t>(written) >= size) {
        out[0] = '\0'; // too small — never hand back a truncated path
        return false;
    }
    return true;
}