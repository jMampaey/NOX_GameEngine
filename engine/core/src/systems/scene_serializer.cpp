#include "scene_serializer.hpp"
#include "file_utils.hpp"
#include "component_registry.hpp"
#include "log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

// ── scene_serializer.cpp ───────────────────────────────────────────────────
// Save:  IScene → SceneData → JSON text
// Load:  JSON text → SceneData (parsed AND validated) → IScene
//        (v1 / v2 files also hand back their old materials table — Phase 19)
// SceneData is the plain intermediate form; nothing touches the live scene
// until a file has been fully validated into it.
//
// Generic components (Phase 17, Step 4a) are written per entity under an
// optional "components" object, keyed by component name, each field by name:
//   "components": { "game.Health": { "current": 80.0, "max": 100.0 } }
// They are read and written through reflection, using the registry the scene
// points to (IScene::GetComponentRegistry). A component whose name isn't
// registered is kept as raw JSON (IScene unresolved components) and written
// back unchanged, so loading a scene without game.dll never loses data.

namespace {

// Both use float as their floating-point type. Scene values are floats, and a
// float-typed document writes each value as the SHORTEST text that reads back
// as the same float ("0.1", not "0.10000000149011612") and parses it straight
// to float (no double-then-float double rounding). Round trips stay exact.
using Json        = nlohmann::basic_json<std::map, std::vector, std::string, bool, std::int64_t, std::uint64_t,
                                         float>;            // reading: key order doesn't matter
using OrderedJson = nlohmann::basic_json<nlohmann::ordered_map, std::vector, std::string, bool, std::int64_t,
                                         std::uint64_t, float>; // writing: fixed key order → stable diffs

constexpr size_t kMaxSceneFileSize = 64u * 1024u * 1024u;

// ── Intermediate form ──────────────────────────────────────────────────────

// A v1 / v2 file's materials table entry (Phase 19: materials are assets
// now; the table is only read, for migration)
struct MaterialData {
    std::string name;
    AssetID     texture = INVALID_ASSET;
    uint32_t    tint    = 0xFFFFFFFF;
};

constexpr uint32_t kFirstAssetMaterialVersion = 3; // older files have a materials table
constexpr uint32_t kFirstEntityUUIDVersion    = 4; // older files get generated entity UUIDs

// One generic component of one entity. Exactly one form is used:
//   info != nullptr  → registered: `bytes` holds the parsed, validated value
//   info == nullptr  → unresolved: `rawJson` holds the object as written
struct ComponentData {
    std::string                name;
    const ComponentInfo*       info = nullptr;
    std::vector<unsigned char> bytes;
    std::string                rawJson;
    // v1 / v2 only: (field index, materials-table index) of material fields
    // that held a table index. Those fields load as INVALID_ASSET.
    std::vector<std::pair<uint32_t, uint32_t>> legacyMaterials;
};

struct EntityData {
    std::string   name;
    EntityUUID    uuid;        // v4+; INVALID_ENTITY_UUID for older files
    int32_t       parent = -1; // index into SceneData::entities, < own index; -1 = root
    uint32_t      order  = 0;  // position among its siblings
    vec3          position;
    vec3          rotation;
    vec3          scale  = {1.f, 1.f, 1.f};

    bool          hasMesh = false;
    AssetID       mesh;

    bool          hasMaterial   = false;
    uint32_t      materialIndex = 0; // index into SceneData::materials
    uint32_t      tintOverride  = 0xFFFFFFFF;

    bool          hasRigidBody = false;
    RigidBodyDesc rigidBody;

    bool          hasCamera = false;
    CameraDesc    camera;

    bool          debugShowcase = false;

    std::vector<ComponentData> components;
};

struct SceneData {
    std::vector<MaterialData> materials; // v1 / v2 files only
    std::vector<EntityData>   entities;
};

// ── Results ────────────────────────────────────────────────────────────────

SceneResult Ok() {
    SceneResult result;
    result.ok = true;
    return result;
}

SceneResult Fail(const char* format, ...) {
    SceneResult result;
    va_list args;
    va_start(args, format);
    vsnprintf(result.message, sizeof(result.message), format, args);
    va_end(args);
    return result;
}

// ── Small conversions ──────────────────────────────────────────────────────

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

// v1 rigidbody enums (lowercase names). v2 uses the reflected enum names
// (NOX_REFLECT_ENUM in engine/scene/src/components/rigidbody.hpp): "Box", "Dynamic", …
bool ParseShape(const std::string& text, ShapeType* out) {
    if (text == "box")     { *out = ShapeType::Box;     return true; }
    if (text == "sphere")  { *out = ShapeType::Sphere;  return true; }
    if (text == "capsule") { *out = ShapeType::Capsule; return true; }
    return false;
}

bool ParseMotion(const std::string& text, MotionType* out) {
    if (text == "static")    { *out = MotionType::Static;    return true; }
    if (text == "dynamic")   { *out = MotionType::Dynamic;   return true; }
    if (text == "kinematic") { *out = MotionType::Kinematic; return true; }
    return false;
}

OrderedJson Vec3Json(const vec3& v) { return OrderedJson::array({v.x, v.y, v.z}); }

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

constexpr uint32_t kNoMaterialIndex = UINT32_MAX; // a v1 / v2 material field that was null

// ── Capture (live scene → SceneData) ───────────────────────────────────────

// Walks entities depth-first by sibling order, so every parent is recorded
// before its children (Decision 5).
class Capture {
public:
    explicit Capture(IScene* scene) : m_scene(scene) {}

    void AddSubtree(const EntityID entity, const int32_t parentIndex, const uint32_t order) {
        const auto index = static_cast<int32_t>(m_data.entities.size());

        EntityData data;
        char name[64] = {};
        m_scene->GetEntityName(entity, name, sizeof(name));
        data.name   = name;
        data.uuid   = m_scene->GetEntityUUID(entity);
        data.parent = parentIndex;
        data.order  = order;
        // Everything else, engine components included, is a component (v2)
        CaptureComponents(entity, data);

        m_data.entities.push_back(std::move(data));

        // Children, in sibling order
        uint32_t childCount = 0;
        m_scene->GetChildren(entity, nullptr, 0, &childCount);
        std::vector<EntityID> children(childCount);
        if (childCount > 0) m_scene->GetChildren(entity, children.data(), childCount, &childCount);
        for (uint32_t i = 0; i < children.size(); ++i) AddSubtree(children[i], index, i);
    }

    void AddAllRoots() {
        const uint32_t total = m_scene->GetAllEntities(nullptr, 0);
        std::vector<EntityID> roots(total);
        const uint32_t rootCount = total > 0 ? m_scene->GetRootEntities(roots.data(), total) : 0;
        for (uint32_t i = 0; i < rootCount; ++i) AddSubtree(roots[i], -1, i);
    }

    SceneData& Data() { return m_data; }

private:
    void CaptureComponents(const EntityID entity, EntityData& data) {
        const ComponentRegistry* registry = m_scene->GetComponentRegistry();

        const uint32_t typeCount = m_scene->GetComponentTypes(entity, nullptr, 0);
        std::vector<ComponentTypeID> types(typeCount);
        if (typeCount > 0) m_scene->GetComponentTypes(entity, types.data(), typeCount);

        for (const ComponentTypeID type : types) {
            const ComponentInfo* info = registry ? registry->Find(type) : nullptr;
            const void* value = info ? m_scene->GetComponentData(entity, type, info->size) : nullptr;
            if (!value) {
                // Only while game.dll is unloaded: the bytes exist but nothing
                // describes them (the scene always has a registry, Step 5c)
                if (registry)
                    Log::Warning("Scene save: entity '{}' has a component that is not registered; it is not saved",
                                 data.name);
                continue;
            }
            ComponentData component;
            component.name = info->name;
            component.info = info;
            component.bytes.assign(static_cast<const unsigned char*>(value),
                                   static_cast<const unsigned char*>(value) + info->size);
            data.components.push_back(std::move(component));
        }

        const uint32_t unresolved = m_scene->GetUnresolvedComponentCount(entity);
        for (uint32_t i = 0; i < unresolved; ++i) {
            const char* name = nullptr;
            const char* json = nullptr;
            if (!m_scene->GetUnresolvedComponent(entity, i, &name, &json)) continue;
            ComponentData component;
            component.name    = name;
            component.rawJson = json;
            data.components.push_back(std::move(component));
        }
    }

    IScene*   m_scene;
    SceneData m_data;
};

// ── Generic components: write ──────────────────────────────────────────────

// allFields: also write fields VisibleIf currently hides (hot-reload snapshot)
OrderedJson ComponentJson(const ComponentData& component, const bool allFields = false) {
    if (!component.info) {
        // Unresolved: written back exactly as it was read
        OrderedJson raw = OrderedJson::parse(component.rawJson, nullptr, false);
        return raw.is_discarded() ? OrderedJson::object() : raw;
    }

    const ComponentInfo& info  = *component.info;
    const void*          value = component.bytes.data();
    OrderedJson          out   = OrderedJson::object();

    for (uint32_t i = 0; i < info.fieldCount; ++i) {
        const FieldInfo& field = info.fields[i];
        if (!allFields && !IsFieldActive(field, value)) continue; // VisibleIf: not part of the data right now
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
        }
    }
    return out;
}

// ── Write (SceneData → JSON) ───────────────────────────────────────────────

std::string Write(const SceneData& data) {
    OrderedJson root;
    root["format"]  = "noxscene";
    root["version"] = NOX_SCENE_VERSION;
    // v3: no materials table — material fields are asset UUIDs like meshes

    OrderedJson entities = OrderedJson::array();
    for (const EntityData& e : data.entities) {
        OrderedJson entity;
        entity["name"]   = e.name;
        if (e.uuid.IsValid()) {
            char uuid[EntityUUID::kStringSize];
            e.uuid.ToString(uuid, sizeof(uuid));
            entity["uuid"] = uuid;
        }
        entity["parent"] = e.parent;
        entity["order"]  = e.order;

        // v2: every component, engine ones first (the scene's order). Every
        // entity has at least nox.Transform.
        OrderedJson components = OrderedJson::object();
        for (const ComponentData& component : e.components) components[component.name] = ComponentJson(component);
        entity["components"] = std::move(components);

        entities.push_back(std::move(entity));
    }
    root["entities"] = std::move(entities);

    // error_handler_t::replace: a name with invalid UTF-8 is written with
    // U+FFFD instead of throwing — this function must never throw
    return CollapseNumberArrays(root.dump(2, ' ', false, OrderedJson::error_handler_t::replace)) + "\n";
}

// ── Parse + validate (JSON → SceneData) ────────────────────────────────────

// Every accessor checks the type first: with allow_exceptions = false for
// parsing, the only remaining throw sites are typed accessors on the wrong
// type — none of which are ever reached.

bool ReadVec3(const Json& object, const char* key, vec3* out) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_array() || it->size() != 3) return false;
    for (const Json& v : *it)
        if (!v.is_number()) return false;
    *out = {(*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>()};
    return true;
}

// Optional number: absent → keep default; present but not a number → error
bool ReadOptionalFloat(const Json& object, const char* key, float* inOut) {
    const auto it = object.find(key);
    if (it == object.end()) return true;
    if (!it->is_number()) return false;
    *inOut = it->get<float>();
    return true;
}

// ── Generic components: read ───────────────────────────────────────────────

// Reads one field from JSON into the component value at `value`. Returns an
// empty string on success, or what was wrong (without the location prefix).
// legacyFile: a v1 / v2 file, whose material fields hold an index into its
// materials table (legacyMaterialCount entries) or null. Such an index is
// reported in *legacyIndex and the field loads as INVALID_ASSET. In v3 (and in
// snapshot / unresolved JSON, which never had a table) material fields are
// UUIDs like any AssetID. *legacyIndex is kNoMaterialIndex when nothing was
// reported.
std::string ReadField(const FieldInfo& field, const Json& json, void* value, const bool legacyFile,
                      const size_t legacyMaterialCount, uint32_t* legacyIndex) {
    *legacyIndex = kNoMaterialIndex;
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
    }
    return "unknown field type";
}

// Parses entities[entityIndex].components into `out`. Registered components
// are fully validated (field types, ranges, the component's Validate);
// unknown names are kept as raw JSON. Unknown FIELDS of a known component are
// skipped with a warning — the code dropped them, the rest still loads.
// skippedFields (optional): incremented for every unknown field that was skipped
// legacyFile / legacyMaterialCount: a v1 / v2 file and its materials table (see ReadField)
SceneResult ParseComponents(const Json& components, const size_t entityIndex, const ComponentRegistry* registry,
                            const bool legacyFile, const size_t legacyMaterialCount, std::vector<ComponentData>* out,
                            uint32_t* skippedFields = nullptr) {
    if (!components.is_object()) return Fail("entities[%zu].components: not an object", entityIndex);

    for (const auto& item : components.items()) {
        const std::string& name  = item.key();
        const Json&        value = item.value();
        const char* cname = name.c_str();
        if (!value.is_object()) return Fail("entities[%zu].components.%s: not an object", entityIndex, cname);

        ComponentData component;
        component.name = name;
        component.info = registry ? registry->Find(cname) : nullptr;

        if (!component.info) {
            component.rawJson = value.dump(-1, ' ', false, Json::error_handler_t::replace);
            out->push_back(std::move(component));
            continue;
        }

        const ComponentInfo& info = *component.info;
        // The buffer comes from operator new; construct and Validate need T's alignment
        if (info.alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
            return Fail("entities[%zu].components.%s: alignment %u is not supported", entityIndex, cname,
                        info.alignment);

        component.bytes.resize(info.size);
        info.construct(component.bytes.data()); // defaults for every field the file doesn't have

        for (const auto& fieldItem : value.items()) {
            // nox.Material's field was "handle" (a table index) before v3
            const bool         renamed    = legacyFile && name == "nox.Material" && fieldItem.key() == "handle";
            const std::string  fieldName  = renamed ? std::string("material") : fieldItem.key();
            const Json&        fieldValue = fieldItem.value();
            const FieldInfo* field = FindField(info, fieldName.c_str());
            if (!field) {
                Log::Warning("entities[{}].components.{}.{} is not a field of the component; ignored",
                             entityIndex, name, fieldName);
                if (skippedFields) ++*skippedFields;
                continue;
            }
            uint32_t legacyIndex = kNoMaterialIndex;
            if (const std::string error = ReadField(*field, fieldValue, component.bytes.data(), legacyFile,
                                                    legacyMaterialCount, &legacyIndex);
                !error.empty())
                return Fail("entities[%zu].components.%s.%s: %s", entityIndex, cname, fieldName.c_str(),
                            error.c_str());
            if (legacyIndex != kNoMaterialIndex)
                component.legacyMaterials.emplace_back(static_cast<uint32_t>(field - info.fields), legacyIndex);
        }

        ValidationError error;
        if (!ValidateComponent(info, component.bytes.data(), error))
            return Fail("entities[%zu].components.%s: %s", entityIndex, cname, error.message);

        out->push_back(std::move(component));
    }
    return Ok();
}

SceneResult Parse(const char* text, const size_t length, const ComponentRegistry* registry, SceneData* out) {
    if (!text) return Fail("no scene text");

    const Json root = Json::parse(text, text + length, nullptr, false);
    if (root.is_discarded()) return Fail("not valid JSON");
    if (!root.is_object())   return Fail("the top level is not a JSON object");

    // format / version
    const auto format = root.find("format");
    if (format == root.end() || !format->is_string() || format->get_ref<const std::string&>() != "noxscene")
        return Fail("format: expected \"noxscene\"");

    const auto version = root.find("version");
    if (version == root.end() || !version->is_number_integer())
        return Fail("version: missing or not an integer");
    const int64_t fileVersion = version->get<int64_t>();
    if (fileVersion < NOX_SCENE_MIN_VERSION || fileVersion > NOX_SCENE_VERSION)
        return Fail("version: %lld is not supported (expected %u to %u)", static_cast<long long>(fileVersion),
                    NOX_SCENE_MIN_VERSION, NOX_SCENE_VERSION);

    SceneData data;
    std::unordered_map<EntityUUID, size_t, EntityUUIDHash> uuidIndex; // v4: uniqueness within the file

    // materials: a table in v1 / v2; materials are assets from v3 on
    const bool legacyFile = fileVersion < kFirstAssetMaterialVersion;
    if (const auto materials = root.find("materials"); materials != root.end()) {
        if (!legacyFile) return Fail("materials: not part of version %lld (materials are assets)",
                                     static_cast<long long>(fileVersion));
        if (!materials->is_array()) return Fail("materials: not an array");

        for (size_t i = 0; i < materials->size(); ++i) {
            const Json& m = (*materials)[i];
            if (!m.is_object()) return Fail("materials[%zu]: not an object", i);

            MaterialData material;
            if (const auto name = m.find("name"); name != m.end()) {
                if (!name->is_string()) return Fail("materials[%zu].name: not a string", i);
                material.name = name->get_ref<const std::string&>();
            }
            if (const auto texture = m.find("texture"); texture != m.end()) {
                if (!texture->is_string() ||
                    !AssetID::FromString(texture->get_ref<const std::string&>().c_str(), &material.texture))
                    return Fail("materials[%zu].texture: not a UUID string", i);
            }
            if (const auto tint = m.find("tint"); tint != m.end()) {
                if (!tint->is_string() || !ParseTint(tint->get_ref<const std::string&>(), &material.tint))
                    return Fail("materials[%zu].tint: expected 8 hex digits", i);
            }
            data.materials.push_back(std::move(material));
        }
    }

    // entities
    if (const auto entities = root.find("entities"); entities != root.end()) {
        if (!entities->is_array()) return Fail("entities: not an array");

        for (size_t i = 0; i < entities->size(); ++i) {
            const Json& e = (*entities)[i];
            if (!e.is_object()) return Fail("entities[%zu]: not an object", i);

            EntityData entity;

            if (const auto name = e.find("name"); name != e.end()) {
                if (!name->is_string()) return Fail("entities[%zu].name: not a string", i);
                entity.name = name->get_ref<const std::string&>();
            } else {
                entity.name = "Entity";
            }

            // uuid: required from v4 on, a valid UUID, unique within the file.
            // Older files have none — the entity keeps the UUID CreateEntity gives it.
            if (fileVersion >= kFirstEntityUUIDVersion) {
                const auto uuid = e.find("uuid");
                if (uuid == e.end() || !uuid->is_string() ||
                    !EntityUUID::FromString(uuid->get_ref<const std::string&>().c_str(), &entity.uuid) ||
                    !entity.uuid.IsValid())
                    return Fail("entities[%zu].uuid: missing or not a non-zero UUID string", i);
                if (const auto [it, inserted] = uuidIndex.emplace(entity.uuid, i); !inserted)
                    return Fail("entities[%zu].uuid: same as entities[%zu]", i, it->second);
            }

            // parent: required, and smaller than the entity's own index —
            // parents come first, which also rules out cycles (Decision 5)
            const auto parent = e.find("parent");
            if (parent == e.end() || !parent->is_number_integer())
                return Fail("entities[%zu].parent: missing or not an integer", i);
            const int64_t parentIndex = parent->get<int64_t>();
            if (parentIndex < -1) return Fail("entities[%zu].parent: %lld is not -1 or an index", i,
                                              static_cast<long long>(parentIndex));
            if (parentIndex >= static_cast<int64_t>(i))
                return Fail("entities[%zu].parent: %lld is not < %zu", i, static_cast<long long>(parentIndex), i);
            entity.parent = static_cast<int32_t>(parentIndex);

            if (const auto order = e.find("order"); order != e.end()) {
                if (!order->is_number_unsigned() || order->get<uint64_t>() > UINT32_MAX)
                    return Fail("entities[%zu].order: not a 32-bit non-negative integer", i);
                entity.order = order->get<uint32_t>();
            }

            // ── Version 1: fixed keys per engine component ─────────────────
            // Read into EntityData's v1 fields, applied with the typed IScene
            // calls. Version 2 has none of these keys: everything is a component.
            if (fileVersion == 1) {
                // transform: required, three 3-element number arrays
                const auto transform = e.find("transform");
                if (transform == e.end() || !transform->is_object())
                    return Fail("entities[%zu].transform: missing or not an object", i);
                if (!ReadVec3(*transform, "position", &entity.position))
                    return Fail("entities[%zu].transform.position: expected 3 numbers", i);
                if (!ReadVec3(*transform, "rotation", &entity.rotation))
                    return Fail("entities[%zu].transform.rotation: expected 3 numbers", i);
                if (!ReadVec3(*transform, "scale", &entity.scale))
                    return Fail("entities[%zu].transform.scale: expected 3 numbers", i);

                // mesh: optional. A malformed UUID rejects the file; a well-formed
                // one that no asset has is kept (it just won't resolve when drawn)
                if (const auto mesh = e.find("mesh"); mesh != e.end()) {
                    if (!mesh->is_string() || !AssetID::FromString(mesh->get_ref<const std::string&>().c_str(), &entity.mesh) ||
                        !entity.mesh.IsValid())
                        return Fail("entities[%zu].mesh: not a UUID string", i);
                    entity.hasMesh = true;
                }

                // material: optional
                if (const auto material = e.find("material"); material != e.end()) {
                    if (!material->is_object()) return Fail("entities[%zu].material: not an object", i);

                    const auto index = material->find("index");
                    if (index == material->end() || !index->is_number_unsigned())
                        return Fail("entities[%zu].material.index: missing or not a non-negative integer", i);
                    if (index->get<uint64_t>() >= data.materials.size())
                        return Fail("entities[%zu].material.index: %llu is out of range (%zu materials)", i,
                                    static_cast<unsigned long long>(index->get<uint64_t>()), data.materials.size());
                    entity.materialIndex = index->get<uint32_t>();

                    if (const auto tint = material->find("tintOverride"); tint != material->end()) {
                        if (!tint->is_string() || !ParseTint(tint->get_ref<const std::string&>(), &entity.tintOverride))
                            return Fail("entities[%zu].material.tintOverride: expected 8 hex digits", i);
                    }
                    entity.hasMaterial = true;
                }

                // rigidbody: optional
                if (const auto body = e.find("rigidbody"); body != e.end()) {
                    if (!body->is_object()) return Fail("entities[%zu].rigidbody: not an object", i);
                    RigidBodyDesc& rb = entity.rigidBody;

                    const auto shape = body->find("shape");
                    if (shape == body->end() || !shape->is_string() ||
                        !ParseShape(shape->get_ref<const std::string&>(), &rb.shape))
                        return Fail("entities[%zu].rigidbody.shape: expected \"box\", \"sphere\" or \"capsule\"", i);

                    const auto motion = body->find("motion");
                    if (motion == body->end() || !motion->is_string() ||
                        !ParseMotion(motion->get_ref<const std::string&>(), &rb.motion))
                        return Fail("entities[%zu].rigidbody.motion: expected \"static\", \"dynamic\" or \"kinematic\"", i);

                    if (body->contains("halfExtents") && !ReadVec3(*body, "halfExtents", &rb.halfExtents))
                        return Fail("entities[%zu].rigidbody.halfExtents: expected 3 numbers", i);
                    if (!ReadOptionalFloat(*body, "radius", &rb.radius))
                        return Fail("entities[%zu].rigidbody.radius: not a number", i);
                    if (!ReadOptionalFloat(*body, "halfHeight", &rb.halfHeight))
                        return Fail("entities[%zu].rigidbody.halfHeight: not a number", i);
                    if (!ReadOptionalFloat(*body, "mass", &rb.mass))
                        return Fail("entities[%zu].rigidbody.mass: not a number", i);

                    entity.hasRigidBody = true;
                }

                // camera: optional (an optional key, so no format version bump)
                if (const auto camera = e.find("camera"); camera != e.end()) {
                    if (!camera->is_object()) return Fail("entities[%zu].camera: not an object", i);
                    CameraDesc& cam = entity.camera;

                    if (!ReadOptionalFloat(*camera, "fovY", &cam.fovYDegrees))
                        return Fail("entities[%zu].camera.fovY: not a number", i);
                    if (!ReadOptionalFloat(*camera, "near", &cam.nearPlane))
                        return Fail("entities[%zu].camera.near: not a number", i);
                    if (!ReadOptionalFloat(*camera, "far", &cam.farPlane))
                        return Fail("entities[%zu].camera.far: not a number", i);
                    if (const auto primary = camera->find("primary"); primary != camera->end()) {
                        if (!primary->is_boolean()) return Fail("entities[%zu].camera.primary: not true or false", i);
                        cam.primary = primary->get<bool>();
                    }

                    if (cam.fovYDegrees <= 0.f || cam.fovYDegrees >= 180.f)
                        return Fail("entities[%zu].camera.fovY: %g is not between 0 and 180", i, cam.fovYDegrees);
                    if (cam.nearPlane <= 0.f || cam.farPlane <= cam.nearPlane)
                        return Fail("entities[%zu].camera: near must be > 0 and far > near", i);

                    entity.hasCamera = true;
                }

                // debugShowcase: optional marker, written only as true
                if (const auto showcase = e.find("debugShowcase"); showcase != e.end()) {
                    if (!showcase->is_boolean()) return Fail("entities[%zu].debugShowcase: not true or false", i);
                    entity.debugShowcase = showcase->get<bool>();
                }

            }

            // components: optional in v1 (game components only), the entity's
            // whole content in v2
            if (const auto components = e.find("components"); components != e.end()) {
                if (const SceneResult parsed = ParseComponents(*components, i, registry, legacyFile,
                                                               data.materials.size(), &entity.components);
                    !parsed.ok)
                    return parsed;
            }

            // v2: every entity has a transform, and it must be understood —
            // an unresolved one would silently put the entity at the origin
            if (fileVersion >= 2) {
                const auto transform = std::find_if(entity.components.begin(), entity.components.end(),
                                                    [](const ComponentData& c) { return c.name == "nox.Transform"; });
                if (transform == entity.components.end())
                    return Fail("entities[%zu].components: nox.Transform is missing", i);
                if (!transform->info)
                    return Fail("entities[%zu].components.nox.Transform: not registered", i);
            }

            data.entities.push_back(std::move(entity));
        }
    }

    *out = std::move(data);
    return Ok();
}

// ── Apply (SceneData → live scene) ─────────────────────────────────────────

// Creates the file's entities. Roots (parent -1) go under `rootParent`, their
// order offset by rootOrderOffset. Returns the first created root, or
// INVALID_ENTITY. references (optional) receives where a v1 / v2 file used
// its materials table.
EntityID ApplyEntities(const SceneData& data, IScene* scene, const EntityID rootParent,
                       const uint32_t rootOrderOffset, const bool keepUUIDs,
                       std::vector<SceneSerializer::LegacyMaterials::Reference>* references) {
    std::vector<EntityID> created;
    created.reserve(data.entities.size());
    EntityID firstRoot = INVALID_ENTITY;

    for (const EntityData& e : data.entities) {
        const EntityID entity = scene->CreateEntity(e.name.c_str());
        created.push_back(entity);

        // CreateEntity gave it a fresh UUID; a kept one replaces it. The
        // callers checked for clashes before touching the scene, so this
        // can't fail — the warning is only there to make a bug visible.
        if (keepUUIDs && e.uuid.IsValid() && !scene->SetEntityUUID(entity, e.uuid))
            Log::Warning("Scene load: '{}' could not keep its UUID; it got a new one", e.name);

        if (e.parent >= 0) {
            scene->SetParent(entity, created[static_cast<size_t>(e.parent)]);
            scene->SetSiblingOrder(entity, e.order);
        } else {
            if (rootParent != INVALID_ENTITY) scene->SetParent(entity, rootParent);
            scene->SetSiblingOrder(entity, rootOrderOffset + e.order);
            if (firstRoot == INVALID_ENTITY) firstRoot = entity;
        }

        scene->SetLocalPosition(entity, e.position);
        scene->SetLocalRotation(entity, e.rotation);
        scene->SetLocalScale(entity, e.scale);

        if (e.hasMesh) scene->SetMesh(entity, e.mesh);
        if (e.hasMaterial) {
            // v1 "material" key: the component with its tint, no material yet
            // (SetMaterial(INVALID_ASSET) would remove it) — the migration
            // fills the field in
            const ComponentRegistry* registry = scene->GetComponentRegistry();
            const ComponentInfo*     info     = registry ? registry->Find("nox.Material") : nullptr;
            void*                    value    = info ? scene->AddComponent(entity, *info) : nullptr;
            const FieldInfo*         tint     = info ? FindField(*info, "tintOverride") : nullptr;
            const FieldInfo*         material = info ? FindField(*info, "material") : nullptr;
            if (value && tint && material) {
                *static_cast<uint32_t*>(FieldPtr(*tint, value)) = e.tintOverride;
                if (references) references->push_back({entity, "nox.Material", material->offset, e.materialIndex});
            }
        }
        if (e.hasRigidBody) scene->SetRigidBody(entity, &e.rigidBody);
        if (e.hasCamera) scene->SetCamera(entity, &e.camera);
        if (e.debugShowcase) scene->SetDebugShowcase(entity, true);

        for (const ComponentData& component : e.components) {
            if (!component.info) {
                scene->SetUnresolvedComponent(entity, component.name.c_str(), component.rawJson.c_str());
                continue;
            }
            void* value = scene->AddComponent(entity, *component.info);
            if (!value) {
                // The scene already has this type with another layout — only
                // possible mid-reload, before DropMismatchedComponentTypes ran
                Log::Warning("Scene load: could not add '{}' to '{}'", component.name, e.name);
                continue;
            }
            std::memcpy(value, component.bytes.data(), component.bytes.size());
            if (references)
                for (const auto& [fieldIndex, tableIndex] : component.legacyMaterials)
                    references->push_back(
                        {entity, component.name, component.info->fields[fieldIndex].offset, tableIndex});
        }
    }
    return firstRoot;
}

} // namespace

// ── Public API ─────────────────────────────────────────────────────────────

namespace SceneSerializer {

SceneResult SaveToString(std::string& out, IScene* scene) {
    if (!scene) return Fail("no scene");
    Capture capture(scene);
    capture.AddAllRoots();
    out = Write(capture.Data());
    return Ok();
}

SceneResult SaveSubtreeToString(std::string& out, const EntityID root, IScene* scene) {
    if (!scene) return Fail("no scene");
    if (root == INVALID_ENTITY) return Fail("invalid root entity");

    // The root must be an entity of this scene
    const uint32_t total = scene->GetAllEntities(nullptr, 0);
    std::vector<EntityID> all(total);
    scene->GetAllEntities(all.data(), total);
    bool exists = false;
    for (const EntityID e : all) exists |= e == root;
    if (!exists) return Fail("invalid root entity");

    Capture capture(scene);
    capture.AddSubtree(root, -1, 0);
    out = Write(capture.Data());
    return Ok();
}

SceneResult LoadFromString(const char* text, const size_t length, IScene* scene, LegacyMaterials* legacy) {
    if (!scene) return Fail("no scene");
    if (legacy) *legacy = {};

    SceneData data;
    if (const SceneResult parsed = Parse(text, length, scene->GetComponentRegistry(), &data); !parsed.ok)
        return parsed;

    // Validated — only now is the live scene touched
    scene->Clear();

    std::vector<LegacyMaterials::Reference> references;
    ApplyEntities(data, scene, INVALID_ENTITY, 0, true, &references);

    if (!data.materials.empty()) {
        if (legacy) {
            for (const MaterialData& m : data.materials) legacy->materials.push_back({m.name, m.texture, m.tint});
            legacy->references = std::move(references);
        } else {
            Log::Warning("Scene load: the file's {} old-style material(s) are not assets yet - open it in the "
                         "editor to migrate them; until then those entities draw white",
                         data.materials.size());
        }
    }
    return Ok();
}

SceneResult LoadAdditiveFromString(const char* text, const size_t length, IScene* scene, const EntityID parent,
                                   EntityID* outFirstRoot, const UUIDMode uuids) {
    if (!scene) return Fail("no scene");

    SceneData data;
    if (const SceneResult parsed = Parse(text, length, scene->GetComponentRegistry(), &data); !parsed.ok)
        return parsed;
    if (!data.materials.empty())
        Log::Warning("Scene load (additive): {} old-style material(s) are not assets and were left out",
                     data.materials.size());

    // Keep: every UUID must still be free — checked before anything is added
    const bool keep = uuids == UUIDMode::Keep;
    if (keep)
        for (size_t i = 0; i < data.entities.size(); ++i)
            if (const EntityUUID& uuid = data.entities[i].uuid;
                uuid.IsValid() && scene->FindEntityByUUID(uuid) != INVALID_ENTITY)
                return Fail("entities[%zu].uuid: already used by an entity in the scene", i);

    // New roots go after the siblings that are already there
    uint32_t existingSiblings = 0;
    if (parent != INVALID_ENTITY) scene->GetChildren(parent, nullptr, 0, &existingSiblings);
    else existingSiblings = scene->GetRootEntities(nullptr, scene->GetAllEntities(nullptr, 0));

    const EntityID firstRoot = ApplyEntities(data, scene, parent, existingSiblings, keep, nullptr);
    if (outFirstRoot) *outFirstRoot = firstRoot;
    return Ok();
}

uint32_t SnapshotComponents(IScene* scene, const ComponentOwner owner, ComponentSnapshot* out) {
    if (!out) return 0;
    out->entries.clear();
    if (!scene) return 0;
    const ComponentRegistry* registry = scene->GetComponentRegistry();
    if (!registry) return 0;

    const uint32_t total = scene->GetAllEntities(nullptr, 0);
    std::vector<EntityID> entities(total);
    if (total > 0) scene->GetAllEntities(entities.data(), total);

    for (const EntityID entity : entities) {
        const uint32_t typeCount = scene->GetComponentTypes(entity, nullptr, 0);
        std::vector<ComponentTypeID> types(typeCount);
        if (typeCount > 0) scene->GetComponentTypes(entity, types.data(), typeCount);

        for (const ComponentTypeID type : types) {
            if (!registry->IsOwnedBy(type, owner)) continue;
            const ComponentInfo* info  = registry->Find(type);
            const void*          value = info ? scene->GetComponentData(entity, type, info->size) : nullptr;
            if (!value) continue;

            ComponentData component;
            component.name = info->name;
            component.info = info;
            component.bytes.assign(static_cast<const unsigned char*>(value),
                                   static_cast<const unsigned char*>(value) + info->size);
            out->entries.push_back({entity, info->name,
                                    ComponentJson(component, true).dump(-1, ' ', false,
                                                                        OrderedJson::error_handler_t::replace)});
        }
    }

    // The types go: the bytes would not match a changed struct, and the
    // descriptions are about to be unloaded with the old DLL
    std::vector<ComponentTypeID> owned;
    for (uint32_t i = 0; i < registry->Count(); ++i) {
        if (registry->OwnerAt(i) == owner) owned.push_back(registry->At(i)->id);
    }
    for (const ComponentTypeID type : owned) scene->RemoveComponentType(type);

    return static_cast<uint32_t>(out->entries.size());
}

RestoreResult RestoreComponents(IScene* scene, const ComponentSnapshot& snapshot) {
    RestoreResult result;
    if (!scene) return result;
    const ComponentRegistry* registry = scene->GetComponentRegistry();

    for (const ComponentSnapshot::Entry& entry : snapshot.entries) {
        if (scene->GetComponentTypes(entry.entity, nullptr, 0) == 0) continue; // entity is gone (no transform)

        const ComponentInfo* info = registry ? registry->Find(entry.name.c_str()) : nullptr;
        if (info) {
            Json wrapped = Json::object();
            wrapped[entry.name] = Json::parse(entry.json, nullptr, false);

            std::vector<ComponentData> parsed;
            const SceneResult ok = wrapped[entry.name].is_discarded()
                ? Fail("snapshot is not valid JSON")
                : ParseComponents(wrapped, 0, registry, false, 0, &parsed, &result.skippedFields);
            if (ok.ok) {
                if (void* value = scene->AddComponent(entry.entity, *parsed[0].info)) {
                    std::memcpy(value, parsed[0].bytes.data(), parsed[0].bytes.size());
                    ++result.restored;
                    continue;
                }
            } else {
                char name[64] = {};
                scene->GetEntityName(entry.entity, name, sizeof(name));
                Log::Warning("Component '{}' on '{}' kept unresolved after the reload: {}", entry.name, name,
                             ok.message);
            }
        }
        scene->SetUnresolvedComponent(entry.entity, entry.name.c_str(), entry.json.c_str());
        ++result.unresolved;
    }
    return result;
}

uint32_t ResolveUnresolvedComponents(IScene* scene) {
    if (!scene) return 0;
    const ComponentRegistry* registry = scene->GetComponentRegistry();
    if (!registry) return 0;

    const uint32_t total = scene->GetAllEntities(nullptr, 0);
    std::vector<EntityID> entities(total);
    if (total > 0) scene->GetAllEntities(entities.data(), total);

    uint32_t resolved = 0;
    for (size_t e = 0; e < entities.size(); ++e) {
        const EntityID entity = entities[e];

        // Backwards: resolving removes the entry, which shifts later ones
        for (uint32_t i = scene->GetUnresolvedComponentCount(entity); i-- > 0;) {
            const char* namePtr = nullptr;
            const char* jsonPtr = nullptr;
            if (!scene->GetUnresolvedComponent(entity, i, &namePtr, &jsonPtr)) continue;
            if (!registry->Find(namePtr)) continue;

            // Copies: the pointers die when the entry is removed
            const std::string name = namePtr;
            Json wrapped = Json::object();
            wrapped[name] = Json::parse(jsonPtr, nullptr, false);
            if (wrapped[name].is_discarded()) continue;

            std::vector<ComponentData> parsed;
            if (const SceneResult result = ParseComponents(wrapped, e, registry, false, 0, &parsed); !result.ok) {
                Log::Warning("Component '{}' stays unresolved: {}", name, result.message);
                continue;
            }

            void* value = scene->AddComponent(entity, *parsed[0].info);
            if (!value) continue; // layout clash with an existing pool; leave it as it was
            std::memcpy(value, parsed[0].bytes.data(), parsed[0].bytes.size());
            scene->SetUnresolvedComponent(entity, name.c_str(), nullptr);
            ++resolved;
        }
    }
    return resolved;
}

SceneResult SaveToFile(const char* path, IScene* scene) {
    if (!path) return Fail("no file path");

    std::string text;
    if (const SceneResult saved = SaveToString(text, scene); !saved.ok) return saved;
    if (!WriteFileAtomic(path, text.data(), text.size())) return Fail("could not write '%s'", path);
    return Ok();
}

SceneResult LoadFromFile(const char* path, IScene* scene, LegacyMaterials* legacy) {
    if (!path) return Fail("no file path");

    std::string text;
    if (!ReadWholeFile(path, &text, kMaxSceneFileSize)) return Fail("could not read '%s'", path);

    SceneResult result = LoadFromString(text.data(), text.size(), scene, legacy);
    if (!result.ok) {
        // Prefix the file name so a log line says which scene was broken
        char message[sizeof(result.message)];
        snprintf(message, sizeof(message), "%s: %s", path, result.message);
        memcpy(result.message, message, sizeof(message));
    }
    return result;
}

} // namespace SceneSerializer