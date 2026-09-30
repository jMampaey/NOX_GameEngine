#include "scene_serializer.hpp"
#include "file_utils.hpp"

#include <nlohmann/json.hpp>

#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// ── scene_serializer.cpp ───────────────────────────────────────────────────
// Save:  IScene + MaterialRegistry → SceneData → JSON text
// Load:  JSON text → SceneData (parsed AND validated) → IScene + MaterialRegistry
// SceneData is the plain intermediate form; nothing touches the live scene
// until a file has been fully validated into it.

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

struct MaterialData {
    std::string name;
    AssetID     texture = INVALID_ASSET;
    uint32_t    tint    = 0xFFFFFFFF;
};

struct EntityData {
    std::string   name;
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
};

struct SceneData {
    std::vector<MaterialData> materials;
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

// Enums are stored as strings, so reordering a C++ enum can never silently
// change what a saved scene means
const char* ShapeName(const ShapeType shape) {
    switch (shape) {
        case ShapeType::Box:     return "box";
        case ShapeType::Sphere:  return "sphere";
        case ShapeType::Capsule: return "capsule";
    }
    return "box";
}

bool ParseShape(const std::string& text, ShapeType* out) {
    if (text == "box")     { *out = ShapeType::Box;     return true; }
    if (text == "sphere")  { *out = ShapeType::Sphere;  return true; }
    if (text == "capsule") { *out = ShapeType::Capsule; return true; }
    return false;
}

const char* MotionName(const MotionType motion) {
    switch (motion) {
        case MotionType::Static:    return "static";
        case MotionType::Dynamic:   return "dynamic";
        case MotionType::Kinematic: return "kinematic";
    }
    return "dynamic";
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

// ── Capture (live scene → SceneData) ───────────────────────────────────────

// Walks entities depth-first by sibling order, so every parent is recorded
// before its children (Decision 5). Materials are added in first-use order.
class Capture {
public:
    Capture(IScene* scene, const MaterialRegistry* materials) : m_scene(scene), m_materials(materials) {}

    void AddSubtree(const EntityID entity, const int32_t parentIndex, const uint32_t order) {
        const auto index = static_cast<int32_t>(m_data.entities.size());

        EntityData data;
        char name[64] = {};
        m_scene->GetEntityName(entity, name, sizeof(name));
        data.name   = name;
        data.parent = parentIndex;
        data.order  = order;
        m_scene->GetLocalTransform(entity, &data.position, &data.rotation, &data.scale);

        data.hasMesh      = m_scene->GetMesh(entity, &data.mesh);
        data.hasRigidBody = m_scene->GetRigidBody(entity, &data.rigidBody);
        data.hasCamera    = m_scene->GetCamera(entity, &data.camera);
        data.debugShowcase = m_scene->HasDebugShowcase(entity);

        MaterialHandle handle = INVALID_MATERIAL;
        m_scene->GetMaterial(entity, &handle, &data.tintOverride);
        if (handle != INVALID_MATERIAL) {
            // A handle whose material was deleted resolves to white at draw
            // time; there's nothing meaningful to save for it
            if (const MaterialAsset* asset = m_materials ? m_materials->Get(handle) : nullptr) {
                data.hasMaterial   = true;
                data.materialIndex = MaterialIndex(handle, *asset);
            }
        }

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
    uint32_t MaterialIndex(const MaterialHandle handle, const MaterialAsset& asset) {
        for (uint32_t i = 0; i < m_handles.size(); ++i)
            if (m_handles[i] == handle) return i;

        m_handles.push_back(handle);
        m_data.materials.push_back({asset.name, asset.texture, asset.tint});
        return static_cast<uint32_t>(m_handles.size() - 1);
    }

    IScene*                     m_scene;
    const MaterialRegistry*     m_materials;
    SceneData                   m_data;
    std::vector<MaterialHandle> m_handles; // file material index → registry handle
};

// ── Write (SceneData → JSON) ───────────────────────────────────────────────

std::string Write(const SceneData& data) {
    OrderedJson root;
    root["format"]  = "noxscene";
    root["version"] = NOX_SCENE_VERSION;

    OrderedJson materials = OrderedJson::array();
    for (const MaterialData& m : data.materials) {
        OrderedJson material;
        material["name"] = m.name;
        if (m.texture.IsValid()) material["texture"] = IdText(m.texture);
        material["tint"] = TintText(m.tint);
        materials.push_back(std::move(material));
    }
    root["materials"] = std::move(materials);

    OrderedJson entities = OrderedJson::array();
    for (const EntityData& e : data.entities) {
        OrderedJson entity;
        entity["name"]   = e.name;
        entity["parent"] = e.parent;
        entity["order"]  = e.order;

        OrderedJson transform;
        transform["position"] = Vec3Json(e.position);
        transform["rotation"] = Vec3Json(e.rotation);
        transform["scale"]    = Vec3Json(e.scale);
        entity["transform"]   = std::move(transform);

        if (e.hasMesh) entity["mesh"] = IdText(e.mesh);

        if (e.hasMaterial) {
            OrderedJson material;
            material["index"]        = e.materialIndex;
            material["tintOverride"] = TintText(e.tintOverride);
            entity["material"]       = std::move(material);
        }

        if (e.hasRigidBody) {
            const RigidBodyDesc& rb = e.rigidBody;
            OrderedJson body;
            body["shape"]  = ShapeName(rb.shape);
            body["motion"] = MotionName(rb.motion);
            switch (rb.shape) {
                case ShapeType::Box:
                    body["halfExtents"] = Vec3Json(rb.halfExtents);
                    break;
                case ShapeType::Sphere:
                    body["radius"] = rb.radius;
                    break;
                case ShapeType::Capsule:
                    body["radius"]     = rb.radius;
                    body["halfHeight"] = rb.halfHeight;
                    break;
            }
            if (rb.motion != MotionType::Static) body["mass"] = rb.mass;
            entity["rigidbody"] = std::move(body);
        }

        if (e.hasCamera) {
            OrderedJson camera;
            camera["fovY"]    = e.camera.fovYDegrees;
            camera["near"]    = e.camera.nearPlane;
            camera["far"]     = e.camera.farPlane;
            camera["primary"] = e.camera.primary;
            entity["camera"]  = std::move(camera);
        }

        if (e.debugShowcase) entity["debugShowcase"] = true;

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

SceneResult Parse(const char* text, const size_t length, SceneData* out) {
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
    if (version->get<int64_t>() != static_cast<int64_t>(NOX_SCENE_VERSION))
        return Fail("version: %lld is not supported (expected %u)", static_cast<long long>(version->get<int64_t>()),
                    NOX_SCENE_VERSION);

    SceneData data;

    // materials
    if (const auto materials = root.find("materials"); materials != root.end()) {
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

            data.entities.push_back(std::move(entity));
        }
    }

    *out = std::move(data);
    return Ok();
}

// ── Apply (SceneData → live scene) ─────────────────────────────────────────

// Creates the file's entities. materialHandles maps file material index →
// registry handle. Roots (parent -1) go under `rootParent`, their order offset
// by rootOrderOffset. Returns the first created root, or INVALID_ENTITY.
EntityID ApplyEntities(const SceneData& data, IScene* scene, const std::vector<MaterialHandle>& materialHandles,
                       const EntityID rootParent, const uint32_t rootOrderOffset) {
    std::vector<EntityID> created;
    created.reserve(data.entities.size());
    EntityID firstRoot = INVALID_ENTITY;

    for (const EntityData& e : data.entities) {
        const EntityID entity = scene->CreateEntity(e.name.c_str());
        created.push_back(entity);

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
        if (e.hasMaterial) scene->SetMaterial(entity, materialHandles[e.materialIndex], e.tintOverride);
        if (e.hasRigidBody) scene->SetRigidBody(entity, &e.rigidBody);
        if (e.hasCamera) scene->SetCamera(entity, &e.camera);
        if (e.debugShowcase) scene->SetDebugShowcase(entity, true);
    }
    return firstRoot;
}

} // namespace

// ── Public API ─────────────────────────────────────────────────────────────

namespace SceneSerializer {

SceneResult SaveToString(std::string& out, IScene* scene, const MaterialRegistry* materials) {
    if (!scene) return Fail("no scene");
    Capture capture(scene, materials);
    capture.AddAllRoots();
    out = Write(capture.Data());
    return Ok();
}

SceneResult SaveSubtreeToString(std::string& out, const EntityID root, IScene* scene,
                                const MaterialRegistry* materials) {
    if (!scene) return Fail("no scene");
    if (root == INVALID_ENTITY) return Fail("invalid root entity");

    // The root must be an entity of this scene
    const uint32_t total = scene->GetAllEntities(nullptr, 0);
    std::vector<EntityID> all(total);
    scene->GetAllEntities(all.data(), total);
    bool exists = false;
    for (const EntityID e : all) exists |= e == root;
    if (!exists) return Fail("invalid root entity");

    Capture capture(scene, materials);
    capture.AddSubtree(root, -1, 0);
    out = Write(capture.Data());
    return Ok();
}

SceneResult LoadFromString(const char* text, const size_t length, IScene* scene, MaterialRegistry* materials) {
    if (!scene || !materials) return Fail("no scene or material registry");

    SceneData data;
    if (const SceneResult parsed = Parse(text, length, &data); !parsed.ok) return parsed;

    // Validated — only now is the live scene touched
    scene->Clear();
    materials->Shutdown();

    std::vector<MaterialHandle> handles;
    handles.reserve(data.materials.size());
    for (const MaterialData& m : data.materials)
        handles.push_back(materials->Create(m.name.c_str(), m.texture, m.tint));

    ApplyEntities(data, scene, handles, INVALID_ENTITY, 0);
    return Ok();
}

SceneResult LoadAdditiveFromString(const char* text, const size_t length, IScene* scene, MaterialRegistry* materials,
                                   const EntityID parent, EntityID* outFirstRoot) {
    if (!scene || !materials) return Fail("no scene or material registry");

    SceneData data;
    if (const SceneResult parsed = Parse(text, length, &data); !parsed.ok) return parsed;

    // Reuse an identical existing material rather than creating a copy
    std::vector<MaterialHandle> handles;
    handles.reserve(data.materials.size());
    for (const MaterialData& m : data.materials) {
        MaterialHandle match = INVALID_MATERIAL;
        materials->ForEach([&](const MaterialHandle handle, const MaterialAsset& asset) {
            if (match == INVALID_MATERIAL && m.name == asset.name && m.texture == asset.texture && m.tint == asset.tint)
                match = handle;
        });
        handles.push_back(match != INVALID_MATERIAL ? match : materials->Create(m.name.c_str(), m.texture, m.tint));
    }

    // New roots go after the siblings that are already there
    uint32_t existingSiblings = 0;
    if (parent != INVALID_ENTITY) scene->GetChildren(parent, nullptr, 0, &existingSiblings);
    else existingSiblings = scene->GetRootEntities(nullptr, scene->GetAllEntities(nullptr, 0));

    const EntityID firstRoot = ApplyEntities(data, scene, handles, parent, existingSiblings);
    if (outFirstRoot) *outFirstRoot = firstRoot;
    return Ok();
}

SceneResult SaveToFile(const char* path, IScene* scene, const MaterialRegistry* materials) {
    if (!path) return Fail("no file path");

    std::string text;
    if (const SceneResult saved = SaveToString(text, scene, materials); !saved.ok) return saved;
    if (!WriteFileAtomic(path, text.data(), text.size())) return Fail("could not write '%s'", path);
    return Ok();
}

SceneResult LoadFromFile(const char* path, IScene* scene, MaterialRegistry* materials) {
    if (!path) return Fail("no file path");

    std::string text;
    if (!ReadWholeFile(path, &text, kMaxSceneFileSize)) return Fail("could not read '%s'", path);

    SceneResult result = LoadFromString(text.data(), text.size(), scene, materials);
    if (!result.ok) {
        // Prefix the file name so a log line says which scene was broken
        char message[sizeof(result.message)];
        snprintf(message, sizeof(message), "%s: %s", path, result.message);
        memcpy(result.message, message, sizeof(message));
    }
    return result;
}

} // namespace SceneSerializer