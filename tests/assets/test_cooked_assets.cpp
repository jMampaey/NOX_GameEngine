#include <doctest/doctest.h>
#include "cooker.hpp"
#include "asset_meta.hpp"
#include "mesh_loader.hpp"
#include "texture_loader.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

// ── Cooked asset identity tests (Phase 13 Step 2) ──────────────────────────
// The AssetID travels source .meta → cooked header → loader check. Covers the
// cook functions, both loaders, and the UUID-based cooking used by the CLI.
// Everything happens inside a scratch folder that each test removes.

namespace fs = std::filesystem;

namespace {

// Counts uploads so tests can prove a rejected file never reaches the GPU
struct CookedStubRenderer : IRenderer {
    uint32_t meshUploads    = 0;
    uint32_t textureUploads = 0;

    MeshHandle UploadMesh(const Vertex*, uint32_t, const uint32_t*, uint32_t) override { return meshUploads++; }
    TextureHandle UploadTexture(const uint8_t*, uint32_t, uint32_t) override { return textureUploads++; }
    void DestroyMesh(MeshHandle) override {}
    void DestroyTexture(TextureHandle) override {}

    bool Init(void*, uint32_t, uint32_t) override { return false; }
    void Shutdown() override {}
    void BeginFrame() override {}
    void Clear(float, float, float) override {}
    void BeginOffscreen() override {}
    void EndOffscreen() override {}
    bool ResizeOffscreen(uint32_t, uint32_t) override { return false; }
    void SubmitCommandList(void*) override {}
    void EndFrame() override {}
    void Resize(uint32_t, uint32_t) override {}
    [[nodiscard]] void* GetDevice() const override { return nullptr; }
    [[nodiscard]] uint32_t GetFrameIndex() const override { return 0; }
    void GetCurrentRTV(void*) const override {}
    void GetOffscreenSRV(void*, void*) const override {}
    void CopyOffscreenSRVTo(void*) const override {}
    [[nodiscard]] float GetLastGPUFrameTimeMs() const override { return 0.f; }
    void SetCamera(const mat4&, const mat4&) override {}
    void DrawMesh(MeshHandle, const mat4&, const Material&) override {}
    void DrawDebugLines(const vec3*, uint32_t, const vec3&, bool) override {}
};

// A scratch folder, removed again when the test ends (also on failure)
struct ScratchDir {
    fs::path root;
    explicit ScratchDir(const char* name) : root(name) {
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root, error);
    }
    ~ScratchDir() {
        std::error_code error;
        fs::remove_all(root, error);
    }
    [[nodiscard]] std::string operator/(const char* child) const { return (root / child).generic_string(); }
};

constexpr const char* k_triangleObj =
    "v 0 0 0\n" "v 1 0 0\n" "v 0 1 0\n"
    "vt 0 0\n" "vt 1 0\n" "vt 0 1\n"
    "vn 0 0 1\n"
    "f 1/1/1 2/2/1 3/3/1\n";

bool WriteFile(const std::string& path, const void* data, const size_t size) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
    const bool ok = fwrite(data, 1, size, f) == size;
    fclose(f);
    return ok;
}

bool WriteText(const std::string& path, const char* text) { return WriteFile(path, text, strlen(text)); }

// 2x2 uncompressed 32-bit TGA — the simplest image stb_image reads
bool WriteTga(const std::string& path) {
    uint8_t tga[18 + 2 * 2 * 4] = {};
    tga[2]  = 2;    // uncompressed true-colour
    tga[12] = 2;    // width
    tga[14] = 2;    // height
    tga[16] = 32;   // bits per pixel
    tga[17] = 0x28; // 8 alpha bits, top-left origin
    for (int i = 18; i < static_cast<int>(sizeof(tga)); ++i) tga[i] = 0xFF;
    return WriteFile(path, tga, sizeof(tga));
}

template<typename Header>
bool ReadHeader(const std::string& path, Header* out) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
    const bool ok = fread(out, sizeof(Header), 1, f) == 1;
    fclose(f);
    return ok;
}

std::string ReadAll(const std::string& path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return {};
    std::string text;
    char buffer[256];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) text.append(buffer, n);
    fclose(f);
    return text;
}

std::string CookedPath(const std::string& dir, const AssetID id, const AssetType type) {
    char path[512];
    REQUIRE(MakeCookedPath(path, sizeof(path), dir.c_str(), id, type));
    return path;
}

uint32_t CountFiles(const fs::path& dir, const char* extension) {
    uint32_t count = 0;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(dir, error))
        if (entry.path().extension() == extension) ++count;
    return count;
}

} // namespace

// ── Cooked headers ─────────────────────────────────────────────────────────

TEST_SUITE("Cooked asset headers") {

    TEST_CASE("CookMesh writes a v3 header carrying the AssetID") {
        ScratchDir dir("cooked_mesh_header");
        REQUIRE(WriteText(dir / "tri.obj", k_triangleObj));

        const AssetID id = AssetID::Generate();
        REQUIRE(CookMesh((dir / "tri.obj").c_str(), id, (dir / "tri.noxmesh").c_str()));

        NoxMeshHeader header;
        REQUIRE(ReadHeader(dir / "tri.noxmesh", &header));
        CHECK(header.magic == NOX_MESH_MAGIC);
        CHECK(header.version == 3);
        CHECK(header.id == id);
        CHECK(header.vertexCount == 3);
    }

    TEST_CASE("CookTexture writes a v2 header carrying the AssetID") {
        ScratchDir dir("cooked_tex_header");
        REQUIRE(WriteTga(dir / "white.tga"));

        const AssetID id = AssetID::Generate();
        REQUIRE(CookTexture((dir / "white.tga").c_str(), id, (dir / "white.noxtex").c_str()));

        NoxTexHeader header;
        REQUIRE(ReadHeader(dir / "white.noxtex", &header));
        CHECK(header.magic == NOX_TEX_MAGIC);
        CHECK(header.version == 2);
        CHECK(header.id == id);
        CHECK(header.width == 2);
    }
}

// ── Loaders ────────────────────────────────────────────────────────────────

TEST_SUITE("Loaders check the AssetID") {

    TEST_CASE("MeshLoader: matching ID loads, other ID is rejected before upload") {
        ScratchDir dir("loader_mesh_id");
        REQUIRE(WriteText(dir / "tri.obj", k_triangleObj));
        const AssetID id = AssetID::Generate();
        REQUIRE(CookMesh((dir / "tri.obj").c_str(), id, (dir / "tri.noxmesh").c_str()));

        CookedStubRenderer r;
        CHECK(MeshLoader::Load((dir / "tri.noxmesh").c_str(), &r, id) != INVALID_MESH);
        CHECK(r.meshUploads == 1);

        CHECK(MeshLoader::Load((dir / "tri.noxmesh").c_str(), &r, AssetID::Generate()) == INVALID_MESH);
        CHECK(r.meshUploads == 1); // nothing uploaded for the rejected file

        // Transitional: no expected ID → any ID is accepted
        CHECK(MeshLoader::Load((dir / "tri.noxmesh").c_str(), &r) != INVALID_MESH);
    }

    TEST_CASE("TextureLoader: matching ID loads, other ID is rejected before upload") {
        ScratchDir dir("loader_tex_id");
        REQUIRE(WriteTga(dir / "white.tga"));
        const AssetID id = AssetID::Generate();
        REQUIRE(CookTexture((dir / "white.tga").c_str(), id, (dir / "white.noxtex").c_str()));

        CookedStubRenderer r;
        CHECK(TextureLoader::Load((dir / "white.noxtex").c_str(), &r, id) != INVALID_TEXTURE);
        CHECK(r.textureUploads == 1);

        CHECK(TextureLoader::Load((dir / "white.noxtex").c_str(), &r, AssetID::Generate()) == INVALID_TEXTURE);
        CHECK(r.textureUploads == 1);

        CHECK(TextureLoader::Load((dir / "white.noxtex").c_str(), &r) != INVALID_TEXTURE);
    }

    TEST_CASE("Files cooked in the previous formats are rejected") {
        ScratchDir dir("loader_old_versions");
        CookedStubRenderer r;

        // v2 .noxmesh: the old 16-byte header followed by one triangle
        struct { uint32_t magic, version, vertexCount, indexCount; } oldMesh = {NOX_MESH_MAGIC, 2, 3, 3};
        uint8_t meshFile[sizeof(oldMesh) + 3 * sizeof(Vertex) + 3 * sizeof(uint32_t)] = {};
        memcpy(meshFile, &oldMesh, sizeof(oldMesh));
        REQUIRE(WriteFile(dir / "old.noxmesh", meshFile, sizeof(meshFile)));
        CHECK(MeshLoader::Load((dir / "old.noxmesh").c_str(), &r) == INVALID_MESH);

        // v1 .noxtex: the old 16-byte header followed by one pixel
        struct { uint32_t magic, version, width, height; } oldTex = {NOX_TEX_MAGIC, 1, 1, 1};
        uint8_t texFile[sizeof(oldTex) + 4] = {};
        memcpy(texFile, &oldTex, sizeof(oldTex));
        REQUIRE(WriteFile(dir / "old.noxtex", texFile, sizeof(texFile)));
        CHECK(TextureLoader::Load((dir / "old.noxtex").c_str(), &r) == INVALID_TEXTURE);

        CHECK(r.meshUploads == 0);
        CHECK(r.textureUploads == 0);
    }
}

// ── UUID-based cooking ─────────────────────────────────────────────────────

TEST_SUITE("UUID-based cooking") {

    TEST_CASE("AssetTypeFromSourcePath maps extensions case-insensitively") {
        AssetType type = AssetType::Texture;
        CHECK(AssetTypeFromSourcePath("models/Cube.OBJ", &type));
        CHECK(type == AssetType::Mesh);
        for (const char* image : {"a.png", "a.JPG", "a.jpeg", "a.tga"}) {
            CAPTURE(image);
            CHECK(AssetTypeFromSourcePath(image, &type));
            CHECK(type == AssetType::Texture);
        }
        CHECK_FALSE(AssetTypeFromSourcePath("a.fbx", &type));
        CHECK_FALSE(AssetTypeFromSourcePath("a.obj.meta", &type));
        CHECK_FALSE(AssetTypeFromSourcePath(nullptr, &type));
    }

    TEST_CASE("CookSourceFile creates the .meta and cooks to <dir>/<uuid>.noxmesh") {
        ScratchDir dir("cook_source_new");
        REQUIRE(WriteText(dir / "tri.obj", k_triangleObj));

        AssetID id;
        REQUIRE(CookSourceFile((dir / "tri.obj").c_str(), (dir / "cooked").c_str(), &id));

        AssetMeta meta;
        REQUIRE(ReadMeta((dir / "tri.obj.meta").c_str(), &meta) == MetaReadResult::Ok);
        CHECK(meta.id == id);
        CHECK(meta.type == AssetType::Mesh);

        NoxMeshHeader header;
        REQUIRE(ReadHeader(CookedPath(dir / "cooked", id, AssetType::Mesh), &header));
        CHECK(header.id == id);
    }

    TEST_CASE("Re-cooking keeps the UUID and doesn't touch the .meta") {
        ScratchDir dir("cook_source_again");
        REQUIRE(WriteTga(dir / "white.tga"));

        AssetID first, second;
        REQUIRE(CookSourceFile((dir / "white.tga").c_str(), (dir / "cooked").c_str(), &first));
        const std::string metaBefore = ReadAll(dir / "white.tga.meta");
        REQUIRE(CookSourceFile((dir / "white.tga").c_str(), (dir / "cooked").c_str(), &second));

        CHECK(first == second);
        CHECK(ReadAll(dir / "white.tga.meta") == metaBefore);
        CHECK(CountFiles(dir.root / "cooked", ".noxtex") == 1);
    }

    TEST_CASE("A .meta with the wrong type or broken contents is never overwritten") {
        ScratchDir dir("cook_source_bad_meta");
        REQUIRE(WriteText(dir / "tri.obj", k_triangleObj));

        // Declares a texture, but the source is a mesh
        AssetMeta wrongType;
        wrongType.id   = AssetID::Generate();
        wrongType.type = AssetType::Texture;
        REQUIRE(WriteMeta((dir / "tri.obj.meta").c_str(), wrongType));
        const std::string wrongTypeText = ReadAll(dir / "tri.obj.meta");

        CHECK_FALSE(CookSourceFile((dir / "tri.obj").c_str(), (dir / "cooked").c_str()));
        CHECK(ReadAll(dir / "tri.obj.meta") == wrongTypeText);

        // Malformed
        REQUIRE(WriteText(dir / "tri.obj.meta", "{ broken"));
        CHECK_FALSE(CookSourceFile((dir / "tri.obj").c_str(), (dir / "cooked").c_str()));
        CHECK(ReadAll(dir / "tri.obj.meta") == "{ broken");

        CHECK(CountFiles(dir.root / "cooked", ".noxmesh") == 0);
    }

    TEST_CASE("CookAll cooks nested sources and ignores unsupported files") {
        ScratchDir dir("cook_all_nested");
        std::error_code error;
        fs::create_directories(dir.root / "src" / "props" / "crates", error);
        REQUIRE(WriteText(dir / "src/tri.obj", k_triangleObj));
        REQUIRE(WriteText(dir / "src/props/crates/crate.obj", k_triangleObj));
        REQUIRE(WriteTga(dir / "src/props/wood.tga"));
        REQUIRE(WriteText(dir / "src/readme.txt", "not an asset"));

        CookAllResult result;
        CHECK(CookAll((dir / "src").c_str(), (dir / "cooked").c_str(), &result));
        CHECK(result.cooked == 3);
        CHECK(result.failed == 0);
        CHECK(result.duplicates == 0);

        CHECK(CountFiles(dir.root / "cooked", ".noxmesh") == 2);
        CHECK(CountFiles(dir.root / "cooked", ".noxtex") == 1);
        CHECK(fs::exists(dir.root / "src/props/crates/crate.obj.meta"));
        CHECK_FALSE(fs::exists(dir.root / "src/readme.txt.meta"));
    }

    TEST_CASE("CookAll reports a copied source+meta pair as a duplicate UUID") {
        ScratchDir dir("cook_all_duplicate");
        std::error_code error;
        fs::create_directories(dir.root / "src", error);
        REQUIRE(WriteText(dir / "src/a.obj", k_triangleObj));
        REQUIRE(CookSourceFile((dir / "src/a.obj").c_str(), (dir / "cooked").c_str()));

        // Copy the source together with its .meta — the classic duplicate
        fs::copy_file(dir.root / "src/a.obj", dir.root / "src/b.obj", error);
        fs::copy_file(dir.root / "src/a.obj.meta", dir.root / "src/b.obj.meta", error);
        const std::string metaBefore = ReadAll(dir / "src/b.obj.meta");

        CookAllResult result;
        CHECK_FALSE(CookAll((dir / "src").c_str(), (dir / "cooked").c_str(), &result));
        CHECK(result.cooked == 1);
        CHECK(result.duplicates == 1);
        CHECK(ReadAll(dir / "src/b.obj.meta") == metaBefore); // the batch cook never "fixes" it
        CHECK(CountFiles(dir.root / "cooked", ".noxmesh") == 1);
    }

    TEST_CASE("CookAll fails cleanly for a missing source root") {
        ScratchDir dir("cook_all_missing");
        CookAllResult result;
        CHECK_FALSE(CookAll((dir / "does_not_exist").c_str(), (dir / "cooked").c_str(), &result));
        CHECK(result.cooked == 0);
    }
}