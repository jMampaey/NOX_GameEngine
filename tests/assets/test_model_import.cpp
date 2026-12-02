#include <doctest/doctest.h>
#include "asset_scanner.hpp"
#include "cooker.hpp"
#include "math.hpp"
#include "mesh_loader.hpp"
#include "model_import.hpp"
#include "model_meta.hpp"
#include "nox_mat.hpp"
#include "nox_tex.hpp"
#include "support/stub_renderer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

// ── Model import: materials and textures (glTF import, steps 5 and 5b) ─────
// The mapping from a glTF material to a material, and the import end to end
// (D9): a .gltf on disk -> scanner -> texture and material sub-assets cooked
// from the model, texture .metas for URI images, and meshes whose submeshes
// name their materials. Nothing but .meta files is written into the tree.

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

    // Scan and cook everything the scan says needs it
    AssetScanResult ScanAndCook(const AssetScanner& scanner, AssetTable& table) {
        AssetScanResult result = scanner.Scan(table);
        for (const AssetChange& change : result.changes)
            if (change.needsCook) {
                CAPTURE(change.sourcePath);
                REQUIRE(scanner.Cook(change));
            }
        return result;
    }

    // The sub-asset with `key`; fails the test if there is none
    SubAssetEntry SubAsset(const ModelMetaData& model, const std::string& key) {
        const SubAssetEntry* entry = model.Find(key);
        CAPTURE(key);
        REQUIRE(entry != nullptr);
        return *entry;
    }

    std::string CookedPath(const ScratchTree& tree, const AssetID id, const AssetType type) {
        char path[1024];
        REQUIRE(MakeCookedPath(path, sizeof(path), tree.Cooked().c_str(), id, type));
        return path;
    }

    MaterialData CookedMaterial(const ScratchTree& tree, const AssetID id) {
        NoxMatFile    file{};
        std::ifstream in(CookedPath(tree, id, AssetType::Material), std::ios::binary);
        REQUIRE(in.read(reinterpret_cast<char*>(&file), sizeof(file)));
        CHECK(file.id == id);
        return MaterialFromCooked(file);
    }

    NoxTexHeader CookedTexture(const ScratchTree& tree, const AssetID id) {
        NoxTexHeader  header{};
        std::ifstream in(CookedPath(tree, id, AssetType::Texture), std::ios::binary);
        REQUIRE(in.read(reinterpret_cast<char*>(&header), sizeof(header)));
        CHECK(header.id == id);
        return header;
    }

    // Every file under the source tree, relative, sorted
    std::vector<std::string> FilesIn(const ScratchTree& tree) {
        std::vector<std::string> files;
        for (const auto& entry : fs::recursive_directory_iterator(tree.root / "src"))
            if (entry.is_regular_file()) files.push_back(fs::relative(entry.path(), tree.root / "src").generic_string());
        std::sort(files.begin(), files.end());
        return files;
    }

    std::string MetaPath(const fs::path& source) { return source.string() + ".meta"; }

    // "Steel" (URI base colour, embedded normal map "steel_n") and "Glow"
    // (emissive, no textures)
    std::string MixedImages() {
        return std::string("\"textures\":[{\"source\":0},{\"source\":1}],"
                           "\"images\":[{\"uri\":\"tex/albedo.png\"},"
                           "{\"name\":\"steel_n\",\"uri\":\"data:image/png;base64,") +
               kPng + "\"}]";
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

    TEST_CASE("Base colour and emissive are sRGB-encoded and the rest maps directly") {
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

TEST_SUITE("Model import - texture keys") {

    TEST_CASE("Only embedded PNG / JPEG images a material uses get a key: the name when unique, else the index") {
        ImportedScene scene;
        scene.images.resize(5);
        const std::vector<uint8_t> png = PngBytes();
        scene.images[0].name  = "albedo";
        scene.images[0].bytes = png; // embedded, named
        scene.images[1].name  = "same";
        scene.images[1].bytes = png;
        scene.images[2].name  = "same";
        scene.images[2].bytes = png; // name not unique: by index
        scene.images[3].uri   = "on_disk.png"; // a file next to the model: not a sub-asset
        scene.images[4].bytes = {1, 2, 3, 4};  // not PNG or JPEG
        scene.materials.resize(1);
        scene.materials[0].baseColorImage         = 0;
        scene.materials[0].normalImage            = 1;
        scene.materials[0].occlusionImage         = 2;
        scene.materials[0].metallicRoughnessImage = 3;
        scene.materials[0].emissiveImage          = 4;

        const std::vector<std::string> keys = ModelTextureKeys(scene);
        REQUIRE(keys.size() == 5);
        CHECK(keys[0] == "texture:albedo");
        CHECK(keys[1] == "texture#1");
        CHECK(keys[2] == "texture#2");
        CHECK(keys[3].empty());
        CHECK(keys[4].empty());

        scene.materials[0].baseColorImage = -1; // no material uses image 0 any more
        CHECK(ModelTextureKeys(scene)[0].empty());
    }
}

TEST_SUITE("Model import - end to end") {

    TEST_CASE("The first import lists textures and materials as sub-assets and writes no files but .metas") {
        ScratchTree tree("first_import");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, MixedImages(), {0, 1, -1}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);

        // Nothing next to the model: no _materials / _textures folders
        CHECK(FilesIn(tree) == std::vector<std::string>{"m.gltf", "m.gltf.meta", "tex/albedo.png",
                                                         "tex/albedo.png.meta"});

        // Mesh, the embedded normal map, two materials; in that order
        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        REQUIRE(model.subAssets.size() == 4);
        CHECK(model.subAssets[0].key == "mesh:Box");
        CHECK(model.subAssets[1].key == "texture:steel_n");
        CHECK(model.subAssets[1].type == AssetType::Texture);
        CHECK(model.subAssets[1].usage == TextureUsage::Normal); // from its slot
        CHECK(model.subAssets[2].key == "material:Steel");
        CHECK(model.subAssets[2].type == AssetType::Material);
        CHECK(model.subAssets[3].key == "material:Glow");
        for (const SubAssetEntry& entry : model.subAssets) CHECK(FindRecord(table, entry.id));

        // The URI texture is the asset next to the model, colour from its slot
        const AssetMeta albedo = MetaOf(tree.File("tex/albedo.png"));
        CHECK(albedo.usage == TextureUsage::Color);

        // The embedded texture is cooked from the model's bytes, as a normal map
        const NoxTexHeader normal = CookedTexture(tree, model.subAssets[1].id);
        CHECK(normal.width == 1);
        CHECK(normal.height == 1);
        CHECK((normal.flags & NOX_TEX_FLAG_NORMAL) != 0u);
        CHECK((normal.flags & NOX_TEX_FLAG_SRGB) == 0u);

        // The materials are cooked from the model, naming both kinds of texture
        const MaterialData steel = CookedMaterial(tree, model.subAssets[2].id);
        CHECK(steel.texture == albedo.id);
        CHECK(steel.normalTexture == model.subAssets[1].id);
        CHECK(steel.roughness == 0.25f);
        CHECK(CookedMaterial(tree, model.subAssets[3].id).emissiveIntensity == 1.f);

        // Each primitive's submesh names its material sub-asset; the third has none
        const std::vector<NoxSubmesh> submeshes = CookedSubmeshes(tree, model.subAssets[0].id);
        REQUIRE(submeshes.size() == 3);
        CHECK(submeshes[0].defaultMaterial == model.subAssets[2].id);
        CHECK(submeshes[1].defaultMaterial == model.subAssets[3].id);
        CHECK_FALSE(submeshes[2].defaultMaterial.IsValid());

        // The sub-assets' paths name the model, and a rescan changes nothing
        CHECK(FindRecord(table, model.subAssets[1].id)->sourcePath == "m.gltf|texture:steel_n");
        CHECK(scanner.Scan(table).changes.empty());
    }

    TEST_CASE("An unnamed embedded texture is labelled after its first material slot (E6)") {
        ScratchTree       tree("labels");
        const std::string images = std::string("\"textures\":[{\"source\":0}],"
                                               "\"images\":[{\"uri\":\"data:image/png;base64,") +
                                   kPng + "\"}]";
        WriteFile(tree.File("m.gltf"),
                  Gltf("\"materials\":[{\"name\":\"Steel\",\"normalTexture\":{\"index\":0}},"
                       "{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}}]",
                       images, {0, 1}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);

        const SubAssetEntry texture = SubAsset(ModelMeta(tree.File("m.gltf")), "texture#0");
        CHECK(texture.label == "Steel \xC2\xB7 normal");
        CHECK(FindRecord(table, texture.id)->label == texture.label); // the scanner's table carries it
        CHECK(SubAsset(ModelMeta(tree.File("m.gltf")), "material:Steel").label.empty());
    }

    TEST_CASE("A re-import keeps every UUID and the user's texture usage") {
        ScratchTree tree("reimport");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, MixedImages(), {0, 1}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const ModelMetaData before = ModelMeta(tree.File("m.gltf"));

        // The user makes the embedded normal map a data texture...
        REQUIRE(WriteModelMetaWithTextureSettings(MetaPath(tree.File("m.gltf")).c_str(), before.container,
                                                  "texture:steel_n", TextureUsage::Data, true));
        REQUIRE_FALSE(WriteModelMetaWithTextureSettings(MetaPath(tree.File("m.gltf")).c_str(), before.container,
                                                        "material:Steel", TextureUsage::Data, false));
        // ...and the model is re-exported with its primitives' materials swapped
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, MixedImages(), {1, 0}));
        MarkNewerThanMeta(tree.File("m.gltf"));
        ScanAndCook(scanner, table);

        const ModelMetaData after = ModelMeta(tree.File("m.gltf"));
        REQUIRE(after.subAssets.size() == before.subAssets.size());
        for (size_t i = 0; i < after.subAssets.size(); ++i) CHECK(after.subAssets[i].id == before.subAssets[i].id);
        CHECK(SubAsset(after, "texture:steel_n").usage == TextureUsage::Data);
        CHECK(SubAsset(after, "texture:steel_n").flipGreen);

        const NoxTexHeader normal = CookedTexture(tree, SubAsset(after, "texture:steel_n").id);
        CHECK((normal.flags & NOX_TEX_FLAG_NORMAL) == 0u);

        const std::vector<NoxSubmesh> submeshes = CookedSubmeshes(tree, SubAsset(after, "mesh:Box").id);
        CHECK(submeshes[0].defaultMaterial == SubAsset(after, "material:Glow").id);
        CHECK(submeshes[1].defaultMaterial == SubAsset(after, "material:Steel").id);
    }

    TEST_CASE("A remapped material replaces the embedded one, survives a re-import, and goes with its material") {
        ScratchTree tree("remap");
        WriteFile(tree.File("m.gltf"), Gltf("\"materials\":[{\"name\":\"A\"},{\"name\":\"B\"}]", "", {0, 1}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        ModelMetaData model = ModelMeta(tree.File("m.gltf"));

        // Extract Materials (step 6) writes a .noxmat and remaps to it
        const AssetID extracted = AssetID::Generate();
        REQUIRE(WriteModelMetaWithRemap(MetaPath(tree.File("m.gltf")).c_str(), model.container,
                                        {{"material:A", extracted}}));
        ScanAndCook(scanner, table); // the .meta changed: the mesh is re-cooked
        std::vector<NoxSubmesh> submeshes = CookedSubmeshes(tree, SubAsset(model, "mesh:Box").id);
        CHECK(submeshes[0].defaultMaterial == extracted);
        CHECK(submeshes[1].defaultMaterial == SubAsset(model, "material:B").id);

        // A re-export keeps the remap
        WriteFile(tree.File("m.gltf"), Gltf("\"materials\":[{\"name\":\"A\"},{\"name\":\"B\"}]", "", {1, 0}));
        MarkNewerThanMeta(tree.File("m.gltf"));
        ScanAndCook(scanner, table);
        submeshes = CookedSubmeshes(tree, SubAsset(model, "mesh:Box").id);
        CHECK(submeshes[1].defaultMaterial == extracted);

        // Material A leaves the file: its sub-asset and its remap entry go
        WriteFile(tree.File("m.gltf"), Gltf("\"materials\":[{\"name\":\"B\"}]", "", {0}));
        MarkNewerThanMeta(tree.File("m.gltf"));
        const AssetScanResult result = ScanAndCook(scanner, table);
        model = ModelMeta(tree.File("m.gltf"));
        CHECK(model.materialRemap.empty());
        CHECK(model.Find("material:A") == nullptr);
        bool removed = false;
        for (const AssetChange& change : result.changes)
            removed = removed || (change.kind == AssetChangeKind::Removed && change.sourcePath == "m.gltf|material:A");
        CHECK(removed);
    }

    TEST_CASE("Extract Materials writes .noxmat files, remaps to them, and Use embedded goes back (E4)") {
        ScratchTree tree("extract");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, MixedImages(), {0, 1}));
        const std::string own = WriteMaterialSource(MaterialData{});
        WriteFile(tree.File("mats/Steel.noxmat"), own); // a name that is taken

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const ModelMetaData before = ModelMeta(tree.File("m.gltf"));

        std::vector<ExtractedMaterial> extracted;
        std::string                    reason;
        REQUIRE(ExtractModelMaterials(tree.Src(), "m.gltf", "mats", {}, &extracted, &reason));
        REQUIRE(extracted.size() == 2);
        CHECK(extracted[0].key == "material:Steel");
        CHECK(extracted[0].path == "mats/Steel_2.noxmat"); // never over an existing file
        CHECK(extracted[1].path == "mats/Glow.noxmat");
        CHECK(ReadFile(tree.File("mats/Steel.noxmat")) == own);
        CHECK(MetaOf(tree.File("mats/Steel_2.noxmat")).id == extracted[0].id);

        // The file holds what the embedded material cooks to, textures included
        const MaterialData steel = ReadMaterial(tree.File("mats/Steel_2.noxmat"));
        CHECK(steel == CookedMaterial(tree, SubAsset(before, "material:Steel").id));
        CHECK(steel.normalTexture == SubAsset(before, "texture:steel_n").id);

        // The remap is in the .meta; the next scan finds the files and re-cooks the mesh
        CHECK(ModelMeta(tree.File("m.gltf")).materialRemap.size() == 2);
        ScanAndCook(scanner, table);
        CHECK(FindRecord(table, extracted[0].id));
        std::vector<NoxSubmesh> submeshes = CookedSubmeshes(tree, SubAsset(before, "mesh:Box").id);
        CHECK(submeshes[0].defaultMaterial == extracted[0].id);
        CHECK(submeshes[1].defaultMaterial == extracted[1].id);

        // Everything is extracted now; an unknown key is refused
        // (into another list: a call clears the one it is given)
        std::vector<ExtractedMaterial> none;
        CHECK_FALSE(ExtractModelMaterials(tree.Src(), "m.gltf", "mats", {}, &none, &reason));
        CHECK_FALSE(ExtractModelMaterials(tree.Src(), "m.gltf", "mats", {"material:Nope"}, &none, &reason));
        CHECK(none.empty());

        // Use embedded: the mesh goes back to the embedded material, the file stays
        REQUIRE(UseEmbeddedMaterial(tree.Src(), "m.gltf", "material:Steel", &reason));
        CHECK_FALSE(UseEmbeddedMaterial(tree.Src(), "m.gltf", "material:Steel", &reason));
        ScanAndCook(scanner, table);
        submeshes = CookedSubmeshes(tree, SubAsset(before, "mesh:Box").id);
        CHECK(submeshes[0].defaultMaterial == SubAsset(before, "material:Steel").id);
        CHECK(submeshes[1].defaultMaterial == extracted[1].id);
        CHECK(fs::exists(tree.File("mats/Steel_2.noxmat")));

        // Extracting one material again, by key, into the model's own folder
        REQUIRE(ExtractModelMaterials(tree.Src(), "m.gltf", "", {"material:Steel"}, &extracted, &reason));
        REQUIRE(extracted.size() == 1);
        CHECK(extracted[0].path == "Steel.noxmat");
    }

    TEST_CASE("importMaterials off: meshes only, without default materials") {
        ScratchTree tree("no_materials");
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, MixedImages(), {0}));
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());

        // Set the option before the first import
        AssetMeta container;
        container.id   = AssetID::Generate();
        container.type = AssetType::Model;
        ModelImportSettings settings;
        settings.importMaterials = false;
        REQUIRE(WriteModelMetaWithSettings(MetaPath(tree.File("m.gltf")).c_str(), container, settings));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);

        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        REQUIRE(model.subAssets.size() == 1);
        CHECK(model.subAssets[0].type == AssetType::Mesh);
        CHECK_FALSE(CookedSubmeshes(tree, model.subAssets[0].id)[0].defaultMaterial.IsValid());
    }

    TEST_CASE("Turning importMaterials off and on keeps every UUID and the remap (E5)") {
        ScratchTree tree("toggle");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, MixedImages(), {0}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const ModelMetaData before = ModelMeta(tree.File("m.gltf"));
        const AssetID       glow   = AssetID::Generate(); // an extracted material
        REQUIRE(WriteModelMetaWithRemap(MetaPath(tree.File("m.gltf")).c_str(), before.container,
                                        {{"material:Glow", glow}}));

        // What the watcher's RequestModelSettings does for a changed importMaterials
        auto setImportMaterials = [&](const bool on) {
            ModelMetaData data = ModelMeta(tree.File("m.gltf"));
            data.settings.importMaterials = on;
            data.importVersion            = 0; // re-import on the next scan
            REQUIRE(WriteModelMeta(MetaPath(tree.File("m.gltf")).c_str(), data));
            ScanAndCook(scanner, table);
        };

        setImportMaterials(false);
        ModelMetaData off = ModelMeta(tree.File("m.gltf"));
        CHECK(off.importVersion == kModelImportVersion);
        REQUIRE(off.subAssets.size() == before.subAssets.size()); // still listed...
        for (size_t i = 0; i < off.subAssets.size(); ++i) CHECK(off.subAssets[i].id == before.subAssets[i].id);
        CHECK(off.materialRemap.size() == 1);
        CHECK_FALSE(CookedSubmeshes(tree, SubAsset(off, "mesh:Box").id)[0].defaultMaterial.IsValid()); // ...unused

        setImportMaterials(true);
        const ModelMetaData on = ModelMeta(tree.File("m.gltf"));
        for (size_t i = 0; i < on.subAssets.size(); ++i) CHECK(on.subAssets[i].id == before.subAssets[i].id);
        CHECK(CookedSubmeshes(tree, SubAsset(on, "mesh:Box").id)[0].defaultMaterial == SubAsset(on, "material:Steel").id);
    }

    TEST_CASE("An embedded image that isn't PNG or JPEG is skipped with a warning") {
        ScratchTree tree("ktx2");
        WriteFile(tree.File("m.gltf"),
                  Gltf("\"materials\":[{\"name\":\"M\",\"normalTexture\":{\"index\":0}}]",
                       "\"textures\":[{\"source\":0}],"
                       "\"images\":[{\"uri\":\"data:image/ktx2;base64,AAECAw==\"}]",
                       {0}));

        AssetScanner          scanner(tree.Src(), tree.Cooked());
        AssetTable            table;
        const AssetScanResult result = ScanAndCook(scanner, table);

        CHECK(HasWarning(result, "not PNG or JPEG"));
        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        REQUIRE(model.subAssets.size() == 2); // the mesh and the material
        CHECK_FALSE(CookedMaterial(tree, SubAsset(model, "material:M").id).normalTexture.IsValid());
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
        const AssetScanResult result = ScanAndCook(scanner, table);

        CHECK(HasWarning(result, "outside the asset folder"));
        CHECK(HasWarning(result, "not found"));
        const MaterialData material = CookedMaterial(tree, SubAsset(ModelMeta(tree.File("m.gltf")), "material:M").id);
        CHECK_FALSE(material.texture.IsValid());
        CHECK_FALSE(material.normalTexture.IsValid());
    }

    TEST_CASE("The step-5 materials list is ignored and dropped on the next write") {
        ScratchTree tree("old_list");
        WriteFile(tree.File("m.gltf"), Gltf("\"materials\":[{\"name\":\"A\"}]", "", {0}));
        WriteFile(tree.File("m.gltf.meta"),
                  "{\"uuid\":\"5b1c2d3e-4f50-4617-8899-aabbccddeeff\",\"type\":\"model\","
                  "\"materials\":[{\"key\":\"material:A\",\"uuid\":\"11111111-2222-4333-8444-555555555555\"}],"
                  "\"metaVersion\":1}");

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);

        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        CHECK(model.materialRemap.empty());
        CHECK(model.Find("material:A") != nullptr);
        CHECK(ReadFile(tree.File("m.gltf.meta")).find("\"materials\"") == std::string::npos);
    }

    TEST_CASE("A model imported by an older import is re-imported once, keeping its UUIDs") {
        ScratchTree tree("old_import");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, MixedImages(), {0}));

        // What steps 2-5 wrote: the mesh only, no "importVersion"
        const AssetID mesh = AssetID::Generate();
        char          meshText[AssetID::kStringSize];
        mesh.ToString(meshText, sizeof(meshText));
        WriteFile(tree.File("m.gltf.meta"),
                  std::string("{\"uuid\":\"5b1c2d3e-4f50-4617-8899-aabbccddeeff\",\"type\":\"model\","
                              "\"subAssets\":[{\"key\":\"mesh:Box\",\"uuid\":\"") +
                      meshText + "\",\"type\":\"mesh\"}],\"metaVersion\":1}");
        // The .meta is newer than the file: only the version says "re-import"
        fs::last_write_time(tree.File("m.gltf.meta"), fs::last_write_time(tree.File("m.gltf")) + std::chrono::seconds(2));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);

        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        CHECK(model.importVersion == kModelImportVersion);
        REQUIRE(model.subAssets.size() == 4);
        CHECK(SubAsset(model, "mesh:Box").id == mesh); // kept
        CHECK(SubAsset(model, "material:Steel").type == AssetType::Material);

        // Once: the next scan leaves it alone
        CHECK(scanner.Scan(table).changes.empty());
    }

    TEST_CASE("CookAll imports a model on its first cook and cooks every sub-asset") {
        ScratchTree tree("cook_all");
        WriteBytes(tree.File("tex/albedo.png"), PngBytes());
        WriteFile(tree.File("m.gltf"), Gltf(kTwoMaterials, MixedImages(), {0}));

        CookAllResult result;
        CookAll(tree.Src().c_str(), tree.Cooked().c_str(), &result);

        const ModelMetaData model = ModelMeta(tree.File("m.gltf"));
        REQUIRE(model.subAssets.size() == 4);
        for (const SubAssetEntry& entry : model.subAssets) CHECK(fs::exists(CookedPath(tree, entry.id, entry.type)));
        CHECK(CookedSubmeshes(tree, model.subAssets[0].id)[0].defaultMaterial == SubAsset(model, "material:Steel").id);
        CHECK(FilesIn(tree) == std::vector<std::string>{"m.gltf", "m.gltf.meta", "tex/albedo.png",
                                                         "tex/albedo.png.meta"});
    }
}