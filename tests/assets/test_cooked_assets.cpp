#include <doctest/doctest.h>
#include "support/stub_renderer.hpp"
#include "cooker.hpp"
#include "asset_meta.hpp"
#include "asset_scanner.hpp"
#include "mesh_loader.hpp"
#include "texture_loader.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

// ── Cooked asset identity tests (Phase 13 Step 2) ──────────────────────────
// The AssetID travels source .meta → cooked header → loader check. Covers the
// cook functions, both loaders, and the UUID-based cooking used by the CLI.
// Everything happens inside a scratch folder that each test removes.

namespace fs = std::filesystem;

namespace {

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

// A texture .meta with this UUID and usage
bool WriteTextureMeta(const std::string& metaPath, const AssetID id, const TextureUsage usage) {
    AssetMeta meta;
    meta.id    = id;
    meta.type  = AssetType::Texture;
    meta.usage = usage;
    return WriteMeta(metaPath.c_str(), meta);
}

} // namespace

// ── Cooked headers ─────────────────────────────────────────────────────────

TEST_SUITE("Cooked asset headers") {

    TEST_CASE("CookMesh writes a v5 header carrying the AssetID and one whole-mesh submesh") {
        ScratchDir dir("cooked_mesh_header");
        REQUIRE(WriteText(dir / "tri.obj", k_triangleObj));

        const AssetID id = AssetID::Generate();
        REQUIRE(CookMesh((dir / "tri.obj").c_str(), id, (dir / "tri.noxmesh").c_str()));

        NoxMeshHeader header;
        REQUIRE(ReadHeader(dir / "tri.noxmesh", &header));
        CHECK(header.magic == NOX_MESH_MAGIC);
        CHECK(header.version == NOX_MESH_VERSION);
        CHECK(header.id == id);
        CHECK(header.vertexCount == 3);
        CHECK(header.submeshCount == 1);
        CHECK(header.flags == 0);
        CHECK_FALSE(header.skeleton.IsValid());

        // Header, one submesh, then the vertices and indices, tightly packed
        CHECK(fs::file_size(dir / "tri.noxmesh") ==
              sizeof(NoxMeshHeader) + sizeof(NoxSubmesh) + 3 * sizeof(Vertex) + 3 * sizeof(uint32_t));
    }

    TEST_CASE("CookTexture writes a v4 header carrying the AssetID, colour space and mip count") {
        ScratchDir dir("cooked_tex_header");
        REQUIRE(WriteTga(dir / "white.tga"));

        const AssetID id = AssetID::Generate();
        REQUIRE(CookTexture((dir / "white.tga").c_str(), id, (dir / "white.noxtex").c_str()));

        NoxTexHeader header;
        REQUIRE(ReadHeader(dir / "white.noxtex", &header));
        CHECK(header.magic == NOX_TEX_MAGIC);
        CHECK(header.version == 4);
        CHECK(header.id == id);
        CHECK(header.width == 2);
        CHECK(header.flags == NOX_TEX_FLAG_SRGB); // no .meta: the default, colour
        CHECK(header.mipCount == 2);              // 2x2 and 1x1
        CHECK(header.reserved[0] == 0);
        CHECK(header.reserved[1] == 0);

        // Every level follows the 48-byte header directly, tightly packed
        CHECK(fs::file_size(dir / "white.noxtex") == sizeof(NoxTexHeader) + 2 * 2 * 4 + 1 * 1 * 4);
    }
}

// ── Loaders ────────────────────────────────────────────────────────────────

TEST_SUITE("Loaders check the AssetID") {

    TEST_CASE("MeshLoader: matching ID loads, other ID is rejected before upload") {
        ScratchDir dir("loader_mesh_id");
        REQUIRE(WriteText(dir / "tri.obj", k_triangleObj));
        const AssetID id = AssetID::Generate();
        REQUIRE(CookMesh((dir / "tri.obj").c_str(), id, (dir / "tri.noxmesh").c_str()));

        RecordingRenderer r;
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

        RecordingRenderer r;
        CHECK(TextureLoader::Load((dir / "white.noxtex").c_str(), &r, id) != INVALID_TEXTURE);
        CHECK(r.textureUploads == 1);

        CHECK(TextureLoader::Load((dir / "white.noxtex").c_str(), &r, AssetID::Generate()) == INVALID_TEXTURE);
        CHECK(r.textureUploads == 1);

        CHECK(TextureLoader::Load((dir / "white.noxtex").c_str(), &r) != INVALID_TEXTURE);
    }

    TEST_CASE("Files cooked in the previous formats are rejected") {
        ScratchDir dir("loader_old_versions");
        RecordingRenderer r;

        // v2 .noxmesh: the old 16-byte header followed by one triangle
        struct { uint32_t magic, version, vertexCount, indexCount; } oldMesh = {NOX_MESH_MAGIC, 2, 3, 3};
        uint8_t meshFile[sizeof(oldMesh) + 3 * sizeof(Vertex) + 3 * sizeof(uint32_t)] = {};
        memcpy(meshFile, &oldMesh, sizeof(oldMesh));
        REQUIRE(WriteFile(dir / "old.noxmesh", meshFile, sizeof(meshFile)));
        CHECK(MeshLoader::Load((dir / "old.noxmesh").c_str(), &r) == INVALID_MESH);

        // v3 .noxmesh: a 32-byte header, 36-byte vertices (no tangent).
        // Only the version rejects it, so the scanner re-cooks it
        NoxMeshHeader v3Mesh{};
        v3Mesh.magic       = NOX_MESH_MAGIC;
        v3Mesh.version     = 3;
        v3Mesh.vertexCount = 3;
        v3Mesh.indexCount  = 3;
        uint8_t v3MeshFile[sizeof(NoxMeshHeader) + 3 * 36 + 3 * sizeof(uint32_t)] = {};
        memcpy(v3MeshFile, &v3Mesh, sizeof(v3Mesh));
        REQUIRE(WriteFile(dir / "v3.noxmesh", v3MeshFile, sizeof(v3MeshFile)));
        CHECK(MeshLoader::Load((dir / "v3.noxmesh").c_str(), &r) == INVALID_MESH);

        // v4 .noxmesh: the 32-byte header straight before the 52-byte
        // vertices (no submesh table). Only the version rejects it
        struct { uint32_t magic, version, vertexCount, indexCount; AssetID id; } v4Mesh = {NOX_MESH_MAGIC, 4, 3, 3, {}};
        static_assert(sizeof(v4Mesh) == 32);
        uint8_t v4MeshFile[sizeof(v4Mesh) + 3 * sizeof(Vertex) + 3 * sizeof(uint32_t)] = {};
        memcpy(v4MeshFile, &v4Mesh, sizeof(v4Mesh));
        REQUIRE(WriteFile(dir / "v4.noxmesh", v4MeshFile, sizeof(v4MeshFile)));
        CHECK(MeshLoader::Load((dir / "v4.noxmesh").c_str(), &r) == INVALID_MESH);

        // v1 .noxtex: the old 16-byte header followed by one pixel
        struct { uint32_t magic, version, width, height; } oldTex = {NOX_TEX_MAGIC, 1, 1, 1};
        uint8_t texFile[sizeof(oldTex) + 4] = {};
        memcpy(texFile, &oldTex, sizeof(oldTex));
        REQUIRE(WriteFile(dir / "old.noxtex", texFile, sizeof(texFile)));
        CHECK(TextureLoader::Load((dir / "old.noxtex").c_str(), &r) == INVALID_TEXTURE);

        // v2 .noxtex: the 32-byte header (with AssetID, no flags), then one
        // pixel. Padded to the current header size, so only the version rejects it
        struct { uint32_t magic, version, width, height; AssetID id; } v2Tex = {NOX_TEX_MAGIC, 2, 1, 1, {}};
        static_assert(sizeof(v2Tex) == 32);
        uint8_t v2File[sizeof(NoxTexHeader) + 4] = {};
        memcpy(v2File, &v2Tex, sizeof(v2Tex));
        REQUIRE(WriteFile(dir / "v2.noxtex", v2File, sizeof(v2File)));
        CHECK(TextureLoader::Load((dir / "v2.noxtex").c_str(), &r) == INVALID_TEXTURE);

        // v3 .noxtex: same 48-byte header (mipCount was reserved[0], zero),
        // one level. Readable byte for byte, but only the version says the
        // data has no mips: rejected, so the scanner re-cooks it
        NoxTexHeader v3Tex{};
        v3Tex.magic   = NOX_TEX_MAGIC;
        v3Tex.version = 3;
        v3Tex.width   = 1;
        v3Tex.height  = 1;
        uint8_t v3File[sizeof(NoxTexHeader) + 4] = {};
        memcpy(v3File, &v3Tex, sizeof(v3Tex));
        REQUIRE(WriteFile(dir / "v3.noxtex", v3File, sizeof(v3File)));
        CHECK(TextureLoader::Load((dir / "v3.noxtex").c_str(), &r) == INVALID_TEXTURE);

        CHECK(r.meshUploads == 0);
        CHECK(r.textureUploads == 0);
    }
}

// ── Texture colour space (Lighting step 3, usage since PBR step 1) ─────────

TEST_SUITE("Texture colour space") {

    TEST_CASE("The cook writes the flag it is given") {
        ScratchDir dir("tex_colour_flag");
        REQUIRE(WriteTga(dir / "a.tga"));

        NoxTexHeader header;
        REQUIRE(CookTexture((dir / "a.tga").c_str(), AssetID::Generate(), (dir / "srgb.noxtex").c_str(), true));
        REQUIRE(ReadHeader(dir / "srgb.noxtex", &header));
        CHECK(header.flags == NOX_TEX_FLAG_SRGB);

        REQUIRE(CookTexture((dir / "a.tga").c_str(), AssetID::Generate(), (dir / "linear.noxtex").c_str(), false));
        REQUIRE(ReadHeader(dir / "linear.noxtex", &header));
        CHECK(header.flags == 0);

        REQUIRE(CookTexture((dir / "a.tga").c_str(), AssetID::Generate(), (dir / "normal.noxtex").c_str(),
                            TextureUsage::Normal, false));
        REQUIRE(ReadHeader(dir / "normal.noxtex", &header));
        CHECK(header.flags == NOX_TEX_FLAG_NORMAL); // linear, no sRGB bit
    }

    TEST_CASE("The cook reads usage data from the source's .meta") {
        ScratchDir dir("tex_colour_meta");
        REQUIRE(WriteTga(dir / "rough.tga"));
        const AssetID id = AssetID::Generate();
        REQUIRE(WriteTextureMeta(dir / "rough.tga.meta", id, TextureUsage::Data));

        AssetID cookedId;
        REQUIRE(CookSourceFile((dir / "rough.tga").c_str(), (dir / "cooked").c_str(), &cookedId));
        CHECK(cookedId == id);

        NoxTexHeader header;
        REQUIRE(ReadHeader(CookedPath(dir / "cooked", id, AssetType::Texture), &header));
        CHECK(header.flags == 0);

        // The batch cook and the scanner go through the same CookByType
        REQUIRE(CookByType(AssetType::Texture, (dir / "rough.tga").c_str(), id, (dir / "again.noxtex").c_str()));
        REQUIRE(ReadHeader(dir / "again.noxtex", &header));
        CHECK(header.flags == 0);
    }

    TEST_CASE("A legacy srgb false meta still cooks as data") {
        ScratchDir dir("tex_colour_legacy");
        REQUIRE(WriteTga(dir / "old.tga"));
        REQUIRE(WriteText(dir / "old.tga.meta",
                          "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"texture\", "
                          "\"srgb\": false, \"metaVersion\": 1 }"));

        AssetID id;
        REQUIRE(CookSourceFile((dir / "old.tga").c_str(), (dir / "cooked").c_str(), &id));
        NoxTexHeader header;
        REQUIRE(ReadHeader(CookedPath(dir / "cooked", id, AssetType::Texture), &header));
        CHECK(header.flags == 0);
    }

    TEST_CASE("A new texture's .meta says usage color and cooks as colour") {
        ScratchDir dir("tex_colour_new_meta");
        REQUIRE(WriteTga(dir / "albedo.tga"));

        AssetID id;
        REQUIRE(CookSourceFile((dir / "albedo.tga").c_str(), (dir / "cooked").c_str(), &id));
        const std::string meta = ReadAll(dir / "albedo.tga.meta");
        CHECK(meta.find("\"usage\": \"color\"") != std::string::npos);
        CHECK(meta.find("\"flipGreen\": false") != std::string::npos);

        NoxTexHeader header;
        REQUIRE(ReadHeader(CookedPath(dir / "cooked", id, AssetType::Texture), &header));
        CHECK(header.flags == NOX_TEX_FLAG_SRGB);
    }

    TEST_CASE("TextureLoader passes the colour space to UploadTexture") {
        ScratchDir dir("tex_colour_loader");
        REQUIRE(WriteTga(dir / "a.tga"));
        REQUIRE(CookTexture((dir / "a.tga").c_str(), AssetID::Generate(), (dir / "colour.noxtex").c_str(), true));
        REQUIRE(CookTexture((dir / "a.tga").c_str(), AssetID::Generate(), (dir / "data.noxtex").c_str(), false));

        RecordingRenderer r;
        REQUIRE(TextureLoader::Load((dir / "colour.noxtex").c_str(), &r) != INVALID_TEXTURE);
        REQUIRE(TextureLoader::Load((dir / "data.noxtex").c_str(), &r) != INVALID_TEXTURE);
        REQUIRE(r.textureSrgb.size() == 2);
        CHECK(r.textureSrgb[0]);
        CHECK_FALSE(r.textureSrgb[1]);
    }

    TEST_CASE("A copied data texture keeps its usage when it gets a new UUID") {
        // The scanner renews the copy's UUID; the import settings must survive
        ScratchDir dir("tex_colour_duplicate");
        std::error_code error;
        fs::create_directories(dir.root / "src", error);
        REQUIRE(WriteTga(dir / "src/normal.tga"));
        const AssetID original = AssetID::Generate();
        REQUIRE(WriteTextureMeta(dir / "src/normal.tga.meta", original, TextureUsage::Normal));

        // Copy source + meta later, so the copy has the newer creation time
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        fs::copy_file(dir.root / "src/normal.tga", dir.root / "src/normal_copy.tga", error);
        fs::copy_file(dir.root / "src/normal.tga.meta", dir.root / "src/normal_copy.tga.meta", error);
        REQUIRE_FALSE(error);

        const AssetScanner scanner(dir / "src", dir / "cooked");
        AssetTable         table;
        scanner.Scan(table);

        AssetMeta copy;
        REQUIRE(ReadMeta((dir / "src/normal_copy.tga.meta").c_str(), &copy) == MetaReadResult::Ok);
        CHECK(copy.id != original);                   // renewed
        CHECK(copy.usage == TextureUsage::Normal);    // but still a normal map

        AssetMeta kept;
        REQUIRE(ReadMeta((dir / "src/normal.tga.meta").c_str(), &kept) == MetaReadResult::Ok);
        CHECK(kept.id == original);
        CHECK(kept.usage == TextureUsage::Normal);
    }

    TEST_CASE("Changing usage in the .meta makes the texture stale") {
        ScratchDir dir("tex_colour_stale");
        std::error_code error;
        fs::create_directories(dir.root / "src", error);
        REQUIRE(WriteTga(dir / "src/a.tga"));

        const AssetScanner scanner(dir / "src", dir / "cooked");
        AssetTable         table;
        const AssetScanResult first = scanner.Scan(table);
        for (const AssetChange& change : first.changes) REQUIRE(scanner.Cook(change));
        REQUIRE(scanner.Scan(table).changes.empty());

        // Flip the setting (newer write time than the cooked file)
        AssetMeta meta;
        REQUIRE(ReadMeta((dir / "src/a.tga.meta").c_str(), &meta) == MetaReadResult::Ok);
        meta.usage = TextureUsage::Data;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        REQUIRE(WriteMeta((dir / "src/a.tga.meta").c_str(), meta));
        fs::last_write_time(dir.root / "src/a.tga.meta", fs::file_time_type::clock::now() + std::chrono::hours(1),
                            error);

        const AssetScanResult result = scanner.Scan(table);
        REQUIRE(result.changes.size() == 1);
        CHECK(result.changes[0].kind == AssetChangeKind::Modified);
        REQUIRE(scanner.Cook(result.changes[0]));

        NoxTexHeader header;
        REQUIRE(ReadHeader(CookedPath(dir / "cooked", meta.id, AssetType::Texture), &header));
        CHECK(header.flags == 0);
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
        for (const char* model : {"a.gltf", "a.GLB"}) {
            CAPTURE(model);
            CHECK(AssetTypeFromSourcePath(model, &type));
            CHECK(type == AssetType::Model);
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