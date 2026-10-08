#include <doctest/doctest.h>
#include "support/stub_renderer.hpp"
#include "mesh_registry.hpp"
#include "nox_mesh.hpp"
#include "types.hpp"
#include "support/test_file_io.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

// ── MeshRegistry tests ─────────────────────────────────────────────────────
// The registry is keyed by AssetID (Phase 13): it builds the cooked path
// "<root>/<uuid>.noxmesh" and the loader checks the ID stored in the file.
// The generic registry behaviour is covered once in test_resource_registry.cpp;
// these tests check the mesh-specific wiring end to end with real files.

// Renderer: the shared RecordingRenderer (tests/support/stub_renderer.hpp)

// ── Helpers ────────────────────────────────────────────────────────────────

namespace {

// A cooked folder for one test, removed again afterwards
struct CookedDir {
    std::string root;
    explicit CookedDir(const char* name) : root(name) {
        std::error_code error;
        std::filesystem::remove_all(root, error);
        std::filesystem::create_directories(root, error);
    }
    ~CookedDir() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
};

// Writes a minimal valid .noxmesh for `id` at "<root>/<uuid>.noxmesh".
// storedId (optional) is what goes in the header — to fake a mismatched file.
void WriteCookedMesh(const std::string& root, const AssetID id, const AssetID storedId = INVALID_ASSET) {
    char path[512];
    REQUIRE(MakeCookedPath(path, sizeof(path), root.c_str(), id, AssetType::Mesh));

    Vertex verts[3] = {};
    verts[0].position[0] = 1.f;
    const uint32_t idx[3] = {0, 1, 2};

    NoxMeshHeader header{};
    header.magic       = NOX_MESH_MAGIC;
    header.version     = NOX_MESH_VERSION;
    header.vertexCount = 3;
    header.indexCount  = 3;
    header.id          = storedId.IsValid() ? storedId : id;

    TestFiles::File file(path, "wb");
    REQUIRE(file.IsOpen());
    file.Write(header);
    file.WriteBytes(verts, sizeof(verts));
    file.WriteBytes(idx, sizeof(idx));
    REQUIRE(file.Close());
}

} // namespace

// ── Tests ──────────────────────────────────────────────────────────────────

TEST_SUITE("MeshRegistry") {

    TEST_CASE("Load returns INVALID_MESH for INVALID_ASSET") {
        MeshRegistry reg;
        RecordingRenderer r;
        CHECK(reg.Load(INVALID_ASSET, &r) == INVALID_MESH);
        CHECK(reg.Count() == 0);
    }

    TEST_CASE("Load returns INVALID_MESH for null renderer") {
        MeshRegistry reg;
        CHECK(reg.Load(AssetID::Generate(), nullptr) == INVALID_MESH);
    }

    TEST_CASE("Load of an ID that has no cooked file fails but stays registered") {
        CookedDir dir("reg_missing");
        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;

        const AssetID id = AssetID::Generate();
        CHECK(reg.Load(id, &r) == INVALID_MESH);
        CHECK(reg.Count() == 1); // remembered, so it can load once cooked

        WriteCookedMesh(dir.root, id);
        reg.MarkStale(id); // what EVENT_ASSET_ADDED does
        reg.FlushPending(&r);
        CHECK(reg.Get(id) != INVALID_MESH);
    }

    TEST_CASE("Load builds <root>/<uuid>.noxmesh from the ID") {
        CookedDir dir("reg_load");
        const AssetID id = AssetID::Generate();
        WriteCookedMesh(dir.root, id);

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        CHECK(reg.Load(id, &r) != INVALID_MESH);
        CHECK(reg.Root() == dir.root);
    }

    TEST_CASE("Load rejects a cooked file carrying a different AssetID") {
        CookedDir dir("reg_mismatch");
        const AssetID requested = AssetID::Generate();
        WriteCookedMesh(dir.root, requested, AssetID::Generate()); // right name, wrong header

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        CHECK(reg.Load(requested, &r) == INVALID_MESH);
        CHECK(r.meshUploads == 0); // rejected before anything reached the GPU
    }

    TEST_CASE("Load returns same handle on duplicate ID") {
        CookedDir dir("reg_dup");
        const AssetID id = AssetID::Generate();
        WriteCookedMesh(dir.root, id);

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        const MeshHandle h1 = reg.Load(id, &r);
        const MeshHandle h2 = reg.Load(id, &r);

        CHECK(h1 != INVALID_MESH);
        CHECK(h1 == h2);
        CHECK(r.meshUploads == 1); // only one upload
    }

    TEST_CASE("Get returns INVALID_MESH for an unknown or invalid ID") {
        MeshRegistry reg;
        CHECK(reg.Get(AssetID::Generate()) == INVALID_MESH);
        CHECK(reg.Get(INVALID_ASSET) == INVALID_MESH);
    }

    TEST_CASE("Get returns valid handle after Load") {
        CookedDir dir("reg_get");
        const AssetID id = AssetID::Generate();
        WriteCookedMesh(dir.root, id);

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        const MeshHandle loaded = reg.Load(id, &r);
        CHECK(reg.Get(id) != INVALID_MESH);
        CHECK(reg.Get(id) == loaded);
    }

    TEST_CASE("MarkStale on unknown ID does nothing") {
        MeshRegistry reg;
        RecordingRenderer r;
        reg.MarkStale(AssetID::Generate());
        reg.FlushPending(&r);
        CHECK(r.meshUploads == 0);
    }

    TEST_CASE("MarkStale + FlushPending reloads the same ID with a new handle") {
        CookedDir dir("reg_flush");
        const AssetID id = AssetID::Generate();
        WriteCookedMesh(dir.root, id);

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        const MeshHandle original = reg.Load(id, &r);
        REQUIRE(original != INVALID_MESH);

        reg.MarkStale(id);
        reg.FlushPending(&r);

        const MeshHandle reloaded = reg.Get(id);
        CHECK(reloaded != INVALID_MESH);
        CHECK(reloaded != original); // new handle issued
        CHECK(r.meshDestroys == 1);  // old handle destroyed
        CHECK(reg.Count() == 1);     // still one entry, same ID
    }

    TEST_CASE("FlushPending with no stale meshes does nothing") {
        CookedDir dir("reg_noflush");
        const AssetID id = AssetID::Generate();
        WriteCookedMesh(dir.root, id);

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        reg.Load(id, &r);
        const uint32_t uploadsBefore = r.meshUploads;
        reg.FlushPending(&r);
        CHECK(r.meshUploads == uploadsBefore); // no extra uploads
    }

    TEST_CASE("Shutdown destroys all handles") {
        CookedDir dir("reg_shut");
        const AssetID a = AssetID::Generate();
        const AssetID b = AssetID::Generate();
        WriteCookedMesh(dir.root, a);
        WriteCookedMesh(dir.root, b);

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        reg.Load(a, &r);
        reg.Load(b, &r);
        reg.Shutdown(&r);

        CHECK(r.meshDestroys == 2);
        CHECK(reg.Get(a) == INVALID_MESH);
        CHECK(reg.Get(b) == INVALID_MESH);
    }

    TEST_CASE("Two different IDs never alias") {
        CookedDir dir("reg_alias");
        const AssetID a = AssetID::Generate();
        const AssetID b = AssetID::Generate();
        WriteCookedMesh(dir.root, a);
        WriteCookedMesh(dir.root, b);

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        const MeshHandle hA = reg.Load(a, &r);
        const MeshHandle hB = reg.Load(b, &r);

        CHECK(hA != INVALID_MESH);
        CHECK(hB != INVALID_MESH);
        CHECK(hA != hB);
        CHECK(r.meshUploads == 2);

        // Reloading one leaves the other untouched
        reg.MarkStale(a);
        reg.FlushPending(&r);
        CHECK(reg.Get(b) == hB);
        CHECK(reg.Get(a) != hA);
    }

    TEST_CASE("Unload releases only the given ID") {
        CookedDir dir("reg_unload");
        const AssetID a = AssetID::Generate();
        const AssetID b = AssetID::Generate();
        WriteCookedMesh(dir.root, a);
        WriteCookedMesh(dir.root, b);

        MeshRegistry reg;
        reg.Init(dir.root.c_str());
        RecordingRenderer r;
        reg.Load(a, &r);
        const MeshHandle hB = reg.Load(b, &r);

        reg.Unload(a, &r);
        CHECK(reg.Get(a) == INVALID_MESH);
        CHECK(reg.Get(b) == hB);
        CHECK(r.meshDestroys == 1);
    }
}