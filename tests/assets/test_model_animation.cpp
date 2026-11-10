#include <doctest/doctest.h>
#include "anim_cook.hpp"
#include "asset_meta.hpp"
#include "gltf_parser.hpp"
#include "model_anim.hpp"
#include "model_cook.hpp"
#include "model_meta.hpp"
#include "nox_anim.hpp"
#include "nox_mesh.hpp"
#include "nox_skel.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── A model's skeletons and clips as sub-assets (Skeletal animation, step 1) ─
// The asset side: type names, cooked paths, the model .meta, the import's
// sub-asset keys, and a whole model cooked from a .gltf on disk into
// .noxmesh + .noxskel + .noxanim.

namespace fs = std::filesystem;

namespace {

    // ── A skinned, animated glTF, written to disk ──────────────────────────
    // One triangle skinned to Hip -> Spine; "Walk" turns the Spine; "Door"
    // moves the mesh node only (no joints: not imported).

    std::string Base64(const std::vector<uint8_t>& bytes) {
        static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        size_t      i = 0;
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

    struct Builder {
        std::vector<uint8_t> bin;
        std::string          views, accessors;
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

    std::string SkinnedGltf() {
        constexpr int kFloat = 5126, kUShort = 5123, kUByte = 5121;
        const float    positions[] = {0.f, 1.f, 0.f, 1.f, 1.f, 0.f, 0.f, 2.f, 0.f};
        const float    normals[]   = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
        const uint8_t  joints[]    = {0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
        const float    weights[]   = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f};
        const uint16_t indices[]   = {0, 1, 2};
        float ibm[32] = {};
        for (int m = 0; m < 2; ++m)
            for (int d = 0; d < 4; ++d) ibm[m * 16 + d * 5] = 1.f;
        ibm[13]      = -1.f;   // Hip at y = 1
        ibm[16 + 13] = -1.5f;  // Spine at y = 1.5
        const float times[]   = {0.f, 1.f};
        const float turn[]    = {0.f, 0.f, 0.f, 1.f, 0.f, 0.70710678f, 0.f, 0.70710678f};
        const float slide[]   = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f};

        Builder b;
        const int pos = b.Add(positions, sizeof(positions), "VEC3", kFloat, 3);
        const int nrm = b.Add(normals, sizeof(normals), "VEC3", kFloat, 3);
        const int jnt = b.Add(joints, sizeof(joints), "VEC4", kUByte, 3);
        const int wgt = b.Add(weights, sizeof(weights), "VEC4", kFloat, 3);
        const int idx = b.Add(indices, sizeof(indices), "SCALAR", kUShort, 3);
        const int inv = b.Add(ibm, sizeof(ibm), "MAT4", kFloat, 2);
        const int tim = b.Add(times, sizeof(times), "SCALAR", kFloat, 2);
        const int rot = b.Add(turn, sizeof(turn), "VEC4", kFloat, 2);
        const int sld = b.Add(slide, sizeof(slide), "VEC3", kFloat, 2);
        auto n = [](const int v) { return std::to_string(v); };

        return "{\"asset\":{\"version\":\"2.0\"}," + b.BufferJson() +
               ",\"meshes\":[{\"name\":\"Body\",\"primitives\":[{\"attributes\":{\"POSITION\":" + n(pos) +
               ",\"NORMAL\":" + n(nrm) + ",\"JOINTS_0\":" + n(jnt) + ",\"WEIGHTS_0\":" + n(wgt) +
               "},\"indices\":" + n(idx) + "}]}],"
               "\"nodes\":[{\"name\":\"Body\",\"mesh\":0,\"skin\":0},"
               "{\"name\":\"Hip\",\"translation\":[0,1,0],\"children\":[2]},"
               "{\"name\":\"Spine\",\"translation\":[0,0.5,0]}],"
               "\"scenes\":[{\"nodes\":[0,1]}],\"scene\":0,"
               "\"skins\":[{\"name\":\"Rig\",\"joints\":[1,2],\"inverseBindMatrices\":" + n(inv) + "}],"
               "\"animations\":["
               "{\"name\":\"Walk\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"rotation\"}}],"
               "\"samplers\":[{\"input\":" + n(tim) + ",\"output\":" + n(rot) + "}]},"
               "{\"name\":\"Door\",\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}}],"
               "\"samplers\":[{\"input\":" + n(tim) + ",\"output\":" + n(sld) + "}]}]}";
    }

    struct Scratch {
        fs::path root;
        explicit Scratch(const char* name) {
            root = fs::temp_directory_path() / "nox_model_animation_tests" / name;
            std::error_code error;
            fs::remove_all(root, error);
            fs::create_directories(root / "cooked", error);
        }
        ~Scratch() {
            std::error_code error;
            fs::remove_all(root, error);
        }
        Scratch(const Scratch&)            = delete;
        Scratch& operator=(const Scratch&) = delete;

        std::string Model() const {
            const fs::path path = root / "rig.gltf";
            FILE*          f    = nullptr;
            if (fopen_s(&f, path.string().c_str(), "wb") == 0 && f) {
                const std::string json = SkinnedGltf();
                fwrite(json.data(), 1, json.size(), f);
                fclose(f);
            }
            return path.string();
        }
        std::string Cooked() const { return (root / "cooked").string(); }
    };

    template <typename Header>
    bool ReadHeader(const std::string& path, Header* header) {
        FILE* f = nullptr;
        if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
        const bool ok = fread(header, sizeof(Header), 1, f) == 1;
        fclose(f);
        return ok;
    }

    std::string CookedPath(const std::string& dir, const SubAssetEntry& entry) {
        char path[1024];
        return MakeCookedPath(path, sizeof(path), dir.c_str(), entry.id, entry.type) ? path : "";
    }

    const SubAssetEntry* FindOfType(const ModelMetaData& data, const AssetType type) {
        for (const SubAssetEntry& entry : data.subAssets)
            if (entry.type == type) return &entry;
        return nullptr;
    }
}

TEST_SUITE("Model animation - asset types") {

    TEST_CASE("Skeleton and AnimationClip have .meta names and cooked extensions") {
        CHECK(std::strcmp(AssetTypeName(AssetType::Skeleton), "skeleton") == 0);
        CHECK(std::strcmp(AssetTypeName(AssetType::AnimationClip), "animation") == 0);
        AssetType type = AssetType::Mesh;
        REQUIRE(AssetTypeFromName("skeleton", &type));
        CHECK(type == AssetType::Skeleton);
        REQUIRE(AssetTypeFromName("animation", &type));
        CHECK(type == AssetType::AnimationClip);

        char path[256];
        const AssetID id{0x1234, 0x5678};
        REQUIRE(MakeCookedPath(path, sizeof(path), "cooked", id, AssetType::Skeleton));
        CHECK(std::string(path).ends_with(".noxskel"));
        REQUIRE(MakeCookedPath(path, sizeof(path), "cooked", id, AssetType::AnimationClip));
        CHECK(std::string(path).ends_with(".noxanim"));
    }

    TEST_CASE("Skeletons and clips are sub-assets only: never a .meta of their own") {
        Scratch scratch("own_meta");
        AssetMeta meta;
        meta.id   = AssetID::Generate();
        meta.type = AssetType::Skeleton;
        CHECK_FALSE(WriteMeta((scratch.root / "x.meta").string().c_str(), meta));
        meta.type = AssetType::AnimationClip;
        CHECK_FALSE(WriteMeta((scratch.root / "x.meta").string().c_str(), meta));
    }

    TEST_CASE("A model .meta lists skeleton and animation sub-assets and reads them back") {
        Scratch       scratch("meta_round_trip");
        ModelMetaData data;
        data.container.id   = AssetID::Generate();
        data.container.type = AssetType::Model;
        data.hasSubAssets   = true;
        data.importVersion  = kModelImportVersion;
        data.subAssets      = {{"skeleton:Rig", AssetID::Generate(), AssetType::Skeleton},
                               {"anim:Walk", AssetID::Generate(), AssetType::AnimationClip}};
        const std::string path = (scratch.root / "rig.gltf.meta").string();
        REQUIRE(WriteModelMeta(path.c_str(), data));

        ModelMetaData read;
        REQUIRE(ReadModelMeta(path.c_str(), &read) == SubAssetReadResult::Ok);
        REQUIRE(read.subAssets.size() == 2);
        CHECK(read.subAssets[0] == data.subAssets[0]);
        CHECK(read.subAssets[1] == data.subAssets[1]);
    }
}

TEST_SUITE("Model animation - import") {

    TEST_CASE("Skeleton and clip keys come from the file; a clip without joints is left out") {
        ImportedScene scene;
        std::string   error;
        const std::string json = SkinnedGltf();
        REQUIRE(ParseGltfMemory(json.data(), json.size(), nullptr, &scene, &error));

        std::vector<std::string> warnings;
        const std::vector<std::string> skeletons = ModelSkeletonKeys(scene, &warnings);
        const std::vector<std::string> clips     = ModelClipKeys(scene, &warnings);
        REQUIRE(skeletons.size() == 1);
        CHECK(skeletons[0] == "skeleton:Rig");
        REQUIRE(clips.size() == 1);
        CHECK(clips[0] == "anim:Walk");
        bool doorWarned = false;
        for (const std::string& w : warnings) doorWarned = doorWarned || w.find("'Door'") != std::string::npos;
        CHECK(doorWarned);
    }

    TEST_CASE("A re-import keeps every skeleton's and clip's UUID") {
        ImportedScene scene;
        const std::string json = SkinnedGltf();
        REQUIRE(ParseGltfMemory(json.data(), json.size(), nullptr, &scene));

        std::vector<std::string>         warnings;
        const std::vector<SubAssetEntry> first  = ImportModelAnimation(scene, {}, &warnings);
        const std::vector<SubAssetEntry> second = ImportModelAnimation(scene, first, &warnings);
        REQUIRE(first.size() == 2);
        CHECK(first[0].type == AssetType::Skeleton);
        CHECK(first[1].type == AssetType::AnimationClip);
        CHECK(second == first);
    }

    TEST_CASE("A skin with too many joints is not imported, and neither are its clips") {
        ImportedScene scene;
        const std::string json = SkinnedGltf();
        REQUIRE(ParseGltfMemory(json.data(), json.size(), nullptr, &scene));
        scene.skins[0].joints.resize(NOX_SKEL_MAX_JOINTS + 1);

        std::vector<std::string> warnings;
        CHECK(ModelSkeletonKeys(scene, &warnings).empty());
        CHECK(ModelClipKeys(scene).empty());
        CHECK_FALSE(warnings.empty());
    }
}

TEST_SUITE("Model animation - cook") {

    TEST_CASE("Cooking a skinned model writes its mesh, skeleton and clip") {
        Scratch           scratch("cook");
        const std::string source = scratch.Model();
        AssetMeta         container;
        container.id   = AssetID::Generate();
        container.type = AssetType::Model;

        CookModelResult result;
        REQUIRE(CookModel(source.c_str(), container, scratch.Cooked().c_str(), &result));
        CHECK(result.failed == 0);
        CHECK(result.cooked == 3); // mesh, skeleton, clip (no materials in the file)

        ModelMetaData data;
        REQUIRE(ReadModelMeta((source + ".meta").c_str(), &data) == SubAssetReadResult::Ok);
        CHECK(data.importVersion == kModelImportVersion);
        const SubAssetEntry* mesh     = FindOfType(data, AssetType::Mesh);
        const SubAssetEntry* skeleton = FindOfType(data, AssetType::Skeleton);
        const SubAssetEntry* clip     = FindOfType(data, AssetType::AnimationClip);
        REQUIRE(mesh);
        REQUIRE(skeleton);
        REQUIRE(clip);
        CHECK(skeleton->key == "skeleton:Rig");
        CHECK(clip->key == "anim:Walk");

        NoxMeshHeader meshHeader{};
        REQUIRE(ReadHeader(CookedPath(scratch.Cooked(), *mesh), &meshHeader));
        CHECK(meshHeader.magic == NOX_MESH_MAGIC);

        NoxSkelHeader skelHeader{};
        REQUIRE(ReadHeader(CookedPath(scratch.Cooked(), *skeleton), &skelHeader));
        CHECK(skelHeader.magic == NOX_SKEL_MAGIC);
        CHECK(skelHeader.id == skeleton->id);
        CHECK(skelHeader.jointCount == 2);

        NoxAnimHeader animHeader{};
        REQUIRE(ReadHeader(CookedPath(scratch.Cooked(), *clip), &animHeader));
        CHECK(animHeader.magic == NOX_ANIM_MAGIC);
        CHECK(animHeader.id == clip->id);
        CHECK(animHeader.skeleton == skeleton->id); // the clip names its skeleton's UUID
        CHECK(animHeader.jointCount == 2);
        CHECK(animHeader.frameCount == 31);
        CHECK(animHeader.boundsMax[1] > animHeader.boundsMin[1]); // the triangle's bounds, not zero
    }

    TEST_CASE("The import scale reaches the skeleton like the mesh") {
        Scratch           scratch("scale");
        const std::string source = scratch.Model();
        AssetMeta         container;
        container.id   = AssetID::Generate();
        container.type = AssetType::Model;
        REQUIRE(CookModel(source.c_str(), container, scratch.Cooked().c_str()));

        ModelMetaData data;
        REQUIRE(ReadModelMeta((source + ".meta").c_str(), &data) == SubAssetReadResult::Ok);
        data.settings.scale = 0.5f;
        REQUIRE(WriteModelMeta((source + ".meta").c_str(), data));
        const SubAssetEntry* skeleton = FindOfType(data, AssetType::Skeleton);
        REQUIRE(skeleton);
        const std::string dst = CookedPath(scratch.Cooked(), *skeleton);
        REQUIRE(CookModelSubAsset(source.c_str(), skeleton->key, skeleton->id, dst.c_str()));

        FILE* f = nullptr;
        REQUIRE(fopen_s(&f, dst.c_str(), "rb") == 0);
        NoxSkelHeader header{};
        NoxJoint      hip{};
        const bool    ok = fread(&header, sizeof(header), 1, f) == 1 && fread(&hip, sizeof(hip), 1, f) == 1;
        fclose(f);
        REQUIRE(ok);
        CHECK(std::string(hip.name) == "Hip");
        CHECK(hip.translation[1] == doctest::Approx(0.5f)); // y = 1, scaled by 0.5
        CHECK(hip.scale[0] == doctest::Approx(0.5f));
    }
}