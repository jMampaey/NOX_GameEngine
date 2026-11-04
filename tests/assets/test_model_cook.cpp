#include <doctest/doctest.h>
#include "support/stub_renderer.hpp"
#include "asset_scanner.hpp"
#include "cooker.hpp"
#include "math.hpp"
#include "mesh_loader.hpp"
#include "model_cook.hpp"
#include "model_meta.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// ── Model cook (roadmap: glTF import, step 4) ──────────────────────────────
// BuildModelMesh on hand-built ImportedMeshes (submeshes, baked transforms,
// mirroring, tangents), the model import settings in the .meta, and the cook
// end to end: .gltf on disk -> scanner -> <uuid>.noxmesh -> MeshLoader.

namespace fs = std::filesystem;

namespace {

    // ── Hand-built meshes ──────────────────────────────────────────────────

    Vertex V(const float x, const float y, const float z, const float u = 0.f, const float v = 0.f) {
        Vertex out{};
        out.position[0] = x;
        out.position[1] = y;
        out.position[2] = z;
        out.normal[2]   = 1.f;
        out.uv[0]       = u;
        out.uv[1]       = v;
        out.colour      = 0xFFFFFFFF;
        return out;
    }

    // One CCW triangle in the XY plane facing +Z, offset along X
    ImportedPrimitive Triangle(const float offsetX = 0.f, const bool withTangents = false) {
        ImportedPrimitive p;
        p.vertices = {V(offsetX, 0, 0, 0, 1), V(offsetX + 1, 0, 0, 1, 1), V(offsetX, 1, 0, 0, 0)};
        p.indices  = {0, 1, 2};
        if (withTangents) {
            for (Vertex& v : p.vertices) {
                v.tangent[0] = 1.f; // +U is +X
                v.tangent[3] = 1.f;
            }
            p.hasTangents = true;
        }
        return p;
    }

    ImportedMesh Mesh(std::vector<ImportedPrimitive> primitives, const mat4& transform = Math::Identity()) {
        ImportedMesh mesh;
        mesh.key        = "mesh:Test";
        mesh.primitives = std::move(primitives);
        mesh.transform  = transform;
        return mesh;
    }

    vec3 Pos(const Vertex& v) { return {v.position[0], v.position[1], v.position[2]}; }
    vec3 Normal(const Vertex& v) { return {v.normal[0], v.normal[1], v.normal[2]}; }
    vec3 Tangent(const Vertex& v) { return {v.tangent[0], v.tangent[1], v.tangent[2]}; }

    // ── Files ──────────────────────────────────────────────────────────────

    struct ScratchTree {
        fs::path root;

        explicit ScratchTree(const char* name) : root(fs::temp_directory_path() / "nox_model_cook" / name) {
            std::error_code error;
            fs::remove_all(root, error);
            fs::create_directories(root / "src", error);
            fs::create_directories(root / "cooked", error);
        }
        ~ScratchTree() {
            std::error_code error;
            fs::remove_all(root, error);
        }

        [[nodiscard]] std::string Src() const { return (root / "src").generic_string(); }
        [[nodiscard]] std::string Cooked() const { return (root / "cooked").generic_string(); }
        [[nodiscard]] fs::path    File(const std::string& relative) const { return root / "src" / relative; }
    };

    struct GltfMesh {
        std::string name;
        int         primitives = 1;
    };

    // One triangle (positions + indices, no normals: flat ones are made) in a
    // base64 data: URI; each mesh repeats it once per primitive. Every mesh
    // gets a node; `translation` moves the first one
    std::string Gltf(const std::vector<GltfMesh>& meshes, const char* translation = nullptr) {
        static const char* kBuffer = "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIAAAA=";
        std::string meshJson, nodes, sceneNodes;
        for (size_t i = 0; i < meshes.size(); ++i) {
            std::string primitives;
            for (int p = 0; p < meshes[i].primitives; ++p)
                primitives += std::string(p ? "," : "") + "{\"attributes\":{\"POSITION\":0},\"indices\":1}";
            meshJson += std::string(i ? "," : "") + "{\"name\":\"" + meshes[i].name + "\",\"primitives\":[" +
                        primitives + "]}";
            nodes += std::string(i ? "," : "") + "{\"mesh\":" + std::to_string(i) +
                     (i == 0 && translation ? std::string(",\"translation\":") + translation : std::string()) + "}";
            sceneNodes += std::string(i ? "," : "") + std::to_string(i);
        }
        return "{\"asset\":{\"version\":\"2.0\"},"
               "\"buffers\":[{\"byteLength\":44,\"uri\":\"data:application/octet-stream;base64," +
               std::string(kBuffer) +
               "\"}],"
               "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
               "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":6}],"
               "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
               "{\"bufferView\":1,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}],"
               "\"meshes\":[" + meshJson + "],\"nodes\":[" + nodes + "],\"scenes\":[{\"nodes\":[" + sceneNodes +
               "]}],\"scene\":0}";
    }

    void WriteFile(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string ReadFile(const fs::path& path) {
        std::ifstream     file(path, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    }

    std::vector<SubAssetEntry> SubAssets(const fs::path& source) {
        std::vector<SubAssetEntry> entries;
        REQUIRE(ReadSubAssets((source.string() + ".meta").c_str(), &entries) == SubAssetReadResult::Ok);
        return entries;
    }

    AssetMeta ContainerMeta(const fs::path& source) {
        AssetMeta meta;
        REQUIRE(ReadMeta((source.string() + ".meta").c_str(), &meta) == MetaReadResult::Ok);
        return meta;
    }

    AssetScanResult ScanAndCook(const AssetScanner& scanner, AssetTable& table) {
        AssetScanResult result = scanner.Scan(table);
        for (const AssetChange& change : result.changes)
            if (change.needsCook) REQUIRE(scanner.Cook(change));
        return result;
    }

    uint32_t Count(const AssetScanResult& result, const AssetChangeKind kind) {
        uint32_t n = 0;
        for (const AssetChange& change : result.changes)
            if (change.kind == kind) ++n;
        return n;
    }

    // Loads a cooked mesh the way the registry does, with its table
    bool LoadCooked(const std::string& cookedDir, const AssetID id, RecordingRenderer& r,
                    std::vector<NoxSubmesh>* table) {
        char path[1024];
        REQUIRE(MakeCookedPath(path, sizeof(path), cookedDir.c_str(), id, AssetType::Mesh));
        return MeshLoader::Load(path, &r, id, table) != INVALID_MESH;
    }
}

TEST_SUITE("Model cook - BuildModelMesh") {

    TEST_CASE("Every primitive becomes one submesh, in file order") {
        ModelMeshData data;
        REQUIRE(BuildModelMesh(Mesh({Triangle(0.f), Triangle(5.f)}), {}, &data));

        REQUIRE(data.submeshes.size() == 2);
        CHECK(data.submeshes[0].firstIndex == 0);
        CHECK(data.submeshes[0].indexCount == 3);
        CHECK(data.submeshes[1].firstIndex == 3);
        CHECK(data.submeshes[1].indexCount == 3);
        CHECK_FALSE(data.submeshes[0].defaultMaterial.IsValid()); // materials arrive in step 5
        CHECK(data.indices.size() == 6);

        // The second range draws the second triangle (offset along X)
        for (uint32_t i = 3; i < 6; ++i) CHECK(data.vertices[data.indices[i]].position[0] >= 5.f);
        for (uint32_t i = 0; i < 3; ++i) CHECK(data.vertices[data.indices[i]].position[0] <= 1.f);
    }

    TEST_CASE("The node transform is baked, then the import scale") {
        ModelImportSettings settings;
        settings.scale = 2.f;
        ModelMeshData data;
        REQUIRE(BuildModelMesh(Mesh({Triangle()}, Math::Translate({1.f, 2.f, 3.f})), settings, &data));

        bool found = false;
        for (const Vertex& v : data.vertices) {
            if (v.position[1] != doctest::Approx(4.f) || v.position[0] != doctest::Approx(4.f)) continue;
            CHECK(v.position[2] == doctest::Approx(6.f)); // (1,0,0) -> ((1+1)*2, 2*2, 3*2)
            found = true;
        }
        CHECK(found);
    }

    TEST_CASE("Normals follow a non-uniform scale with the inverse transpose") {
        ImportedPrimitive p = Triangle();
        const float       s = 1.f / std::sqrt(2.f);
        for (Vertex& v : p.vertices) {
            v.normal[0] = s;
            v.normal[1] = s;
            v.normal[2] = 0.f;
        }
        ModelMeshData data;
        REQUIRE(BuildModelMesh(Mesh({p}, Math::Scale({2.f, 1.f, 1.f})), {}, &data));

        // (1,1,0) under scale (2,1,1): the surface stretches along X, so its
        // normal leans towards Y: (0.5, 1, 0), normalised
        const vec3 expected = Math::Normalize(vec3{0.5f, 1.f, 0.f});
        for (const Vertex& v : data.vertices) {
            CHECK(v.normal[0] == doctest::Approx(expected.x));
            CHECK(v.normal[1] == doctest::Approx(expected.y));
        }
    }

    TEST_CASE("A mirroring transform reverses the winding and flips the tangent handedness") {
        ModelImportSettings settings; // Auto: the file's tangents are kept
        ModelMeshData       data;
        REQUIRE(BuildModelMesh(Mesh({Triangle(0.f, true)}, Math::Scale({-1.f, 1.f, 1.f})), settings, &data));
        REQUIRE(data.tangentsFromFile);
        REQUIRE(data.indices.size() == 3);

        const vec3 a    = Pos(data.vertices[data.indices[0]]);
        const vec3 b    = Pos(data.vertices[data.indices[1]]);
        const vec3 c    = Pos(data.vertices[data.indices[2]]);
        const vec3 face = Math::Cross(b - a, c - a);
        CHECK(Math::Dot(face, Normal(data.vertices[0])) > 0.f); // still CCW from the side the normal faces

        for (const Vertex& v : data.vertices) {
            CHECK(v.tangent[0] == doctest::Approx(-1.f)); // +U now runs along -X
            CHECK(v.tangent[3] == -1.f);
            // The bitangent w * cross(n, t) still points along +Y, where the texture's +V is
            const vec3 bitangent = Math::Cross(Normal(v), Tangent(v)) * v.tangent[3];
            CHECK(bitangent.y == doctest::Approx(1.f));
        }
    }

    TEST_CASE("Tangents: the file's when every primitive has them, else MikkTSpace") {
        ModelMeshData data;
        REQUIRE(BuildModelMesh(Mesh({Triangle(0.f, true), Triangle(2.f, true)}), {}, &data));
        CHECK(data.tangentsFromFile);

        REQUIRE(BuildModelMesh(Mesh({Triangle(0.f, true), Triangle(2.f, false)}), {}, &data));
        CHECK_FALSE(data.tangentsFromFile);

        ModelImportSettings generate;
        generate.tangents = ModelTangents::Generate;
        REQUIRE(BuildModelMesh(Mesh({Triangle(0.f, true)}), generate, &data));
        CHECK_FALSE(data.tangentsFromFile);

        for (const Vertex& v : data.vertices) {
            CHECK(Math::Length(Tangent(v)) == doctest::Approx(1.f));
            CHECK((v.tangent[3] == 1.f || v.tangent[3] == -1.f));
        }
    }

    TEST_CASE("No primitives, a singular transform and a bad scale are refused") {
        ModelMeshData data;
        std::string   error;
        CHECK_FALSE(BuildModelMesh(Mesh({}), {}, &data, &error));
        CHECK_FALSE(error.empty());

        CHECK_FALSE(BuildModelMesh(Mesh({Triangle()}, Math::Scale({1.f, 0.f, 1.f})), {}, &data, &error));

        ModelImportSettings zero;
        zero.scale = 0.f;
        CHECK_FALSE(BuildModelMesh(Mesh({Triangle()}), zero, &data, &error));
    }
}

TEST_SUITE("Model import settings") {

    TEST_CASE("Settings round-trip and survive a sub-asset rewrite") {
        ScratchTree       tree("settings_round_trip");
        const std::string path = tree.File("m.gltf.meta").string();

        AssetMeta meta;
        meta.id   = AssetID::Generate();
        meta.type = AssetType::Model;
        ModelImportSettings settings;
        settings.scale           = 0.01f;
        settings.tangents        = ModelTangents::Generate;
        settings.importMaterials = false;
        REQUIRE(WriteModelMetaWithSettings(path.c_str(), meta, settings));

        ModelImportSettings read;
        REQUIRE(ReadModelImportSettings(path.c_str(), &read));
        CHECK(read == settings);

        // The scanner rewrites the list after an import: the settings stay
        REQUIRE(WriteModelMeta(path.c_str(), meta, {{"mesh:A", AssetID::Generate(), AssetType::Mesh}}));
        REQUIRE(ReadModelImportSettings(path.c_str(), &read));
        CHECK(read == settings);

        // And the settings panel keeps the list
        settings.scale = 2.f;
        REQUIRE(WriteModelMetaWithSettings(path.c_str(), meta, settings));
        std::vector<SubAssetEntry> subs;
        REQUIRE(ReadSubAssets(path.c_str(), &subs) == SubAssetReadResult::Ok);
        CHECK(subs.size() == 1);
    }

    TEST_CASE("A missing file means the defaults, and a bad setting is refused, never overwritten") {
        ScratchTree         tree("settings_bad");
        const std::string   path = tree.File("m.gltf.meta").string();
        ModelImportSettings read;
        read.scale = 7.f;
        REQUIRE(ReadModelImportSettings(path.c_str(), &read));
        CHECK(read == ModelImportSettings{});

        const char* bad[] = {"\"scale\": \"big\"", "\"scale\": 0", "\"scale\": -1", "\"tangents\": \"mikk\"",
                             "\"importMaterials\": 1"};
        AssetMeta meta;
        meta.id   = AssetID::Generate();
        meta.type = AssetType::Model;
        for (const char* field : bad) {
            CAPTURE(field);
            const std::string text = std::string("{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", ") +
                                     "\"type\": \"model\", " + field + ", \"metaVersion\": 1 }";
            WriteFile(path, text);
            CHECK_FALSE(ReadModelImportSettings(path.c_str(), &read));
            CHECK_FALSE(WriteModelMeta(path.c_str(), meta, {}));
            CHECK(ReadFile(path) == text);
        }
    }
}

TEST_SUITE("Model cook - end to end") {

    TEST_CASE("The scanner cooks each mesh of a model, and the loader reads it back") {
        ScratchTree tree("end_to_end");
        WriteFile(tree.File("props/kit.gltf"), Gltf({{"Crate", 2}, {"Barrel", 1}}));

        AssetScanner          scanner(tree.Src(), tree.Cooked());
        AssetTable            table;
        const AssetScanResult first = ScanAndCook(scanner, table);
        CHECK(Count(first, AssetChangeKind::Added) == 3);

        const std::vector<SubAssetEntry> subs = SubAssets(tree.File("props/kit.gltf"));
        REQUIRE(subs.size() == 2);

        RecordingRenderer       r;
        std::vector<NoxSubmesh> table0, table1;
        REQUIRE(LoadCooked(tree.Cooked(), subs[0].id, r, &table0));
        CHECK(table0.size() == 2); // Crate: two primitives
        REQUIRE(LoadCooked(tree.Cooked(), subs[1].id, r, &table1));
        CHECK(table1.size() == 1);

        // Cooked and up to date: nothing more to do
        const AssetScanResult again = scanner.Scan(table);
        CHECK(again.changes.empty());
    }

    TEST_CASE("Re-exporting the model re-cooks its meshes under the same UUIDs") {
        ScratchTree tree("reexport");
        WriteFile(tree.File("m.gltf"), Gltf({{"A", 1}}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const AssetID id = SubAssets(tree.File("m.gltf"))[0].id;

        WriteFile(tree.File("m.gltf"), Gltf({{"A", 3}}));
        fs::last_write_time(tree.File("m.gltf"),
                            fs::last_write_time(tree.File("m.gltf.meta")) + std::chrono::seconds(2));
        const AssetScanResult result = ScanAndCook(scanner, table);
        REQUIRE(result.changes.size() == 1);
        CHECK(result.changes[0].kind == AssetChangeKind::Modified);
        CHECK(result.changes[0].id == id);

        RecordingRenderer       r;
        std::vector<NoxSubmesh> submeshes;
        REQUIRE(LoadCooked(tree.Cooked(), id, r, &submeshes));
        CHECK(submeshes.size() == 3);
    }

    TEST_CASE("Changing the import scale re-cooks with the new scale") {
        ScratchTree tree("scale_change");
        WriteFile(tree.File("m.gltf"), Gltf({{"A", 1}}, "[0,0,0]"));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const AssetID id = SubAssets(tree.File("m.gltf"))[0].id;

        ModelImportSettings settings;
        settings.scale = 3.f;
        REQUIRE(WriteModelMetaWithSettings(tree.File("m.gltf.meta").string().c_str(), ContainerMeta(tree.File("m.gltf")),
                                           settings));
        // Newer than the cooked file
        char cooked[1024];
        REQUIRE(MakeCookedPath(cooked, sizeof(cooked), tree.Cooked().c_str(), id, AssetType::Mesh));
        fs::last_write_time(tree.File("m.gltf.meta"), fs::last_write_time(cooked) + std::chrono::seconds(2));

        const AssetScanResult result = ScanAndCook(scanner, table);
        REQUIRE(result.changes.size() == 1);
        CHECK(result.changes[0].kind == AssetChangeKind::Modified);

        // The triangle's corners are 0 or 1 on each axis before scaling, so
        // after it every coordinate of the uploaded first vertex is 0 or 3
        RecordingRenderer r;
        REQUIRE(LoadCooked(tree.Cooked(), id, r, nullptr));
        CHECK(r.lastIndexCount == 3);
        const float x = r.firstVertex.position[0], y = r.firstVertex.position[1];
        CHECK(((x == doctest::Approx(0.f) || x == doctest::Approx(3.f)) &&
               (y == doctest::Approx(0.f) || y == doctest::Approx(3.f))));
    }

    TEST_CASE("A model whose settings can't be read is kept and not cooked") {
        ScratchTree tree("broken_settings");
        WriteFile(tree.File("m.gltf"), Gltf({{"A", 1}}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const AssetID id = SubAssets(tree.File("m.gltf"))[0].id;

        std::string  meta = ReadFile(tree.File("m.gltf.meta"));
        const size_t at   = meta.find("\"tangents\": \"auto\"");
        REQUIRE(at != std::string::npos);
        meta.replace(at, 18, "\"tangents\": \"maybe\"");
        WriteFile(tree.File("m.gltf.meta"), meta);

        const AssetScanResult result = scanner.Scan(table);
        CHECK(result.changes.empty());
        CHECK_FALSE(result.warnings.empty());
        CHECK(FindRecord(table, id));
        CHECK(ReadFile(tree.File("m.gltf.meta")) == meta); // left for the user to fix
    }

    TEST_CASE("CookAll and CookSourceFile cook every mesh of a model") {
        ScratchTree tree("cook_all");
        WriteFile(tree.File("a.gltf"), Gltf({{"A", 1}, {"B", 2}}));
        WriteFile(tree.File("b.gltf"), Gltf({{"C", 1}}));

        CookAllResult result;
        CHECK(CookAll(tree.Src().c_str(), tree.Cooked().c_str(), &result));
        CHECK(result.cooked == 3); // meshes, not model files
        CHECK(result.failed == 0);

        // A model that was never imported gets its list on the way
        const std::vector<SubAssetEntry> subs = SubAssets(tree.File("a.gltf"));
        REQUIRE(subs.size() == 2);
        RecordingRenderer       r;
        std::vector<NoxSubmesh> submeshes;
        REQUIRE(LoadCooked(tree.Cooked(), subs[1].id, r, &submeshes));
        CHECK(submeshes.size() == 2);

        AssetID id;
        CHECK(CookSourceFile(tree.File("b.gltf").string().c_str(), tree.Cooked().c_str(), &id));
        CHECK(id == ContainerMeta(tree.File("b.gltf")).id);
    }

    TEST_CASE("CookAll counts a model it can't read as failed") {
        ScratchTree tree("cook_all_broken");
        WriteFile(tree.File("bad.gltf"), "{ not glTF");

        CookAllResult result;
        CHECK_FALSE(CookAll(tree.Src().c_str(), tree.Cooked().c_str(), &result));
        CHECK(result.failed == 1);
        CHECK(result.cooked == 0);
    }
}