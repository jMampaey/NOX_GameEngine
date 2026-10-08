#pragma once

#include "reflection.hpp"
#include "asset_id.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

// ── ReflectedJson (Phase 21, Step 1) ───────────────────────────────────────
//
// A reflected struct (ComponentInfo + FieldInfo) as JSON, field by field
// under the field names. One implementation for everything that saves
// reflected data: .noxscene components, the hot-reload snapshot, settings
// files. Internal to engine.systems.objects — it includes nlohmann, so it
// is not in shared/include and no public header includes it.

namespace ReflectedJson {

// Both use float as their floating-point type. Scene values are floats, and a
// float-typed document writes each value as the SHORTEST text that reads back
// as the same float ("0.1", not "0.10000000149011612") and parses it straight
// to float (no double-then-float double rounding). Round trips stay exact.
using Json        = nlohmann::basic_json<std::map, std::vector, std::string, bool, std::int64_t, std::uint64_t,
                                         float>;            // reading: key order doesn't matter
using OrderedJson = nlohmann::basic_json<nlohmann::ordered_map, std::vector, std::string, bool, std::int64_t,
                                         std::uint64_t, float>; // writing: fixed key order → stable diffs

// A v1 / v2 scene material index that was null, or nothing reported
constexpr uint32_t kNoLegacyIndex = UINT32_MAX;

// Text forms shared with the scene format
std::string IdText(AssetID id);                         // lowercase 8-4-4-4-12
std::string TintText(uint32_t tint);                    // "RRGGBBAA", 8 hex digits
bool        ParseTint(const std::string& text, uint32_t* out);
OrderedJson Vec3Json(const vec3& v);

// Indented output with number arrays on one line: "position": [0.1, 5.0, 0.0]
std::string CollapseNumberArrays(const std::string& text);

// Every field of `value` (an instance of `info`) as an object keyed by field
// name, in declaration order. allFields: also fields VisibleIf hides right
// now (the hot-reload snapshot); otherwise those are left out.
OrderedJson WriteFields(const ComponentInfo& info, const void* value, bool allFields = false);

// Reads one field from JSON into the struct at `value`. Returns an empty
// string on success, or what was wrong (without a location prefix): wrong
// JSON type, out of the field's Range, not an enum name, too long, …
// On failure the field is left as it was.
// legacyFile: a v1 / v2 scene, whose material fields hold an index into its
// materials table (legacyMaterialCount entries) or null; such an index is
// reported in *legacyIndex and the field reads as INVALID_ASSET. Everyone
// else passes false and may pass nullptr for legacyIndex.
std::string ReadField(const FieldInfo& field, const Json& json, void* value, bool legacyFile = false,
                      size_t legacyMaterialCount = 0, uint32_t* legacyIndex = nullptr);

} // namespace ReflectedJson