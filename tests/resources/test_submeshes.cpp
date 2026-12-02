#include <doctest/doctest.h>
#include "cooker.hpp"
#include "material_registry.hpp"
#include "mesh_loader.hpp"
#include "mesh_registry.hpp"
#include "nox_mesh.hpp"
#include "render_system.hpp"
#include "scene_manager.hpp"
#include "texture_registry.hpp"
#include "math.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

// ── Submeshes (roadmap: glTF import, step 3) ───────────────────────────────
// .noxmesh v5's submesh table: what the loader accepts, what the registry
// keeps, and how RenderSystem turns it into one draw per submesh.

namespace {

    // A .noxmesh with `indexCount` indices (a quad strip's worth of triangles
    // over 4 vertices) and the given table, written exactly as the cooker
    // would. `trailing` appends junk, to test the size check.
    bool WriteMesh(const std::string& path, const AssetID id, const uint32_t indexCount,
                   const std::vector<NoxSubmesh>& table, const uint32_t version = NOX_MESH_VERSION,
                   const uint32_t trailing = 0) {
        NoxMeshHeader header{};
        header.magic        = NOX_MESH_MAGIC;
        header.version      = version;
        header.vertexCount  = 4;
        header.indexCount   = indexCount;
        header.id           = id;
        header.submeshCount = static_cast<uint32_t>(table.size());

        Vertex vertices[4] = {};
        for (uint32_t v = 0; v < 4; ++v) vertices[v].position[0] = static_cast<float>(v);
        std::vector<uint32_t> indices(indexCount);
        for (uint32_t i = 0; i < indexCount; ++i) indices[i] = i % 4;

        FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
        bool ok = fwrite(&header, sizeof(header), 1, f) == 1;
        if (!table.empty()) ok = ok && fwrite(table.data(), sizeof(NoxSubmesh), table.size(), f) == table.size();
        ok = ok && fwrite(vertices, sizeof(Vertex), 4, f) == 4;
        if (indexCount > 0) ok = ok && fwrite(indices.data(), sizeof(uint32_t), indexCount, f) == indexCount;
        for (uint32_t i = 0; i < trailing; ++i) ok = ok && fputc(0, f) != EOF;
        return fclose(f) == 0 && ok;
    }

    std::string CookedMeshPath(const std::string& root, const AssetID id) {
        char path[512];
        REQUIRE(MakeCookedPath(path, sizeof(path), root.c_str(), id, AssetType::Mesh));
        return path;
    }
}

TEST_SUITE("Submesh table") {

    TEST_CASE("IsValidSubmeshTable accepts consecutive ranges that cover every index") {
        const AssetID m = AssetID::Generate();
        const NoxSubmesh two[] = {{0, 6, m}, {6, 3, INVALID_ASSET}};
        CHECK(IsValidSubmeshTable(two, 2, 9));
        CHECK(IsValidSubmeshTable(nullptr, 0, 9)); // no table: the whole mesh
        CHECK(IsValidSubmeshTable(two, 1, 6));
    }

    TEST_CASE("IsValidSubmeshTable refuses gaps, overlaps, empty ranges and overruns") {
        const NoxSubmesh gap[]      = {{0, 3, {}}, {6, 3, {}}};
        const NoxSubmesh overlap[]  = {{0, 6, {}}, {3, 6, {}}};
        const NoxSubmesh empty[]    = {{0, 0, {}}, {0, 9, {}}};
        const NoxSubmesh notTris[]  = {{0, 4, {}}, {4, 5, {}}};
        const NoxSubmesh overrun[]  = {{0, 6, {}}, {6, 6, {}}};
        const NoxSubmesh short_[]   = {{0, 6, {}}};
        const NoxSubmesh outOfOrder[] = {{6, 3, {}}, {0, 6, {}}};
        const NoxSubmesh huge[]     = {{0, 3, {}}, {3, 0xFFFFFFFD, {}}}; // would wrap around in 32 bits

        CHECK_FALSE(IsValidSubmeshTable(gap, 2, 9));
        CHECK_FALSE(IsValidSubmeshTable(overlap, 2, 9));
        CHECK_FALSE(IsValidSubmeshTable(empty, 2, 9));
        CHECK_FALSE(IsValidSubmeshTable(notTris, 2, 9));
        CHECK_FALSE(IsValidSubmeshTable(overrun, 2, 9));
        CHECK_FALSE(IsValidSubmeshTable(short_, 1, 9));
        CHECK_FALSE(IsValidSubmeshTable(outOfOrder, 2, 9));
        CHECK_FALSE(IsValidSubmeshTable(huge, 2, 6));
        CHECK_FALSE(IsValidSubmeshTable(nullptr, 1, 9));
    }
}

TEST_SUITE("MeshLoader submeshes") {

    TEST_CASE("A v5 table is read back with its default materials") {
        TestFiles::ScratchDir dir("submesh_load");
        const std::string     path = dir.root + "/two.noxmesh";
        const AssetID         m0   = AssetID::Generate();
        REQUIRE(WriteMesh(path, INVALID_ASSET, 9, {{0, 6, m0}, {6, 3, INVALID_ASSET}}));

        RecordingRenderer       r;
        std::vector<NoxSubmesh> table;
        REQUIRE(MeshLoader::Load(path.c_str(), &r, INVALID_ASSET, &table) != INVALID_MESH);
        REQUIRE(table.size() == 2);
        CHECK(table[0].firstIndex == 0);
        CHECK(table[0].indexCount == 6);
        CHECK(table[0].defaultMaterial == m0);
        CHECK(table[1].firstIndex == 6);
        CHECK(table[1].indexCount == 3);
        CHECK_FALSE(table[1].defaultMaterial.IsValid());
        CHECK(r.lastIndexCount == 9);
    }

    TEST_CASE("A file without a table loads as one submesh covering everything") {
        TestFiles::ScratchDir dir("submesh_none");
        const std::string     path = dir.root + "/whole.noxmesh";
        REQUIRE(WriteMesh(path, INVALID_ASSET, 6, {}));

        RecordingRenderer       r;
        std::vector<NoxSubmesh> table;
        REQUIRE(MeshLoader::Load(path.c_str(), &r, INVALID_ASSET, &table) != INVALID_MESH);
        REQUIRE(table.size() == 1);
        CHECK(table[0].firstIndex == 0);
        CHECK(table[0].indexCount == 6);
        CHECK_FALSE(table[0].defaultMaterial.IsValid());
    }

    TEST_CASE("Invalid tables, wrong sizes and v4 files are rejected before upload") {
        TestFiles::ScratchDir dir("submesh_reject");
        RecordingRenderer     r;
        auto rejected = [&](const char* name, const uint32_t indexCount, const std::vector<NoxSubmesh>& table,
                            const uint32_t version = NOX_MESH_VERSION, const uint32_t trailing = 0) {
            const std::string path = dir.root + "/" + name;
            REQUIRE(WriteMesh(path, INVALID_ASSET, indexCount, table, version, trailing));
            return MeshLoader::Load(path.c_str(), &r) == INVALID_MESH;
        };

        CHECK(rejected("gap.noxmesh", 9, {{0, 3, {}}, {6, 3, {}}}));
        CHECK(rejected("overlap.noxmesh", 9, {{0, 6, {}}, {3, 6, {}}}));
        CHECK(rejected("overrun.noxmesh", 6, {{0, 9, {}}}));
        CHECK(rejected("empty.noxmesh", 6, {{0, 0, {}}, {0, 6, {}}}));
        CHECK(rejected("v4.noxmesh", 6, {}, 4));
        CHECK(rejected("trailing.noxmesh", 6, {}, NOX_MESH_VERSION, 7));
        CHECK(r.meshUploads == 0);

        // A header claiming more submeshes than the file holds (or allowed)
        NoxMeshHeader header{};
        header.magic        = NOX_MESH_MAGIC;
        header.version      = NOX_MESH_VERSION;
        header.vertexCount  = 1000000000;
        header.indexCount   = 1000000000;
        header.submeshCount = 3;
        const std::string path = dir.root + "/lies.noxmesh";
        FILE* f = nullptr;
        REQUIRE(fopen_s(&f, path.c_str(), "wb") == 0);
        if (!f) return; // REQUIRE already failed; spelled out for /analyze (C6387)
        fwrite(&header, sizeof(header), 1, f);
        fclose(f);
        CHECK(MeshLoader::Load(path.c_str(), &r) == INVALID_MESH);
        CHECK(r.meshUploads == 0);
    }

    TEST_CASE("A cooked OBJ is one submesh covering every index, without a default material") {
        TestFiles::ScratchDir dir("submesh_obj");
        const std::string     obj  = dir.root + "/tri.obj";
        const std::string     mesh = dir.root + "/tri.noxmesh";
        FILE* f = nullptr;
        REQUIRE(fopen_s(&f, obj.c_str(), "w") == 0);
        if (!f) return; // REQUIRE already failed; spelled out for /analyze (C6387)
        fputs("v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n", f);
        fclose(f);

        const AssetID id = AssetID::Generate();
        REQUIRE(CookMesh(obj.c_str(), id, mesh.c_str()));

        RecordingRenderer       r;
        std::vector<NoxSubmesh> table;
        REQUIRE(MeshLoader::Load(mesh.c_str(), &r, id, &table) != INVALID_MESH);
        REQUIRE(table.size() == 1);
        CHECK(table[0].firstIndex == 0);
        CHECK(table[0].indexCount == r.lastIndexCount);
        CHECK_FALSE(table[0].defaultMaterial.IsValid());
    }
}

TEST_SUITE("MeshRegistry submeshes") {

    TEST_CASE("The registry keeps each mesh's table, and a reload replaces it") {
        TestFiles::ScratchDir dir("submesh_registry");
        const AssetID         id = AssetID::Generate();
        REQUIRE(WriteMesh(CookedMeshPath(dir.root, id), id, 9, {{0, 6, {}}, {6, 3, {}}}));

        MeshRegistry meshes;
        meshes.Init(dir.root.c_str());
        RecordingRenderer r;
        REQUIRE(meshes.Load(id, &r) != INVALID_MESH);

        uint32_t count = 0;
        const NoxSubmesh* table = meshes.GetSubmeshes(id, &count);
        REQUIRE(table);
        CHECK(count == 2);

        // Re-cooked as one submesh
        REQUIRE(WriteMesh(CookedMeshPath(dir.root, id), id, 9, {{0, 9, {}}}));
        meshes.MarkStale(id);
        meshes.FlushPending(&r);
        table = meshes.GetSubmeshes(id, &count);
        REQUIRE(table);
        CHECK(count == 1);
        CHECK(table[0].indexCount == 9);

        meshes.Unload(id, &r);
        CHECK(meshes.GetSubmeshes(id, &count) == nullptr);
        CHECK(count == 0);
    }

    TEST_CASE("A mesh that isn't loaded has no table") {
        MeshRegistry meshes;
        uint32_t     count = 7;
        CHECK(meshes.GetSubmeshes(AssetID::Generate(), &count) == nullptr);
        CHECK(count == 0);
    }

    TEST_CASE("FlushPending requests the default materials of the meshes it loaded") {
        TestFiles::ScratchDir dir("submesh_requests");
        const AssetID         id = AssetID::Generate();
        const AssetID         m0 = AssetID::Generate();
        const AssetID         m1 = AssetID::Generate();
        REQUIRE(WriteMesh(CookedMeshPath(dir.root, id), id, 9, {{0, 6, m0}, {6, 3, m1}}));

        MeshRegistry     meshes;
        MaterialRegistry materials;
        meshes.Init(dir.root.c_str());
        materials.Init(dir.root.c_str());
        RecordingRenderer r;

        meshes.Request(id);
        meshes.FlushPending(&r, &materials);
        CHECK(meshes.Get(id) != INVALID_MESH);
        CHECK(materials.IsPending(m0));
        CHECK(materials.IsPending(m1));
        CHECK(materials.Count() == 2);

        meshes.Shutdown(&r);
    }
}

TEST_SUITE("RenderSystem submeshes") {

    struct World {
        TestFiles::ScratchDir dir{"submesh_render"};
        SceneManager          scene;
        MaterialRegistry      materials;
        MeshRegistry          meshes;
        TextureRegistry       textures;
        RecordingRenderer     renderer;

        World() {
            meshes.Init(dir.root.c_str());
            textures.Init(dir.root.c_str());
            materials.Init(dir.root.c_str());
        }

        AssetID Material(const uint32_t tint) {
            const AssetID id = AssetID::Generate();
            REQUIRE(TestFiles::WriteCookedMaterial(dir.root, id, INVALID_ASSET, tint));
            REQUIRE(materials.Load(id));
            return id;
        }

        AssetID Mesh(const std::vector<NoxSubmesh>& table, const uint32_t indexCount) {
            const AssetID id = AssetID::Generate();
            REQUIRE(WriteMesh(CookedMeshPath(dir.root, id), id, indexCount, table));
            REQUIRE(meshes.Load(id, &renderer) != INVALID_MESH);
            return id;
        }

        void Draw() {
            renderer.draws.clear();
            RenderSystem::Draw(&scene, &meshes, &materials, &textures, &renderer);
        }
    };

    TEST_CASE("One draw per submesh, each with its range and its default material") {
        World         w;
        const AssetID red  = w.Material(0xFF0000FF);
        const AssetID blue = w.Material(0xFFFF0000);
        const AssetID mesh = w.Mesh({{0, 6, red}, {6, 3, blue}}, 9);
        const EntityID e   = w.scene.CreateEntity("E");
        w.scene.SetMesh(e, mesh);

        w.Draw();
        REQUIRE(w.renderer.draws.size() == 2);
        CHECK(w.renderer.draws[0].range.firstIndex == 0);
        CHECK(w.renderer.draws[0].range.indexCount == 6);
        CHECK(w.renderer.draws[0].material.tint == 0xFF0000FF);
        CHECK(w.renderer.draws[1].range.firstIndex == 6);
        CHECK(w.renderer.draws[1].range.indexCount == 3);
        CHECK(w.renderer.draws[1].material.tint == 0xFFFF0000);
        CHECK(w.renderer.draws[0].mesh == w.renderer.draws[1].mesh);
    }

    TEST_CASE("The entity's material overrides every submesh, and the tint override applies") {
        World         w;
        const AssetID red   = w.Material(0xFF0000FF);
        const AssetID green = w.Material(0xFF00FF00);
        const AssetID mesh  = w.Mesh({{0, 6, red}, {6, 3, INVALID_ASSET}}, 9);
        const EntityID e    = w.scene.CreateEntity("E");
        w.scene.SetMesh(e, mesh);
        w.scene.SetMaterial(e, green, 0x80FFFFFF);

        w.Draw();
        REQUIRE(w.renderer.draws.size() == 2);
        for (const auto& draw : w.renderer.draws)
            CHECK(draw.material.tint == Math::CombineTint(0xFF00FF00, 0x80FFFFFF));
    }

    TEST_CASE("A submesh without a default material draws with the white fallback") {
        World         w;
        const AssetID mesh = w.Mesh({{0, 9, INVALID_ASSET}}, 9);
        const EntityID e   = w.scene.CreateEntity("E");
        w.scene.SetMesh(e, mesh);

        w.Draw();
        REQUIRE(w.renderer.draws.size() == 1);
        CHECK(w.renderer.draws[0].material.tint == 0xFFFFFFFF);
        CHECK(w.renderer.draws[0].material.texture == INVALID_TEXTURE);
        CHECK(w.renderer.draws[0].range.indexCount == 9);
    }
}