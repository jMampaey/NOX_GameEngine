#pragma once

#include "settings.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>

// ── Settings test helpers (Phase 21, Step 6) ───────────────────────────────
// Generic over reflection, so every settings type — including ones added
// later — is covered without touching the tests.

namespace SettingsTest {

    // A new value for one field, inside its Range, different from the
    // current one where possible
    inline void Perturb(const FieldInfo& field, void* value, std::mt19937& rng) {
        void* p = FieldPtr(field, value);
        auto  real = [&](const float fallbackMin, const float fallbackMax) {
            const float lo = field.hasRange ? field.rangeMin : fallbackMin;
            const float hi = field.hasRange ? field.rangeMax : fallbackMax;
            return std::uniform_real_distribution<float>(lo, hi)(rng);
        };
        switch (field.type) {
            case FieldType::Bool: *static_cast<bool*>(p) = !*static_cast<bool*>(p); break;
            case FieldType::Int32:
                *static_cast<int32_t*>(p) = static_cast<int32_t>(std::lround(real(-1000.f, 1000.f)));
                break;
            case FieldType::UInt32:
                if (field.flags & FieldFlags::Color) *static_cast<uint32_t*>(p) = static_cast<uint32_t>(rng());
                else *static_cast<uint32_t*>(p) = static_cast<uint32_t>(std::lround(real(0.f, 1000.f)));
                break;
            case FieldType::Float: *static_cast<float*>(p) = real(-1000.f, 1000.f); break;
            case FieldType::Vec3:
            case FieldType::Vec4: {
                const int    count = field.type == FieldType::Vec3 ? 3 : 4;
                const float  lo    = (field.flags & FieldFlags::Color) ? 0.f : -1000.f;
                const float  hi    = (field.flags & FieldFlags::Color) ? 1.f : 1000.f;
                auto*        v     = static_cast<float*>(p);
                for (int i = 0; i < count; ++i) v[i] = real(lo, hi);
                break;
            }
            case FieldType::AssetID: {
                AssetID id;
                id.hi = (static_cast<uint64_t>(rng()) << 32) | rng() | 1u;
                id.lo = (static_cast<uint64_t>(rng()) << 32) | rng();
                *static_cast<AssetID*>(p) = id;
                break;
            }
            case FieldType::EntityRef: { // Phase 29
                EntityUUID id;
                id.hi = (static_cast<uint64_t>(rng()) << 32) | rng() | 1u;
                id.lo = (static_cast<uint64_t>(rng()) << 32) | rng();
                *static_cast<EntityUUID*>(p) = id;
                break;
            }
            case FieldType::Enum: {
                const uint32_t index = static_cast<uint32_t>(rng() % field.enumInfo->count);
                std::memcpy(p, &index, field.enumInfo->size);
                break;
            }
            case FieldType::FixedString: {
                auto*        text   = static_cast<char*>(p);
                const size_t length = 1 + rng() % (field.size > 2 ? field.size - 2 : 1);
                std::memset(text, 0, field.size);
                for (size_t i = 0; i < length; ++i) text[i] = "abcdefghijklmnopqrstuvwxyz/._ -"[rng() % 31];
                break;
            }
        }
    }

    // Every field of the entry changed; reverted to the old value if the
    // type's Validate rejects the combination
    inline void PerturbAll(const SettingsEntry& entry, std::mt19937& rng) {
        std::string before(static_cast<const char*>(entry.value), entry.info->size);
        for (uint32_t i = 0; i < entry.info->fieldCount; ++i) Perturb(entry.info->fields[i], entry.value, rng);
        if (ValidationError error; !ValidateComponent(*entry.info, entry.value, error))
            std::memcpy(entry.value, before.data(), before.size());
    }

    // Field by field (padding bytes don't count); strings up to their NUL
    inline bool FieldsEqual(const ComponentInfo& info, const void* a, const void* b) {
        for (uint32_t i = 0; i < info.fieldCount; ++i) {
            const FieldInfo& field = info.fields[i];
            const void*      pa    = FieldPtr(field, a);
            const void*      pb    = FieldPtr(field, b);
            if (field.type == FieldType::FixedString) {
                if (std::strncmp(static_cast<const char*>(pa), static_cast<const char*>(pb), field.size) != 0)
                    return false;
            } else if (std::memcmp(pa, pb, field.size) != 0) {
                return false;
            }
        }
        return true;
    }

    // What every loaded value must satisfy: inside each Range, accepted by Validate
    inline bool IsValid(const ComponentInfo& info, const void* value) {
        for (uint32_t i = 0; i < info.fieldCount; ++i) {
            const FieldInfo& field = info.fields[i];
            if (!field.hasRange) continue;
            const void* p = FieldPtr(field, value);
            auto inRange  = [&](const float v) { return v >= field.rangeMin && v <= field.rangeMax; };
            switch (field.type) {
                case FieldType::Int32:  if (!inRange(static_cast<float>(*static_cast<const int32_t*>(p)))) return false; break;
                case FieldType::UInt32:
                    if (!(field.flags & FieldFlags::Color) && !inRange(static_cast<float>(*static_cast<const uint32_t*>(p))))
                        return false;
                    break;
                case FieldType::Float:  if (!inRange(*static_cast<const float*>(p))) return false; break;
                case FieldType::Vec3:
                case FieldType::Vec4: {
                    const auto* v = static_cast<const float*>(p);
                    for (int c = 0; c < (field.type == FieldType::Vec3 ? 3 : 4); ++c)
                        if (!inRange(v[c])) return false;
                    break;
                }
                default: break;
            }
        }
        ValidationError error;
        return ValidateComponent(info, value, error);
    }

    constexpr SettingsScope kScopes[] = {SettingsScope::User, SettingsScope::Project, SettingsScope::EditorState};

} // namespace SettingsTest