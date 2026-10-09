#include "reflected_json.hpp"

#include <cstdio>
#include <cstring>

// ── reflected_json.cpp ─────────────────────────────────────────────────────
// Moved out of scene_serializer.cpp unchanged (Phase 21, Step 1) so scenes,
// the hot-reload snapshot and settings files share one implementation of
// "a reflected struct as JSON". Scene output is byte-for-byte what it was.

namespace ReflectedJson {

std::string IdText(const AssetID id) {
    char text[AssetID::kStringSize];
    id.ToString(text, sizeof(text));
    return text;
}

std::string TintText(const uint32_t tint) {
    char text[9];
    snprintf(text, sizeof(text), "%08X", tint);
    return text;
}

bool ParseTint(const std::string& text, uint32_t* out) {
    if (text.size() != 8) return false;
    uint32_t value = 0;
    for (const char c : text) {
        uint32_t digit;
        if (c >= '0' && c <= '9')      digit = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') digit = static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = static_cast<uint32_t>(c - 'A' + 10);
        else return false;
        value = (value << 4) | digit;
    }
    *out = value;
    return true;
}

// nlohmann's indented output puts every array element on its own line. Arrays
// of plain numbers (the vec3s) read far better on one line:
//   "position": [0.1, 5.0, 0.0]
// Collapses every '[' ... ']' whose contents are only numbers, commas and
// whitespace. Strings never contain a raw newline in JSON, so a '[' inside a
// string can't be followed by the newline this looks for.
std::string CollapseNumberArrays(const std::string& text) {
    std::string out;
    out.reserve(text.size());

    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '[' || i + 1 >= text.size() || text[i + 1] != '\n') {
            out += text[i];
            continue;
        }

        const size_t close = text.find(']', i);
        bool numbersOnly = close != std::string::npos;
        for (size_t j = i + 1; numbersOnly && j < close; ++j)
            numbersOnly = strchr("0123456789-+.eE, \n", text[j]) != nullptr;
        if (!numbersOnly) {
            out += text[i];
            continue;
        }

        // Rebuild "[a, b, c]" from the comma-separated values
        out += '[';
        bool first = true;
        size_t start = i + 1;
        while (start < close) {
            size_t end = text.find(',', start);
            if (end == std::string::npos || end > close) end = close;
            std::string value;
            for (size_t k = start; k < end; ++k)
                if (text[k] != ' ' && text[k] != '\n') value += text[k];
            if (!value.empty()) {
                if (!first) out += ", ";
                out += value;
                first = false;
            }
            start = end + 1;
        }
        out += ']';
        i = close;
    }
    return out;
}

OrderedJson Vec3Json(const vec3& v) { return OrderedJson::array({v.x, v.y, v.z}); }

OrderedJson WriteFields(const ComponentInfo& info, const void* value, const bool allFields) {
    OrderedJson out = OrderedJson::object();

    for (uint32_t i = 0; i < info.fieldCount; ++i) {
        const FieldInfo& field = info.fields[i];
        if (!allFields && !IsFieldActive(field, value)) continue; // VisibleIf: not part of the data right now
        // Transient (Phase 29): runtime state never goes into a file. The
        // hot-reload snapshot (allFields) keeps it, so a character in mid-air
        // stays in mid-air across a game.dll rebuild.
        if (!allFields && (field.flags & FieldFlags::Transient)) continue;
        const void* p = FieldPtr(field, value);

        switch (field.type) {
            case FieldType::Bool:  out[field.name] = *static_cast<const bool*>(p); break;
            case FieldType::Int32: out[field.name] = *static_cast<const int32_t*>(p); break;
            case FieldType::UInt32: {
                const uint32_t v = *static_cast<const uint32_t*>(p);
                if (field.flags & FieldFlags::Color) out[field.name] = TintText(v);
                else out[field.name] = v;
                break;
            }
            case FieldType::Float: out[field.name] = *static_cast<const float*>(p); break;
            case FieldType::Vec3:  out[field.name] = Vec3Json(*static_cast<const vec3*>(p)); break;
            case FieldType::Vec4: {
                const vec4& v = *static_cast<const vec4*>(p);
                out[field.name] = OrderedJson::array({v.x, v.y, v.z, v.w});
                break;
            }
            case FieldType::AssetID: {
                const AssetID& id = *static_cast<const AssetID*>(p);
                out[field.name] = id.IsValid() ? OrderedJson(IdText(id)) : OrderedJson(nullptr);
                break;
            }
            case FieldType::Enum: {
                uint32_t raw = 0;
                std::memcpy(&raw, p, field.enumInfo->size); // little-endian: low bytes first
                out[field.name] = raw < field.enumInfo->count ? field.enumInfo->names[raw] : "";
                break;
            }
            case FieldType::FixedString: {
                const char* text = static_cast<const char*>(p);
                out[field.name] = std::string(text, strnlen(text, field.size));
                break;
            }
            case FieldType::EntityRef: { // same text form as an asset (Phase 29)
                const EntityUUID& id = *static_cast<const EntityUUID*>(p);
                out[field.name] = id.IsValid() ? OrderedJson(IdText({id.hi, id.lo})) : OrderedJson(nullptr);
                break;
            }
        }
    }
    return out;
}

std::string ReadField(const FieldInfo& field, const Json& json, void* value, const bool legacyFile,
                      const size_t legacyMaterialCount, uint32_t* legacyIndex) {
    uint32_t unusedIndex = kNoLegacyIndex;
    if (!legacyIndex) legacyIndex = &unusedIndex;
    *legacyIndex = kNoLegacyIndex;
    void* p = FieldPtr(field, value);

    auto checkRange = [&](const float v) -> std::string {
        if (field.hasRange && (v < field.rangeMin || v > field.rangeMax)) {
            char text[96];
            snprintf(text, sizeof(text), "%g is outside %g to %g", v, field.rangeMin, field.rangeMax);
            return text;
        }
        return {};
    };

    switch (field.type) {
        case FieldType::Bool:
            if (!json.is_boolean()) return "expected true or false";
            *static_cast<bool*>(p) = json.get<bool>();
            return {};

        case FieldType::Int32: {
            if (!json.is_number_integer()) return "expected an integer";
            const int64_t v = json.get<int64_t>();
            if (v < INT32_MIN || v > INT32_MAX) return "does not fit in 32 bits";
            if (std::string range = checkRange(static_cast<float>(v)); !range.empty()) return range;
            *static_cast<int32_t*>(p) = static_cast<int32_t>(v);
            return {};
        }

        case FieldType::UInt32: {
            if (field.flags & FieldFlags::Color) {
                uint32_t tint = 0;
                if (!json.is_string() || !ParseTint(json.get_ref<const std::string&>(), &tint))
                    return "expected 8 hex digits";
                *static_cast<uint32_t*>(p) = tint;
                return {};
            }
            if (!json.is_number_unsigned() || json.get<uint64_t>() > UINT32_MAX)
                return "expected a 32-bit non-negative integer";
            const auto v = static_cast<uint32_t>(json.get<uint64_t>());
            if (std::string range = checkRange(static_cast<float>(v)); !range.empty()) return range;
            *static_cast<uint32_t*>(p) = v;
            return {};
        }

        case FieldType::Float: {
            if (!json.is_number()) return "expected a number";
            const auto v = json.get<float>();
            if (std::string range = checkRange(v); !range.empty()) return range;
            *static_cast<float*>(p) = v;
            return {};
        }

        case FieldType::Vec3:
        case FieldType::Vec4: {
            const size_t count = field.type == FieldType::Vec3 ? 3 : 4;
            if (!json.is_array() || json.size() != count)
                return count == 3 ? "expected 3 numbers" : "expected 4 numbers";
            float v[4] = {};
            for (size_t i = 0; i < count; ++i) {
                if (!json[i].is_number()) return count == 3 ? "expected 3 numbers" : "expected 4 numbers";
                v[i] = json[i].get<float>();
                if (std::string range = checkRange(v[i]); !range.empty()) return range;
            }
            std::memcpy(p, v, count * sizeof(float));
            return {};
        }

        case FieldType::AssetID: {
            if (json.is_null()) {
                *static_cast<AssetID*>(p) = INVALID_ASSET;
                return {};
            }
            // v1 / v2: a material field holds an index into the file's
            // materials table. It loads as "no material" and is reported, so
            // the editor's migration (Phase 19, Step 4) can fill it in.
            if (legacyFile && field.assetType == AssetType::Material) {
                if (!json.is_number_unsigned()) return "expected a materials index or null";
                if (json.get<uint64_t>() >= legacyMaterialCount)
                    return std::to_string(json.get<uint64_t>()) + " is out of range (" +
                           std::to_string(legacyMaterialCount) + " materials)";
                *legacyIndex                 = static_cast<uint32_t>(json.get<uint64_t>());
                *static_cast<AssetID*>(p) = INVALID_ASSET;
                return {};
            }
            AssetID id;
            if (!json.is_string() || !AssetID::FromString(json.get_ref<const std::string&>().c_str(), &id))
                return "expected a UUID string or null";
            *static_cast<AssetID*>(p) = id;
            return {};
        }

        case FieldType::Enum: {
            if (!json.is_string()) return "expected one of the enum's names";
            const std::string& name = json.get_ref<const std::string&>();
            for (uint32_t i = 0; i < field.enumInfo->count; ++i) {
                if (name != field.enumInfo->names[i]) continue;
                std::memcpy(p, &i, field.enumInfo->size); // little-endian: low bytes first
                return {};
            }
            return "'" + name + "' is not one of the enum's names";
        }

        case FieldType::FixedString: {
            if (!json.is_string()) return "expected a string";
            const std::string& text = json.get_ref<const std::string&>();
            if (text.size() >= field.size)
                return "longer than " + std::to_string(field.size - 1) + " characters";
            std::memset(p, 0, field.size);
            std::memcpy(p, text.data(), text.size());
            return {};
        }

        case FieldType::EntityRef: {
            // Not checked against the scene: the entity may come later in
            // the file, and a missing one simply resolves to nothing
            if (json.is_null()) {
                *static_cast<EntityUUID*>(p) = INVALID_ENTITY_UUID;
                return {};
            }
            EntityUUID id;
            if (!json.is_string() || !EntityUUID::FromString(json.get_ref<const std::string&>().c_str(), &id))
                return "expected an entity UUID string or null";
            *static_cast<EntityUUID*>(p) = id;
            return {};
        }
    }
    return "unknown field type";
}

} // namespace ReflectedJson