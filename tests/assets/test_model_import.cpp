#include <doctest/doctest.h>
#include "asset_scanner.hpp"
#include "cooker.hpp"
#include "math.hpp"
#include "mesh_loader.hpp"
#include "model_import.hpp"
#include "model_meta.hpp"
#include "support/stub_renderer.hpp"

#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

// ── Model import: materials and textures (roadmap: glTF import, step 5) ────
// The mapping from a glTF material to a .noxmat, and the import end to end:
// a .gltf on disk -> scanner -> .noxmat files, texture .metas, extracted
// images, and meshes whose submeshes name their materials.

namespace fs = std::filesystem;

namespace {

    // A 1x1 PNG
    constexpr const char* kPng =
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==";

    std::vector<uint8_t> PngBytes() {
        static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::vector<uint8_t> out;
        uint32_t             bits = 0;
        int                  n    = 0;
        for (const char* p = kPng; *p && *p != '='; ++p) {
            bits = (bits << 6) | static_cast<uint32_t>(strchr(table, *p) - table);
            n += 6;
            if (n >= 8) {
                n -= 8;
                out.push_back(static_cast<uint8_t>((bits >> n) & 0xFF));
            }
        }
        return out;
    }

    struct ScratchTree {
        fs::path root;

        explicit ScratchTree(const char* name) : root(fs::temp_directory_path() / "nox_model_import" / name) {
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

    void WriteFile(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    void WriteBytes(const fs::path& path, const std::vector<uint8_t>& bytes) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                     static_cast<std::streamsize>(bytes.size()));
    }

    std::string ReadFile(const fs::path& path) {
        std::ifstream     file(path, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    }

    // One mesh "Box" with one triangle primitive per material in `primitiveMaterials`
    // (-1: none), plus the given materials / textures / images JSON
    std::string Gltf(const std::string& materials, const std::string& images, const std::vector<int>& primitiveMaterials) {
        static const char* kBuffer = "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIAAAA=";
        std::string        primitives;
        for (size_t i = 0; i < primitiveMaterials.size(); ++i) {
            primitives += std::string(i ? "," : "") + "{\"attributes\":{\"POSITION\":0},\"indices\":1" +
                          (primitiveMaterials[i] >= 0 ? ",\"material\":" + std::to_string(primitiveMaterials[i]) : "") +
                          "}";
        }
        std::string json = "{\"asset\":{\"version\":\"2.0\"},"
                           "\"buffers\":[{\"byteLength\":44,\"uri\":\"data:application/octet-stream;base64," +
                           std::string(kBuffer) +
                           "\"}],"
                           "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
                           "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":6}],"
                           "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
                           "{\"bufferView\":1,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}],"
                           "\"meshes\":[{\"name\":\"Box\",\"primitives\":[" + primitives + "]}],"
                           "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}],\"scene\":0";
        if (!materials.empty()) json += "," + materials;
        if (!images.empty()) json += "," + images;
        return json + "}";
    }

    // Two materials: "Steel" with a base colour and a normal map, "Glow" emissive
    const char* kTwoMaterials =
        "\"materials\":[{\"name\":\"Steel\",\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},"
        "\"metallicFactor\":1,\"roughnessFactor\":0.25},\"normalTexture\":{\"index\":1}},"
        "{\"name\":\"Glow\",\"emissiveFactor\":[1,0.5,0]}]";
    const char* kTwoTextures =
        "\"textures\":[{\"source\":0},{\"source\":1}],"
        "\"images\":[{\"uri\":\"tex/albedo.png\"},{\"uri\":\"tex/normal.png\"}]";

    AssetMeta MetaOf(const fs::path& source) {
        AssetMeta meta;
        REQUIRE(ReadMeta((source.string() + ".meta").c_str(), &meta) == MetaReadResult::Ok);
        return meta;
    }

    ModelMetaData ModelMeta(const fs::path& source) {
        ModelMetaData data;
        REQUIRE(ReadModelMeta((source.string() + ".meta").c_str(), &data) == SubAssetReadResult::Ok);
        return data;
    }

    MaterialData ReadMaterial(const fs::path& path) {
        MaterialData data;
        std::string  error;
        REQUIRE(ParseMaterialSource(ReadFile(path), &data, &error));
        return data;
    }

    // Scan, then cook only the meshes (texture and material cooks aren't what
    // these tests are about)
    AssetScanResult ScanAndCookMeshes(const AssetScanner& scanner, AssetTable& table) {
        AssetScanResult result = scanner.Scan(table);
        for (const AssetChange& change : result.changes)
            if (change.needsCook && change.type == AssetType::Mesh) REQUIRE(scanner.Cook(change));
        return result;
    }

    void MarkNewerThanMeta(const fs::path& path) {
        fs::last_write_time(path, fs::last_write_time(path.string() + ".meta") + std::chrono::seconds(2));
    }

    bool HasWarning(const AssetScanResult& result, const char* text) {
        for (const std::string& warning : result.warnings)
            if (warning.find(text) != std::string::npos) return true;
        return false;
    }

    std::vector<NoxSubmesh> CookedSubmeshes(const ScratchTree& tree, const AssetID id) {
        char path[1024];
        REQUIRE(MakeCookedPath(path, sizeof(path), tree.Cooked().c_str(), id, AssetType::Mesh));
        RecordingRenderer       r;
        std::vector<NoxSubmesh> table;
        REQUIRE(MeshLoader::Load(path, &r, id, &table) != INVALID_MESH);
        return table;
    }
}

TEST_SUITE("Model import - materials") {

    TEST_CASE("Material keys: the name when unique, else the index") {
        ImportedScene scene;
        scene.materials.resize(4);
        scene.materials[0].name = "Steel";
        scene.materials[1].name = "Wood";
        scene.materials[2].name = "Wood";
        const std::vector<std::string> keys = ModelMaterialKeys(scene);
        REQUIRE(keys.size() == 4);
        CHECK(keys[0] == "material:Steel");
        CHECK(keys[1] == "material#1");
        CHECK(keys[2] == "material#2");
        CHECK(keys[3] == "material#3");
    }

    TEST_CASE("Base colour and emissive are sRGB-encoded; the rest maps directly") {
        ImportedMaterial m;
        m.baseColor              = {0.5f, 0.f, 1.f, 0.25f};
        m.metallic               = 0.75f;
        m.roughness              = 0.125f;
        m.normalScale            = 2.f;
        m.occlusionStrength      = 0.5f;
        m.baseColorImage         = 0;
        m.normalImage            = 1;
        m.metallicRoughnessImage = 2;
        m.alphaMode              = ImportedAlphaMode::Mask;
        m.alphaCutoff            = 0.3f;

        const AssetID t0 = AssetID::Generate(), t1 = AssetID::Generate();
        const MaterialData data = MaterialFromImported(m, {t0, t1, INVALID_ASSET});

        // Linear 0.5 is sRGB 0.7354, byte 188; 1.0 is exactly 255; alpha
        // stays linear (0.25: 64). R is the low byte
        CHECK(data.tint == ((64u << 24) | (255u << 16) | (0u << 8) | 188u));
        CHECK(data.texture == t0);
        CHECK(data.normalTexture == t1);
        CHECK_FALSE(data.metallicRoughnessTexture.IsValid()); // that image has no texture asset
        CHECK(data.metallic == 0.75f);
        CHECK(data.roughness == 0.125f);
        CHECK(data.normalStrength == 2.f);
        CHECK(data.occlusionStrength == 0.5f);
        CHECK(data.alphaMode == MaterialAlphaMode::Mask);
        CHECK(data.alphaCutoff == doctest::Approx(0.3f));
        CHECK(data.emissiveIntensity == 0.f);
        CHECK(IsValidMaterial(data));
    }

    TEST_CASE("An HDR emissive keeps its brightness in the intensity") {
        ImportedMaterial m;
        m.emissive         = {2.f, 1.f, 0.f};
        m.emissiveStrength = 3.f;
        const MaterialData data = MaterialFromImported(m, {});
        CHECK(data.emissiveIntensity == doctest::Approx(6.f)); // peak 2 times strength 3
        CHECK(data.emissive == ((255u << 24) | (0u << 16) | (188u << 8) | 255u)); // (1, 0.5, 0) in sRGB
    }

    TEST_CASE("White stays exactly white") {
        ImportedMaterial m; // glTF's default base colour: (1, 1, 1, 1)
        CHECK(MaterialFromImported(m, {}).tint == 0xFFFFFFFF);
    }

    TEST_CASE("Blend becomes opaque and double-sided is ignored, with warnings") {
        ImportedMaterial m;
        m.name        = "Glass";
        m.alphaMode   = ImportedAlphaMode::Blend;
        m.doubleSided = true;
        std::vector<std::string> warnings;
        const MaterialData       data = MaterialFromImported(m, {}, &warnings);
        CHECK(data.alphaMode == MaterialAlphaMode::Opaque);
        CHECK(warnings.size() == 2);
    }

    TEST_CASE("Out-of-range and non-finite factors are brought into range") {
        ImportedMaterial m;
        m.metallic          = 4.f;
        m.roughness         = -1.f;
        m.normalScale       = 1e30f;
        m.occlusionStrength = std::nanf("");
        m.alphaCutoff       = 2.f;
        const MaterialData data = MaterialFromImported(m, {});
        CHECK(IsValidMaterial(data));
        CHECK(data.metallic == 1.f);
        CHECK(data.roughness == 0.f);
        CHECK(data.occlusionStrength == 1.f);
    }
}

TEST_SUITE("Model import - end to end") {

    TEST_CASE("The first import creates the materials, sets texture usage, and the meshes name them") {
        ScratchTree tree("first_import");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteBytes(tree.File("tex/normal.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, kTwoTextures, {0, 1, -1}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCookMeshes(scanner, table);

        // Two .noxmat files, each with a .meta, listed in the model's .meta
        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        REQUIRE(model.materials.size() == 2);
        CHECK(model.materials[0].key == "material:Steel");
        CHECK(model.materials[1].key == "material:Glow");
        CHECK(MetaOf(tree.File("m_materials/Steel.noxmat")).id == model.materials[0].id);
        CHECK(MetaOf(tree.File("m_materials/Glow.noxmat")).id == model.materials[1].id);

        // The textures' usage comes from their slots; the normal map's .meta,
        // created as colour by the scan, was corrected on this first import
        const AssetMeta albedo = MetaOf(tree.File("tex/albedo.png"));
        const AssetMeta normal = MetaOf(tree.File("tex/normal.png"));
        CHECK(albedo.usage == TextureUsage::Color);
        CHECK(normal.usage == TextureUsage::Normal);

        const MaterialData steel = ReadMaterial(tree.File("m_materials/Steel.noxmat"));
        CHECK(steel.texture == albedo.id);
        CHECK(steel.normalTexture == normal.id);
        CHECK(steel.roughness == 0.25f);
        const MaterialData glow = ReadMaterial(tree.File("m_materials/Glow.noxmat"));
        CHECK(glow.emissiveIntensity == 1.f);

        // Each primitive's submesh names its material; the third has none
        const std::vector<NoxSubmesh> submeshes = CookedSubmeshes(tree, model.subAssets[0].id);
        REQUIRE(submeshes.size() == 3);
        CHECK(submeshes[0].defaultMaterial == model.materials[0].id);
        CHECK(submeshes[1].defaultMaterial == model.materials[1].id);
        CHECK_FALSE(submeshes[2].defaultMaterial.IsValid());

        // The next scan finds the new .noxmat files as assets
        const AssetScanResult next = scanner.Scan(table);
        CHECK(FindRecord(table, model.materials[0].id));
        CHECK(FindRecord(table, model.materials[1].id));
        (void) next;
    }

    TEST_CASE("A re-import keeps the user's material edits, texture usage and UUIDs") {
        ScratchTree tree("reimport");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteBytes(tree.File("tex/normal.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, kTwoTextures, {0, 1}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCookMeshes(scanner, table);
        const ModelMetaData before = ModelMeta(tree.File("m.gltf"));

        // The user edits the material and changes the normal map's usage
        MaterialData steel = ReadMaterial(tree.File("m_materials/Steel.noxmat"));
        steel.roughness    = 0.9f;
        WriteFile(tree.File("m_materials/Steel.noxmat"), WriteMaterialSource(steel));
        AssetMeta normal = MetaOf(tree.File("tex/normal.png"));
        normal.usage     = TextureUsage::Data;
        REQUIRE(WriteMeta((tree.File("tex/normal.png").string() + ".meta").c_str(), normal));

        // Re-export
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, kTwoTextures, {1, 0}));
        MarkNewerThanMeta(tree.File("m.gltf"));
        ScanAndCookMeshes(scanner, table);

        const ModelMetaData after = ModelMeta(tree.File("m.gltf"));
        CHECK(after.materials == before.materials);
        CHECK(ReadMaterial(tree.File("m_materials/Steel.noxmat")).roughness == 0.9f);
        CHECK(MetaOf(tree.File("tex/normal.png")).usage == TextureUsage::Data);
        CHECK_FALSE(fs::exists(tree.File("m_materials/Steel_2.noxmat")));

        // The swapped primitives now name the other material
        const std::vector<NoxSubmesh> submeshes = CookedSubmeshes(tree, after.subAssets[0].id);
        REQUIRE(submeshes.size() == 2);
        CHECK(submeshes[0].defaultMaterial == after.materials[1].id);
        CHECK(submeshes[1].defaultMaterial == after.materials[0].id);
    }

    TEST_CASE("A name that is taken gets a suffix; an existing file is never overwritten") {
        ScratchTree tree("name_taken");
        WriteFile(tree.File("m_materials/Steel.noxmat"), "the user's own file");
        WriteFile(tree.File("m.gltf"), Gltf("\"materials\":[{\"name\":\"Steel\"}]", "", {0}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        scanner.Scan(table);

        CHECK(ReadFile(tree.File("m_materials/Steel.noxmat")) == "the user's own file");
        CHECK(fs::exists(tree.File("m_materials/Steel_2.noxmat")));
        CHECK(ModelMeta(tree.File("m.gltf")).materials[0].id == MetaOf(tree.File("m_materials/Steel_2.noxmat")).id);
    }

    TEST_CASE("Embedded images are extracted, given a .meta, and rewritten when they change") {
        ScratchTree       tree("embedded");
        const std::string images = std::string("\"textures\":[{\"source\":0}],"
                                               "\"images\":[{\"name\":\"bricks\",\"uri\":\"data:image/png;base64,") +
                                   kPng + "\"}]";
        WriteFile(tree.File("m.gltf"),
                  Gltf("\"materials\":[{\"name\":\"Bricks\",\"normalTexture\":{\"index\":0}}]", images, {0}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        scanner.Scan(table);

        const fs::path png = tree.File("m_textures/bricks.png");
        REQUIRE(fs::exists(png));
        std::ifstream             file(png, std::ios::binary);
        const std::vector<uint8_t> written((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        file.close();
        CHECK(written == PngBytes());

        const AssetMeta meta = MetaOf(png);
        CHECK(meta.usage == TextureUsage::Normal);
        CHECK(ReadMaterial(tree.File("m_materials/Bricks.noxmat")).normalTexture == meta.id);

        // Someone overwrites the extracted copy; the next re-import restores it
        WriteFile(png, "scribbled over");
        MarkNewerThanMeta(tree.File("m.gltf"));
        scanner.Scan(table);
        CHECK(ReadFile(png) != "scribbled over");
        CHECK(MetaOf(png).id == meta.id); // same texture asset
    }

    TEST_CASE("importMaterials off: no files, and meshes have no default materials") {
        ScratchTree tree("no_materials");
        WriteFile(tree.File("m.gltf"), Gltf("\"materials\":[{\"name\":\"Steel\"}]", "", {0}));

        // Set the option before the first import
        AssetMeta container;
        container.id   = AssetID::Generate();
        container.type = AssetType::Model;
        ModelImportSettings settings;
        settings.importMaterials = false;
        REQUIRE(WriteModelMetaWithSettings((tree.File("m.gltf").string() + ".meta").c_str(), container, settings));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCookMeshes(scanner, table);

        CHECK_FALSE(fs::exists(tree.File("m_materials")));
        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        CHECK(model.materials.empty());
        const std::vector<NoxSubmesh> submeshes = CookedSubmeshes(tree, model.subAssets[0].id);
        REQUIRE(submeshes.size() == 1);
        CHECK_FALSE(submeshes[0].defaultMaterial.IsValid());
    }

    TEST_CASE("A material that leaves the file is dropped from the list; its file stays") {
        ScratchTree tree("material_removed");
        WriteFile(tree.File("m.gltf"), Gltf("\"materials\":[{\"name\":\"A\"},{\"name\":\"B\"}]", "", {0, 1}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        scanner.Scan(table);
        REQUIRE(ModelMeta(tree.File("m.gltf")).materials.size() == 2);

        WriteFile(tree.File("m.gltf"), Gltf("\"materials\":[{\"name\":\"A\"}]", "", {0}));
        MarkNewerThanMeta(tree.File("m.gltf"));
        scanner.Scan(table);

        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        REQUIRE(model.materials.size() == 1);
        CHECK(model.materials[0].key == "material:A");
        CHECK(fs::exists(tree.File("m_materials/B.noxmat")));
    }

    TEST_CASE("A texture outside the asset folder or missing is skipped with a warning") {
        ScratchTree tree("bad_uris");
        WriteFile(tree.File("m.gltf"),
                  Gltf("\"materials\":[{\"name\":\"M\",\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}},"
                       "\"normalTexture\":{\"index\":1}}]",
                       "\"textures\":[{\"source\":0},{\"source\":1}],"
                       "\"images\":[{\"uri\":\"../outside.png\"},{\"uri\":\"missing.png\"}]",
                       {0}));

        AssetScanner          scanner(tree.Src(), tree.Cooked());
        AssetTable            table;
        const AssetScanResult result = scanner.Scan(table);

        CHECK(HasWarning(result, "outside the asset folder"));
        CHECK(HasWarning(result, "not found"));
        const MaterialData material = ReadMaterial(tree.File("m_materials/M.noxmat"));
        CHECK_FALSE(material.texture.IsValid());
        CHECK_FALSE(material.normalTexture.IsValid());
    }

    TEST_CASE("CookAll imports a model's materials on its first cook") {
        ScratchTree tree("cook_all");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteBytes(tree.File("tex/normal.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, kTwoTextures, {0}));

        CookAllResult result;
        CookAll(tree.Src().c_str(), tree.Cooked().c_str(), &result);
        CHECK(fs::exists(tree.File("m_materials/Steel.noxmat")));
        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        REQUIRE(model.materials.size() == 2);
        CHECK(CookedSubmeshes(tree, model.subAssets[0].id)[0].defaultMaterial == model.materials[0].id);
    }
}