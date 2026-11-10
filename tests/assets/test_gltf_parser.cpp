#include <doctest/doctest.h>
#include "gltf_parser.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// ── glTF parser tests (roadmap: glTF import, step 1) ───────────────────────
// Every file is built in memory: a JSON document whose one buffer is a
// base64 data: URI, so no test data files are needed. The base fixture is
// one triangle in the XY plane, wound counter-clockwise seen from +Z.

namespace {

    std::string Base64(const std::vector<uint8_t>& bytes) {
        static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        size_t i = 0;
        for (; i + 2 < bytes.size(); i += 3) {
            const uint32_t n = (bytes[i] << 16) | (bytes[i + 1] << 8) | bytes[i + 2];
            out += table[(n >> 18) & 63];
            out += table[(n >> 12) & 63];
            out += table[(n >> 6) & 63];
            out += table[n & 63];
        }
        if (i + 1 == bytes.size()) {
            const uint32_t n = bytes[i] << 16;
            out += table[(n >> 18) & 63];
            out += table[(n >> 12) & 63];
            out += "==";
        } else if (i + 2 == bytes.size()) {
            const uint32_t n = (bytes[i] << 16) | (bytes[i + 1] << 8);
            out += table[(n >> 18) & 63];
            out += table[(n >> 12) & 63];
            out += table[(n >> 6) & 63];
            out += '=';
        }
        return out;
    }

    // One buffer with a view and an accessor per attribute
    struct Builder {
        std::vector<uint8_t> bin;
        std::string          views;
        std::string          accessors;
        int                  count = 0;

        int Add(const void* data, const size_t size, const char* type, const int componentType, const int elements) {
            const size_t offset = bin.size();
            const auto*  bytes  = static_cast<const uint8_t*>(data);
            bin.insert(bin.end(), bytes, bytes + size);
            while (bin.size() % 4 != 0) bin.push_back(0);

            if (count > 0) {
                views += ",";
                accessors += ",";
            }
            views += "{\"buffer\":0,\"byteOffset\":" + std::to_string(offset) + ",\"byteLength\":" + std::to_string(size) + "}";
            accessors += "{\"bufferView\":" + std::to_string(count) + ",\"componentType\":" + std::to_string(componentType) +
                         ",\"count\":" + std::to_string(elements) + ",\"type\":\"" + type + "\"}";
            return count++;
        }

        std::string BufferJson() const {
            return "\"buffers\":[{\"byteLength\":" + std::to_string(bin.size()) +
                   ",\"uri\":\"data:application/octet-stream;base64," + Base64(bin) + "\"}],"
                   "\"bufferViews\":[" + views + "],\"accessors\":[" + accessors + "]";
        }
    };

    constexpr int kFloat  = 5126;
    constexpr int kUShort = 5123;

    struct Triangle {
        bool        normals  = true;
        bool        indexed  = true;
        bool        tangents = false;
        bool        colours  = false;
        int         mode     = 4; // TRIANGLES
        std::string meshes;       // replaces the default "meshes" array (uses accessors 0..)
        std::string materials;    // a "materials" array, if any
        std::string images;       // an "images" array (and textures) when set
        std::string nodes   = "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}],\"scene\":0";
        std::string extra;        // anything else at the top level, with a trailing comma
        int         material = -1;
    };

    std::string Build(const Triangle& t) {
        const float positions[] = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
        const float normals[]   = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
        const float uvs[]       = {0.f, 1.f, 1.f, 1.f, 0.f, 0.f}; // top-left origin: (0,0) is the top corner
        const float tangents[]  = {1.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 1.f};
        const float colours[]   = {1.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f};
        const uint16_t indices[] = {0, 1, 2};

        Builder b;
        std::string attributes = "\"POSITION\":" + std::to_string(b.Add(positions, sizeof(positions), "VEC3", kFloat, 3));
        if (t.normals) attributes += ",\"NORMAL\":" + std::to_string(b.Add(normals, sizeof(normals), "VEC3", kFloat, 3));
        attributes += ",\"TEXCOORD_0\":" + std::to_string(b.Add(uvs, sizeof(uvs), "VEC2", kFloat, 3));
        if (t.tangents) attributes += ",\"TANGENT\":" + std::to_string(b.Add(tangents, sizeof(tangents), "VEC4", kFloat, 3));
        if (t.colours) attributes += ",\"COLOR_0\":" + std::to_string(b.Add(colours, sizeof(colours), "VEC4", kFloat, 3));

        std::string primitive = "{\"attributes\":{" + attributes + "},\"mode\":" + std::to_string(t.mode);
        if (t.indexed) primitive += ",\"indices\":" + std::to_string(b.Add(indices, sizeof(indices), "SCALAR", kUShort, 3));
        if (t.material >= 0) primitive += ",\"material\":" + std::to_string(t.material);
        primitive += "}";

        std::string json = "{\"asset\":{\"version\":\"2.0\"}," + t.extra + b.BufferJson() + ",";
        json += t.meshes.empty() ? "\"meshes\":[{\"name\":\"Tri\",\"primitives\":[" + primitive + "]}]" : t.meshes;
        if (!t.materials.empty()) json += "," + t.materials;
        if (!t.images.empty()) json += "," + t.images;
        json += "," + t.nodes + "}";
        return json;
    }

    bool Parse(const std::string& json, ImportedScene* scene, std::string* error = nullptr) {
        return ParseGltfMemory(json.data(), json.size(), nullptr, scene, error);
    }

    bool HasWarning(const ImportedScene& scene, const char* text) {
        for (const std::string& w : scene.warnings)
            if (w.find(text) != std::string::npos) return true;
        return false;
    }

    vec3 Pos(const Vertex& v) { return {v.position[0], v.position[1], v.position[2]}; }
}

TEST_SUITE("glTF parser") {

    TEST_CASE("A triangle is read exactly: positions, normals, UVs and indices") {
        ImportedScene scene;
        std::string   error;
        REQUIRE(Parse(Build({}), &scene, &error));
        CHECK(error.empty());

        REQUIRE(scene.meshes.size() == 1);
        REQUIRE(scene.meshes[0].primitives.size() == 1);
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        REQUIRE(p.vertices.size() == 3);
        REQUIRE(p.indices.size() == 3);
        CHECK(p.indices[0] == 0);
        CHECK(p.indices[1] == 1);
        CHECK(p.indices[2] == 2);

        CHECK(p.vertices[1].position[0] == 1.f);
        CHECK(p.vertices[2].position[1] == 1.f);
        CHECK(p.vertices[0].normal[2] == 1.f);
        CHECK(p.material == -1);
        CHECK_FALSE(p.hasTangents);
        CHECK(p.vertices[0].colour == 0xFFFFFFFF); // no COLOR_0: white
        CHECK(scene.warnings.empty());
    }

    TEST_CASE("V is not flipped: glTF's UV origin is already top-left") {
        ImportedScene scene;
        REQUIRE(Parse(Build({}), &scene));
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        CHECK(p.vertices[0].uv[1] == 1.f); // bottom corner keeps v = 1 (an OBJ import would flip it)
        CHECK(p.vertices[2].uv[1] == 0.f);
    }

    TEST_CASE("Winding is kept: a CCW triangle's face normal agrees with its authored normal") {
        // glTF and the engine are both right-handed with CCW front faces, so
        // the parser must not mirror or rewind anything
        ImportedScene scene;
        REQUIRE(Parse(Build({}), &scene));
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        const vec3 a = Pos(p.vertices[p.indices[0]]);
        const vec3 b = Pos(p.vertices[p.indices[1]]);
        const vec3 c = Pos(p.vertices[p.indices[2]]);
        const vec3 face = Math::Cross(b - a, c - a);
        CHECK(face.z > 0.f);
        CHECK(p.vertices[0].normal[2] > 0.f);
    }

    TEST_CASE("A primitive without indices gets 0..n-1") {
        Triangle t;
        t.indexed = false;
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        REQUIRE(p.indices.size() == 3);
        CHECK(p.indices[2] == 2);
    }

    TEST_CASE("A primitive without normals gets flat normals facing its front") {
        Triangle t;
        t.normals  = false;
        t.tangents = true; // meaningless without normals: dropped
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        REQUIRE(p.vertices.size() == 3);
        for (const Vertex& v : p.vertices) {
            CHECK(v.normal[2] == doctest::Approx(1.f));
            CHECK(v.tangent[3] == 0.f);
        }
        CHECK_FALSE(p.hasTangents);
        CHECK(HasWarning(scene, "TANGENT without NORMAL"));
    }

    TEST_CASE("Tangents from the file are kept with their handedness") {
        Triangle t;
        t.tangents = true;
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        CHECK(p.hasTangents);
        CHECK(p.vertices[0].tangent[0] == 1.f);
        CHECK(p.vertices[0].tangent[3] == 1.f);
    }

    TEST_CASE("COLOR_0 is packed into the vertex colour") {
        Triangle t;
        t.colours = true;
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        CHECK(p.vertices[0].colour == Math::PackRGBA({1.f, 0.f, 0.f, 1.f}));
        CHECK(p.vertices[2].colour == Math::PackRGBA({0.f, 0.f, 1.f, 1.f}));
    }

    TEST_CASE("Non-triangle primitives are skipped with a warning") {
        Triangle t;
        t.mode = 0; // POINTS
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        REQUIRE(scene.meshes.size() == 1);
        CHECK(scene.meshes[0].primitives.empty());
        CHECK(HasWarning(scene, "not a triangle list"));
    }

    TEST_CASE("Mesh keys: the name when unique, else the index") {
        const std::string prim = "{\"attributes\":{\"POSITION\":0,\"NORMAL\":1},\"indices\":3}";
        Triangle t;
        t.meshes = "\"meshes\":[{\"name\":\"Crate\",\"primitives\":[" + prim + "]},"
                   "{\"name\":\"Rock\",\"primitives\":[" + prim + "]},"
                   "{\"name\":\"Rock\",\"primitives\":[" + prim + "]},"
                   "{\"primitives\":[" + prim + "]}]";
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        REQUIRE(scene.meshes.size() == 4);
        CHECK(scene.meshes[0].key == "mesh:Crate");
        CHECK(scene.meshes[1].key == "mesh#1");
        CHECK(scene.meshes[2].key == "mesh#2");
        CHECK(scene.meshes[3].key == "mesh#3");
        CHECK(scene.meshes[1].name == "Rock");
    }

    TEST_CASE("The first instancing node's world transform is kept, children included") {
        Triangle t;
        // Node 0 (translate 1,2,3) has child node 1 (scale 2) that uses the mesh
        t.nodes = "\"nodes\":[{\"translation\":[1,2,3],\"children\":[1]},{\"scale\":[2,2,2],\"mesh\":0},"
                  "{\"translation\":[9,9,9],\"mesh\":0}],\"scenes\":[{\"nodes\":[0,2]}],\"scene\":0";
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        const ImportedMesh& mesh = scene.meshes[0];
        CHECK(mesh.instanceCount == 2);
        CHECK(mesh.transform.m[0][0] == doctest::Approx(2.f));
        CHECK(mesh.transform.m[3][0] == doctest::Approx(1.f)); // row-vector: translation in row 3
        CHECK(mesh.transform.m[3][1] == doctest::Approx(2.f));
        CHECK(mesh.transform.m[3][2] == doctest::Approx(3.f));
    }

    TEST_CASE("A mesh no node uses keeps the identity transform") {
        Triangle t;
        t.nodes = "\"nodes\":[]";
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        CHECK(scene.meshes[0].instanceCount == 0);
        CHECK(scene.meshes[0].transform.m[0][0] == 1.f);
        CHECK(scene.meshes[0].transform.m[3][0] == 0.f);
    }

    TEST_CASE("Materials map every factor, texture and alpha setting") {
        Triangle t;
        t.material  = 0;
        t.materials = "\"materials\":[{\"name\":\"Steel\","
                      "\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.5,0.25,1,0.75],\"metallicFactor\":0.8,"
                      "\"roughnessFactor\":0.3,\"baseColorTexture\":{\"index\":0},\"metallicRoughnessTexture\":{\"index\":1}},"
                      "\"normalTexture\":{\"index\":1,\"scale\":0.5},\"occlusionTexture\":{\"index\":1,\"strength\":0.25},"
                      "\"emissiveFactor\":[1,0.5,0],\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":4}},"
                      "\"alphaMode\":\"MASK\",\"alphaCutoff\":0.3,\"doubleSided\":true}]";
        t.images = "\"textures\":[{\"source\":0},{\"source\":1}],"
                   "\"images\":[{\"uri\":\"textures/steel%20base.png\"},{\"uri\":\"textures/orm.png\"}]";
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        REQUIRE(scene.materials.size() == 1);
        const ImportedMaterial& m = scene.materials[0];
        CHECK(m.name == "Steel");
        CHECK(m.baseColor.y == doctest::Approx(0.25f));
        CHECK(m.baseColor.w == doctest::Approx(0.75f));
        CHECK(m.metallic == doctest::Approx(0.8f));
        CHECK(m.roughness == doctest::Approx(0.3f));
        CHECK(m.baseColorImage == 0);
        CHECK(m.metallicRoughnessImage == 1);
        CHECK(m.normalImage == 1);
        CHECK(m.normalScale == doctest::Approx(0.5f));
        CHECK(m.occlusionImage == 1); // packed ORM: the same image in both slots
        CHECK(m.occlusionStrength == doctest::Approx(0.25f));
        CHECK(m.emissive.x == doctest::Approx(1.f));
        CHECK(m.emissiveStrength == doctest::Approx(4.f));
        CHECK(m.alphaMode == ImportedAlphaMode::Mask);
        CHECK(m.alphaCutoff == doctest::Approx(0.3f));
        CHECK(m.doubleSided);
        CHECK(scene.meshes[0].primitives[0].material == 0);

        REQUIRE(scene.images.size() == 2);
        CHECK(scene.images[0].uri == "textures/steel base.png"); // percent-decoded
        CHECK(scene.images[0].bytes.empty());
    }

    TEST_CASE("A material without a PBR block keeps glTF's defaults") {
        Triangle t;
        t.material  = 0;
        t.materials = "\"materials\":[{}]";
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        const ImportedMaterial& m = scene.materials[0];
        CHECK(m.baseColor.x == 1.f);
        CHECK(m.metallic == 1.f);
        CHECK(m.roughness == 1.f);
        CHECK(m.baseColorImage == -1);
        CHECK(m.alphaMode == ImportedAlphaMode::Opaque);
    }

    TEST_CASE("Unsupported texture features are warned about") {
        Triangle t;
        t.material  = 0;
        t.materials = "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0,\"texCoord\":1,"
                      "\"extensions\":{\"KHR_texture_transform\":{\"scale\":[2,2]}}}}}]";
        t.images = "\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"a.png\"}]";
        t.extra  = "\"extensionsUsed\":[\"KHR_texture_transform\"],";
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        CHECK(scene.materials[0].baseColorImage == 0);
        CHECK(HasWarning(scene, "TEXCOORD_1"));
        CHECK(HasWarning(scene, "KHR_texture_transform"));
    }

    TEST_CASE("An image embedded as a data: URI is decoded to bytes") {
        Triangle t;
        // 5 bytes "\x89PNG\r" as base64
        t.images = "\"images\":[{\"uri\":\"data:image/png;base64,iVBORw0=\"}]";
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        REQUIRE(scene.images.size() == 1);
        const ImportedImage& image = scene.images[0];
        CHECK(image.mimeType == "image/png");
        CHECK(image.uri.empty());
        REQUIRE(image.bytes.size() == 5);
        CHECK(image.bytes[0] == 0x89);
        CHECK(image.bytes[1] == 'P');
        CHECK(image.bytes[4] == '\r');
    }

    TEST_CASE("A skin no mesh uses is still read and counted") {
        Triangle t;
        t.extra = "\"skins\":[{\"joints\":[0]}],";
        ImportedScene scene;
        REQUIRE(Parse(Build(t), &scene));
        CHECK(scene.skinCount == 1);
        CHECK(scene.animationCount == 0);
        REQUIRE(scene.skins.size() == 1);
        CHECK(scene.skins[0].key == "skeleton#0");
        REQUIRE(scene.skins[0].joints.size() == 1);
        CHECK(scene.skins[0].joints[0].parent == -1);
        CHECK(scene.skins[0].joints[0].inverseBind.m[0][0] == 1.f); // no inverseBindMatrices: identity
        CHECK(scene.meshes[0].skin == -1); // its node has no "skin"
    }

    TEST_CASE("Broken input fails and leaves the output untouched") {
        ImportedScene scene;
        scene.skinCount = 42; // sentinel
        std::string error;

        CHECK_FALSE(Parse("{ not json", &scene, &error));
        CHECK_FALSE(error.empty());
        CHECK(scene.skinCount == 42);

        CHECK_FALSE(Parse("{\"asset\":{\"version\":\"1.0\"}}", &scene, &error));
        CHECK(scene.skinCount == 42);

        CHECK_FALSE(ParseGltfMemory(nullptr, 0, nullptr, &scene, &error));
        CHECK_FALSE(ParseGltfFile("does_not_exist.gltf", &scene, &error));
        CHECK(scene.skinCount == 42);
    }

    TEST_CASE("A required compression extension is refused") {
        Triangle t;
        t.extra = "\"extensionsUsed\":[\"KHR_draco_mesh_compression\"],"
                  "\"extensionsRequired\":[\"KHR_draco_mesh_compression\"],";
        ImportedScene scene;
        std::string   error;
        CHECK_FALSE(Parse(Build(t), &scene, &error));
        CHECK(error.find("KHR_draco_mesh_compression") != std::string::npos);
    }

    TEST_CASE("An accessor reaching past its buffer fails validation") {
        Triangle t;
        t.indexed = false;
        // Replace the default mesh with one whose POSITION claims 300 vertices
        std::string json = Build(t);
        const std::string from = "\"count\":3,\"type\":\"VEC3\"";
        const size_t at = json.find(from);
        REQUIRE(at != std::string::npos);
        json.replace(at, from.size(), "\"count\":300,\"type\":\"VEC3\"");

        ImportedScene scene;
        std::string   error;
        CHECK_FALSE(Parse(json, &scene, &error));
        CHECK(error.find("validation") != std::string::npos);
    }
}

// ── Skins and animations (roadmap: Skeletal animation, step 1) ─────────────
// One triangle skinned to a two-joint chain under a non-joint "Armature"
// node. The skin lists the child joint first, so the parser must reorder:
//
//   Armature (scale 2)          node 3, not a joint
//     Hip    (translate 0,1,0)  node 1, file joint 1 -> joints[0]
//       Spine (translate 0,0.5,0) node 2, file joint 0 -> joints[1]
//   Body (mesh, skin, translate 5,0,0)  node 0: its transform is ignored

namespace {

    constexpr int kUByte = 5121;

    struct Skinned {
        bool skinOnNode = true;  // false: the mesh node has no "skin"
        bool withWeights = true; // false: the primitive has no JOINTS_0 / WEIGHTS_0
        bool animation  = false;
        // File joint indices and weights of the three vertices
        uint8_t joints[3][4]  = {{0, 1, 0, 0}, {1, 0, 0, 0}, {0, 0, 0, 0}};
        float   weights[3][4] = {{0.5f, 0.5f, 0.f, 0.f}, {2.f, 2.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}};
    };

    std::string BuildSkinned(const Skinned& s) {
        const float    positions[] = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
        const float    normals[]   = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
        const uint16_t indices[]   = {0, 1, 2};
        // Column-major inverse bind matrices: Spine (bind y = 1.5), then Hip (y = 1)
        float ibm[32] = {};
        for (int m = 0; m < 2; ++m)
            for (int d = 0; d < 4; ++d) ibm[m * 16 + d * 5] = 1.f;
        ibm[13]      = -1.5f;
        ibm[16 + 13] = -1.f;

        Builder     b;
        std::string attributes = "\"POSITION\":" + std::to_string(b.Add(positions, sizeof(positions), "VEC3", kFloat, 3)) +
                                 ",\"NORMAL\":" + std::to_string(b.Add(normals, sizeof(normals), "VEC3", kFloat, 3));
        if (s.withWeights) {
            attributes += ",\"JOINTS_0\":" + std::to_string(b.Add(s.joints, sizeof(s.joints), "VEC4", kUByte, 3));
            attributes += ",\"WEIGHTS_0\":" + std::to_string(b.Add(s.weights, sizeof(s.weights), "VEC4", kFloat, 3));
        }
        const int indexAccessor = b.Add(indices, sizeof(indices), "SCALAR", kUShort, 3);
        const int ibmAccessor   = b.Add(ibm, sizeof(ibm), "MAT4", kFloat, 2);

        std::string animations;
        if (s.animation) {
            const float rotTimes[]   = {0.f, 1.f};
            const float rotValues[]  = {0.f, 0.f, 0.f, 1.f, 0.f, 0.70710678f, 0.f, 0.70710678f};
            const float stepTimes[]  = {0.5f, 2.f};
            const float stepValues[] = {0.f, 0.5f, 0.f, 0.f, 1.f, 0.f};
            const float cubicTimes[] = {0.25f, 1.f};
            // Per key: in-tangent, value, out-tangent
            const float cubicValues[] = {0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 0.f, 0.f, 0.f,
                                         0.f, 0.f, 0.f, 2.f, 2.f, 2.f, 0.f, 0.f, 0.f};
            const int rt = b.Add(rotTimes, sizeof(rotTimes), "SCALAR", kFloat, 2);
            const int rv = b.Add(rotValues, sizeof(rotValues), "VEC4", kFloat, 2);
            const int st = b.Add(stepTimes, sizeof(stepTimes), "SCALAR", kFloat, 2);
            const int sv = b.Add(stepValues, sizeof(stepValues), "VEC3", kFloat, 2);
            const int ct = b.Add(cubicTimes, sizeof(cubicTimes), "SCALAR", kFloat, 2);
            const int cv = b.Add(cubicValues, sizeof(cubicValues), "VEC3", kFloat, 6);
            auto sampler = [](const int in, const int out, const char* interpolation) {
                return "{\"input\":" + std::to_string(in) + ",\"output\":" + std::to_string(out) +
                       ",\"interpolation\":\"" + interpolation + "\"}";
            };
            animations = ",\"animations\":[{\"name\":\"Walk\",\"channels\":["
                         "{\"sampler\":0,\"target\":{\"node\":1,\"path\":\"rotation\"}},"
                         "{\"sampler\":1,\"target\":{\"node\":2,\"path\":\"translation\"}},"
                         "{\"sampler\":2,\"target\":{\"node\":2,\"path\":\"scale\"}}],"
                         "\"samplers\":[" + sampler(rt, rv, "LINEAR") + "," + sampler(st, sv, "STEP") + "," +
                         sampler(ct, cv, "CUBICSPLINE") + "]}]";
        }

        std::string json = "{\"asset\":{\"version\":\"2.0\"}," + b.BufferJson() + ",";
        json += "\"meshes\":[{\"name\":\"Body\",\"primitives\":[{\"attributes\":{" + attributes +
                "},\"indices\":" + std::to_string(indexAccessor) + "}]}],";
        json += std::string("\"nodes\":[{\"name\":\"Body\",\"mesh\":0,") + (s.skinOnNode ? "\"skin\":0," : "") +
                "\"translation\":[5,0,0]},"
                "{\"name\":\"Hip\",\"translation\":[0,1,0],\"children\":[2]},"
                "{\"name\":\"Spine\",\"translation\":[0,0.5,0]},"
                "{\"name\":\"Armature\",\"scale\":[2,2,2],\"children\":[1]}],"
                "\"scenes\":[{\"nodes\":[0,3]}],\"scene\":0,";
        json += "\"skins\":[{\"name\":\"Armature\",\"joints\":[2,1],\"inverseBindMatrices\":" +
                std::to_string(ibmAccessor) + "}]";
        json += animations + "}";
        return json;
    }
}

TEST_SUITE("glTF parser - skins and animations") {

    TEST_CASE("A skin's joints are read parents first, with names, nodes and rest pose") {
        ImportedScene scene;
        std::string   error;
        REQUIRE(Parse(BuildSkinned({}), &scene, &error));
        REQUIRE(scene.skins.size() == 1);
        const ImportedSkin& skin = scene.skins[0];
        CHECK(skin.key == "skeleton:Armature");
        REQUIRE(skin.joints.size() == 2);

        CHECK(skin.joints[0].name == "Hip");
        CHECK(skin.joints[0].node == 1);
        CHECK(skin.joints[0].parent == -1);
        CHECK(skin.joints[0].translation.y == doctest::Approx(1.f));

        CHECK(skin.joints[1].name == "Spine");
        CHECK(skin.joints[1].node == 2);
        CHECK(skin.joints[1].parent == 0);
        CHECK(skin.joints[1].translation.y == doctest::Approx(0.5f));
        CHECK(skin.joints[1].rotation.w == doctest::Approx(1.f));
        CHECK(skin.joints[1].scale.x == doctest::Approx(1.f));
    }

    TEST_CASE("Inverse bind matrices follow their joints into the new order, as row-vector matrices") {
        ImportedScene scene;
        REQUIRE(Parse(BuildSkinned({}), &scene));
        const ImportedSkin& skin = scene.skins[0];
        CHECK(skin.joints[0].inverseBind.m[3][1] == doctest::Approx(-1.f));   // Hip
        CHECK(skin.joints[1].inverseBind.m[3][1] == doctest::Approx(-1.5f));  // Spine
        CHECK(skin.joints[1].inverseBind.m[1][3] == doctest::Approx(0.f));    // translation in row 3, not column 3
    }

    TEST_CASE("The non-joint parent of the root joints becomes the root transform") {
        ImportedScene scene;
        REQUIRE(Parse(BuildSkinned({}), &scene));
        const mat4& root = scene.skins[0].rootTransform;
        CHECK(root.m[0][0] == doctest::Approx(2.f));
        CHECK(root.m[1][1] == doctest::Approx(2.f));
        CHECK(root.m[3][1] == doctest::Approx(0.f));
    }

    TEST_CASE("A skinned mesh names its skin and ignores its node transform") {
        ImportedScene scene;
        REQUIRE(Parse(BuildSkinned({}), &scene));
        const ImportedMesh& mesh = scene.meshes[0];
        CHECK(mesh.skin == 0);
        CHECK(mesh.transform.m[3][0] == 0.f); // the node's translate 5 is not baked
        CHECK(mesh.transform.m[0][0] == 1.f);
    }

    TEST_CASE("Joint indices are remapped to the new order and weights normalised") {
        ImportedScene scene;
        REQUIRE(Parse(BuildSkinned({}), &scene));
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        REQUIRE(p.skin.size() == 3);

        // Vertex 0: file joints (0 Spine, 1 Hip) -> (1, 0), half each
        CHECK(p.skin[0].joints[0] == 1);
        CHECK(p.skin[0].joints[1] == 0);
        CHECK(p.skin[0].weights[0] == doctest::Approx(0.5f));
        CHECK(p.skin[0].weights[1] == doctest::Approx(0.5f));

        // Vertex 1: weights 2 + 2 normalised to 0.5 + 0.5
        CHECK(p.skin[1].joints[0] == 0);
        CHECK(p.skin[1].joints[1] == 1);
        CHECK(p.skin[1].weights[0] == doctest::Approx(0.5f));
        CHECK(p.skin[1].weights[1] == doctest::Approx(0.5f));

        // Vertex 2: no weight at all -> the root joint, fully
        CHECK(p.skin[2].joints[0] == 0);
        CHECK(p.skin[2].weights[0] == doctest::Approx(1.f));
        CHECK(HasWarning(scene, "without any weight"));

        // Unused slots are joint 0, weight 0
        CHECK(p.skin[0].joints[2] == 0);
        CHECK(p.skin[0].weights[2] == 0.f);
        for (const ImportedSkinWeights& s : p.skin)
            CHECK(s.weights[0] + s.weights[1] + s.weights[2] + s.weights[3] == doctest::Approx(1.f));
    }

    TEST_CASE("A joint index beyond the skin drops that influence") {
        Skinned s;
        s.joints[0][1] = 7; // the skin has 2 joints
        ImportedScene scene;
        REQUIRE(Parse(BuildSkinned(s), &scene));
        const ImportedSkinWeights& w = scene.meshes[0].primitives[0].skin[0];
        CHECK(w.joints[0] == 1);
        CHECK(w.weights[0] == doctest::Approx(1.f));
        CHECK(w.weights[1] == 0.f);
        CHECK(HasWarning(scene, "joint index beyond its skin"));
    }

    TEST_CASE("Joint weights on a mesh no skinned node uses are dropped with a warning") {
        Skinned s;
        s.skinOnNode = false;
        ImportedScene scene;
        REQUIRE(Parse(BuildSkinned(s), &scene));
        const ImportedMesh& mesh = scene.meshes[0];
        CHECK(mesh.skin == -1);
        CHECK(mesh.primitives[0].skin.empty());
        CHECK(mesh.transform.m[3][0] == doctest::Approx(5.f)); // static again: the node transform is baked
        CHECK(HasWarning(scene, "no skinned node uses it"));
        CHECK(scene.skins.size() == 1); // the skin itself is still read
    }

    TEST_CASE("A skinned mesh's primitive without weights is bound to the root joint") {
        Skinned s;
        s.withWeights = false;
        ImportedScene scene;
        REQUIRE(Parse(BuildSkinned(s), &scene));
        const ImportedPrimitive& p = scene.meshes[0].primitives[0];
        REQUIRE(p.skin.size() == 3);
        CHECK(p.skin[1].joints[0] == 0);
        CHECK(p.skin[1].weights[0] == doctest::Approx(1.f));
        CHECK(HasWarning(scene, "has no joint weights"));
    }

    TEST_CASE("A static file has no skins and no skin data") {
        ImportedScene scene;
        REQUIRE(Parse(Build({}), &scene));
        CHECK(scene.skins.empty());
        CHECK(scene.animations.empty());
        CHECK(scene.meshes[0].skin == -1);
        CHECK(scene.meshes[0].primitives[0].skin.empty());
    }

    TEST_CASE("Animation channels keep their node, path, interpolation, times and values") {
        Skinned s;
        s.animation = true;
        ImportedScene scene;
        std::string   error;
        REQUIRE(Parse(BuildSkinned(s), &scene, &error));
        REQUIRE(scene.animations.size() == 1);
        const ImportedAnimation& a = scene.animations[0];
        CHECK(a.key == "anim:Walk");
        CHECK(a.start == doctest::Approx(0.f));
        CHECK(a.end == doctest::Approx(2.f));
        REQUIRE(a.channels.size() == 3);

        const ImportedChannel& rot = a.channels[0];
        CHECK(rot.node == 1);
        CHECK(rot.path == ImportedChannelPath::Rotation);
        CHECK(rot.interpolation == ImportedInterpolation::Linear);
        CHECK(rot.Components() == 4);
        REQUIRE(rot.times.size() == 2);
        REQUIRE(rot.values.size() == 8);
        CHECK(rot.values[5] == doctest::Approx(0.70710678f));

        const ImportedChannel& step = a.channels[1];
        CHECK(step.node == 2);
        CHECK(step.path == ImportedChannelPath::Translation);
        CHECK(step.interpolation == ImportedInterpolation::Step);
        CHECK(step.times[0] == doctest::Approx(0.5f));
        CHECK(step.values[4] == doctest::Approx(1.f));

        const ImportedChannel& cubic = a.channels[2];
        CHECK(cubic.path == ImportedChannelPath::Scale);
        CHECK(cubic.interpolation == ImportedInterpolation::CubicSpline);
        REQUIRE(cubic.values.size() == 18); // 2 keys x (in, value, out) x 3
        CHECK(cubic.values[3] == doctest::Approx(1.f));
        CHECK(cubic.values[12] == doctest::Approx(2.f));
    }

    TEST_CASE("Keys: names when unique, else the index, for skeletons and animations too") {
        // Two skins and two animations with the same names
        Skinned s;
        s.animation = true;
        std::string json = BuildSkinned(s);
        const std::string skinFrom = "\"skins\":[{\"name\":\"Armature\",\"joints\":[2,1],\"inverseBindMatrices\":";
        const size_t at = json.find(skinFrom);
        REQUIRE(at != std::string::npos);
        json.replace(at, skinFrom.size(), "\"skins\":[{\"name\":\"Rig\",\"joints\":[1]},{\"name\":\"Rig\",\"joints\":[1]},"
                                          "{\"name\":\"Armature\",\"joints\":[2,1],\"inverseBindMatrices\":");
        json.replace(json.find("\"skin\":0"), 8, "\"skin\":2");
        ImportedScene scene;
        std::string   error;
        REQUIRE(Parse(json, &scene, &error));
        REQUIRE(scene.skins.size() == 3);
        CHECK(scene.skins[0].key == "skeleton#0");
        CHECK(scene.skins[1].key == "skeleton#1");
        CHECK(scene.skins[2].key == "skeleton:Armature");
        CHECK(scene.meshes[0].skin == 2);
    }
}