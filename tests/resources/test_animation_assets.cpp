#include <doctest/doctest.h>
#include "support/stub_renderer.hpp"
#include "anim_cook.hpp"
#include "anim_math.hpp"
#include "animation_assets.hpp"
#include "mesh_loader.hpp"
#include "mesh_registry.hpp"
#include "mesh_tangents.hpp"
#include "model_cook.hpp"
#include "nox_mesh.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── Skinned meshes, skeletons and clips at runtime (Skeletal animation, step 1)
// .noxmesh v6 (skin stream, v5 still read), the skin through the cook's
// tangent split, and the skeleton / clip loaders and registries.

namespace fs = std::filesystem;

namespace {

    struct Scratch {
        fs::path root;
        explicit Scratch(const char* name) {
            root = fs::temp_directory_path() / "nox_animation_assets_tests" / name;
            std::error_code error;
            fs::remove_all(root, error);
            fs::create_directories(root, error);
        }
        ~Scratch() {
            std::error_code error;
            fs::remove_all(root, error);
        }
        Scratch(const Scratch&)            = delete;
        Scratch& operator=(const Scratch&) = delete;

        [[nodiscard]] std::string Path(const char* name) const { return (root / name).string(); }
        [[nodiscard]] std::string Cooked(const AssetID id, const AssetType type) const {
            char path[1024];
            REQUIRE(MakeCookedPath(path, sizeof(path), root.string().c_str(), id, type));
            return path;
        }
    };

    vec4 AxisAngle(const vec3& axis, const float degrees) {
        const float half = degrees * Math::TO_RAD * 0.5f;
        return {axis.x * sinf(half), axis.y * sinf(half), axis.z * sinf(half), cosf(half)};
    }

    // Hip at y = 1 with a Spine 0.5 above it; inverse bind = inverse world
    ImportedSkin TwoJoints() {
        ImportedSkin skin;
        skin.key = "skeleton:Rig";
        skin.joints.resize(2);
        skin.joints[0].name        = "Hip";
        skin.joints[0].node        = 1;
        skin.joints[0].translation = {0.f, 1.f, 0.f};
        skin.joints[1].name        = "Spine";
        skin.joints[1].node        = 2;
        skin.joints[1].parent      = 0;
        skin.joints[1].translation = {0.f, 0.5f, 0.f};
        skin.joints[0].inverseBind = Math::Translate({0.f, -1.f, 0.f});
        skin.joints[1].inverseBind = Math::Translate({0.f, -1.5f, 0.f});
        return skin;
    }

    ClipData SpineTurn() {
        const vec4        end = AxisAngle({0.f, 1.f, 0.f}, 90.f);
        ImportedAnimation a;
        a.key = "anim:Turn";
        ImportedChannel ch;
        ch.node   = 2;
        ch.path   = ImportedChannelPath::Rotation;
        ch.times  = {0.f, 1.f};
        ch.values = {0.f, 0.f, 0.f, 1.f, end.x, end.y, end.z, end.w};
        a.channels.push_back(ch);
        a.end = 1.f;
        ClipData clip;
        REQUIRE(ResampleClip(a, TwoJoints(), 1.f, &clip));
        return clip;
    }

    // A quad (two triangles) skinned half to each joint; vertex 2 is split by
    // a UV seam so MikkTSpace has something to split if it wants to
    ImportedMesh SkinnedQuad() {
        ImportedMesh mesh;
        mesh.key  = "mesh:Quad";
        mesh.skin = 0;
        ImportedPrimitive p;
        const float positions[4][3] = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 1.f, 0.f}, {0.f, 1.f, 0.f}};
        const float uvs[4][2]       = {{0.f, 1.f}, {1.f, 1.f}, {1.f, 0.f}, {0.f, 0.f}};
        p.vertices.assign(4, Vertex{});
        p.skin.assign(4, ImportedSkinWeights{});
        for (int v = 0; v < 4; ++v) {
            for (int c = 0; c < 3; ++c) p.vertices[v].position[c] = positions[v][c];
            p.vertices[v].normal[2] = 1.f;
            p.vertices[v].uv[0]     = uvs[v][0];
            p.vertices[v].uv[1]     = uvs[v][1];
            // Bottom vertices on the Hip, top ones on the Spine
            p.skin[v].joints[0]  = v < 2 ? 0 : 1;
            p.skin[v].weights[0] = 1.f;
        }
        p.skin[1] = {{0, 1, 0, 0}, {0.25f, 0.75f, 0.f, 0.f}}; // one blended vertex
        p.indices = {0, 1, 2, 0, 2, 3};
        mesh.primitives.push_back(std::move(p));
        return mesh;
    }
}

TEST_SUITE("Skinned meshes") {

    TEST_CASE("Quantised weights add up to exactly 255, the rounding going to the largest") {
        const NoxSkinVertex thirds = QuantizeSkinWeights({{0, 1, 2, 0}, {1.f / 3, 1.f / 3, 1.f / 3, 0.f}});
        CHECK(thirds.weights[0] + thirds.weights[1] + thirds.weights[2] + thirds.weights[3] == 255);
        CHECK(thirds.joints[2] == 2);
        CHECK(thirds.weights[3] == 0);

        const NoxSkinVertex none = QuantizeSkinWeights({{5, 6, 7, 8}, {0.f, 0.f, 0.f, 0.f}});
        CHECK(none.weights[0] == 255);
        CHECK(IsValidSkinStream(&none, 1));

        const NoxSkinVertex tiny = QuantizeSkinWeights({{3, 4, 0, 0}, {0.999f, 0.001f, 0.f, 0.f}});
        CHECK(tiny.weights[0] == 255);
        CHECK(tiny.weights[1] == 0);
        CHECK(tiny.joints[1] == 0); // an unused slot is joint 0
    }

    TEST_CASE("Tangent generation can report where every vertex came from") {
        const ImportedMesh       quad = SkinnedQuad();
        const ImportedPrimitive& p    = quad.primitives[0];
        std::vector<Vertex>      vertices;
        std::vector<uint32_t>    indices, source;
        REQUIRE(MeshTangents::Generate(p.vertices.data(), 4, p.indices.data(), 6, vertices, indices, &source));
        REQUIRE(source.size() == vertices.size());
        for (size_t v = 0; v < vertices.size(); ++v) {
            REQUIRE(source[v] < 4);
            CHECK(vertices[v].position[0] == p.vertices[source[v]].position[0]);
            CHECK(vertices[v].position[1] == p.vertices[source[v]].position[1]);
        }
    }

    TEST_CASE("A skinned mesh's weights follow their vertices through the cook") {
        ModelMeshData data;
        REQUIRE(BuildModelMesh(SkinnedQuad(), ModelImportSettings{}, &data));
        REQUIRE(data.skin.size() == data.vertices.size());
        CHECK(IsValidSkinStream(data.skin.data(), static_cast<uint32_t>(data.skin.size()), 2));
        for (size_t v = 0; v < data.vertices.size(); ++v) {
            const float x = data.vertices[v].position[0], y = data.vertices[v].position[1];
            CAPTURE(v);
            if (x == 1.f && y == 0.f) { // the blended vertex
                CHECK(data.skin[v].joints[1] == 1);
                CHECK(data.skin[v].weights[1] > data.skin[v].weights[0]);
            } else {
                CHECK(data.skin[v].joints[0] == (y > 0.5f ? 1 : 0));
                CHECK(data.skin[v].weights[0] == 255);
            }
        }
    }

    TEST_CASE("A static mesh has no skin stream") {
        ImportedMesh mesh = SkinnedQuad();
        mesh.skin = -1;
        mesh.primitives[0].skin.clear();
        ModelMeshData data;
        REQUIRE(BuildModelMesh(mesh, ModelImportSettings{}, &data));
        CHECK(data.skin.empty());
    }

    TEST_CASE("A v6 skinned mesh round-trips: skeleton and stream") {
        Scratch       scratch("skinned_round_trip");
        ModelMeshData data;
        REQUIRE(BuildModelMesh(SkinnedQuad(), ModelImportSettings{}, &data));
        const AssetID     id = AssetID::Generate(), skeleton = AssetID::Generate();
        const std::string path = scratch.Path("quad.noxmesh");
        REQUIRE(WriteNoxMesh(path.c_str(), id, data.vertices, data.indices, data.submeshes, data.skin, skeleton));

        RecordingRenderer r;
        MeshSkinInfo      skin;
        REQUIRE(MeshLoader::Load(path.c_str(), &r, id, nullptr, &skin) != INVALID_MESH);
        CHECK(skin.IsSkinned());
        CHECK(skin.skeleton == skeleton);
        REQUIRE(skin.vertices.size() == data.skin.size());
        CHECK(std::memcmp(skin.vertices.data(), data.skin.data(), data.skin.size() * sizeof(NoxSkinVertex)) == 0);
    }

    TEST_CASE("WriteNoxMesh refuses a skeleton without a stream, the reverse, and bad weights") {
        Scratch       scratch("refused");
        ModelMeshData data;
        REQUIRE(BuildModelMesh(SkinnedQuad(), ModelImportSettings{}, &data));
        const std::string path = scratch.Path("bad.noxmesh");
        const AssetID     id   = AssetID::Generate();
        CHECK_FALSE(WriteNoxMesh(path.c_str(), id, data.vertices, data.indices, data.submeshes, {}, AssetID::Generate()));
        CHECK_FALSE(WriteNoxMesh(path.c_str(), id, data.vertices, data.indices, data.submeshes, data.skin, INVALID_ASSET));
        std::vector<NoxSkinVertex> bad = data.skin;
        bad[0].weights[0] = 7;
        CHECK_FALSE(WriteNoxMesh(path.c_str(), id, data.vertices, data.indices, data.submeshes, bad, AssetID::Generate()));
    }

    TEST_CASE("The loader rejects a skinned flag without a skeleton and unknown flags") {
        Scratch scratch("flags");
        Vertex  vertices[3] = {};
        const uint32_t indices[3] = {0, 1, 2};
        auto write = [&](const char* name, const uint32_t flags, const AssetID skeleton, const bool stream) {
            NoxMeshHeader header{};
            header.magic       = NOX_MESH_MAGIC;
            header.version     = NOX_MESH_VERSION;
            header.vertexCount = 3;
            header.indexCount  = 3;
            header.flags       = flags;
            header.skeleton    = skeleton;
            NoxSkinVertex skin[3] = {{{0, 0, 0, 0}, {255, 0, 0, 0}}, {{0, 0, 0, 0}, {255, 0, 0, 0}},
                                     {{0, 0, 0, 0}, {255, 0, 0, 0}}};
            const std::string path = scratch.Path(name);
            FILE*             f    = nullptr;
            REQUIRE(fopen_s(&f, path.c_str(), "wb") == 0);
            if (!f) return path;
            fwrite(&header, sizeof(header), 1, f);
            fwrite(vertices, sizeof(Vertex), 3, f);
            fwrite(indices, sizeof(uint32_t), 3, f);
            if (stream) fwrite(skin, sizeof(NoxSkinVertex), 3, f);
            fclose(f);
            return path;
        };
        RecordingRenderer r;
        CHECK(MeshLoader::Load(write("ok.noxmesh", NOX_MESH_FLAG_SKINNED, AssetID::Generate(), true).c_str(), &r) != INVALID_MESH);
        CHECK(MeshLoader::Load(write("noskel.noxmesh", NOX_MESH_FLAG_SKINNED, INVALID_ASSET, true).c_str(), &r) == INVALID_MESH);
        CHECK(MeshLoader::Load(write("noflag.noxmesh", 0, AssetID::Generate(), false).c_str(), &r) == INVALID_MESH);
        CHECK(MeshLoader::Load(write("unknown.noxmesh", 1u << 5, INVALID_ASSET, false).c_str(), &r) == INVALID_MESH);
        CHECK(MeshLoader::Load(write("nostream.noxmesh", NOX_MESH_FLAG_SKINNED, AssetID::Generate(), false).c_str(), &r) == INVALID_MESH);
    }

    TEST_CASE("A v5 .noxmesh still loads, as a static mesh") {
        Scratch         scratch("v5");
        NoxMeshHeaderV5 header{};
        header.magic       = NOX_MESH_MAGIC;
        header.version     = 5;
        header.vertexCount = 3;
        header.indexCount  = 3;
        header.id          = AssetID::Generate();
        Vertex         vertices[3] = {};
        vertices[1].position[0]    = 1.f;
        const uint32_t indices[3]  = {0, 1, 2};
        const std::string path     = scratch.Path("old.noxmesh");
        FILE* f = nullptr;
        REQUIRE(fopen_s(&f, path.c_str(), "wb") == 0);
        if (!f) return;
        fwrite(&header, sizeof(header), 1, f);
        fwrite(vertices, sizeof(Vertex), 3, f);
        fwrite(indices, sizeof(uint32_t), 3, f);
        fclose(f);

        RecordingRenderer       r;
        std::vector<NoxSubmesh> table;
        MeshSkinInfo            skin;
        REQUIRE(MeshLoader::Load(path.c_str(), &r, header.id, &table, &skin) != INVALID_MESH);
        CHECK(r.lastVertexCount == 3);
        CHECK(table.size() == 1);
        CHECK_FALSE(skin.IsSkinned());
    }

    TEST_CASE("MeshRegistry knows a skinned mesh's skeleton") {
        Scratch       scratch("registry");
        ModelMeshData data;
        REQUIRE(BuildModelMesh(SkinnedQuad(), ModelImportSettings{}, &data));
        const AssetID skinnedId = AssetID::Generate(), staticId = AssetID::Generate(), skeleton = AssetID::Generate();
        REQUIRE(WriteNoxMesh(scratch.Cooked(skinnedId, AssetType::Mesh).c_str(), skinnedId, data.vertices,
                             data.indices, data.submeshes, data.skin, skeleton));
        REQUIRE(WriteNoxMesh(scratch.Cooked(staticId, AssetType::Mesh).c_str(), staticId, data.vertices, data.indices,
                             data.submeshes));

        RecordingRenderer r;
        MeshRegistry      meshes;
        meshes.Init(scratch.root.string().c_str());
        REQUIRE(meshes.Load(skinnedId, &r) != INVALID_MESH);
        REQUIRE(meshes.Load(staticId, &r) != INVALID_MESH);
        CHECK(meshes.GetSkeleton(skinnedId) == skeleton);
        CHECK_FALSE(meshes.GetSkeleton(staticId).IsValid());
        meshes.Unload(skinnedId, &r);
        CHECK_FALSE(meshes.GetSkeleton(skinnedId).IsValid());
        meshes.Shutdown(&r);
    }
}

TEST_SUITE("Skeleton and clip loading") {

    TEST_CASE("A cooked skeleton and clip load back exactly") {
        Scratch      scratch("load");
        SkeletonData skeleton;
        REQUIRE(BuildSkeleton(TwoJoints(), 1.f, &skeleton));
        const ClipData clip = SpineTurn();
        const AssetID  skelId = AssetID::Generate(), clipId = AssetID::Generate();
        NoxAnimNotify  hit{};
        hit.time     = 0.5f;
        hit.nameHash = NoxNotifyHash("Hit");
        std::memcpy(hit.name, "Hit", 4);
        REQUIRE(WriteNoxSkel(scratch.Path("rig.noxskel").c_str(), skelId, skeleton));
        REQUIRE(WriteNoxAnim(scratch.Path("turn.noxanim").c_str(), clipId, skelId, clip, {hit}));

        SkeletonAsset loadedSkeleton;
        REQUIRE(AnimationLoader::LoadSkeleton(scratch.Path("rig.noxskel").c_str(), skelId, &loadedSkeleton));
        CHECK(loadedSkeleton.id == skelId);
        REQUIRE(loadedSkeleton.joints.size() == 2);
        CHECK(std::string(loadedSkeleton.joints[1].name) == "Spine");
        CHECK(loadedSkeleton.joints[1].parent == 0);

        AnimationClipAsset loadedClip;
        REQUIRE(AnimationLoader::LoadClip(scratch.Path("turn.noxanim").c_str(), clipId, &loadedClip));
        CHECK(loadedClip.skeleton == skelId);
        CHECK(loadedClip.jointCount == 2);
        CHECK(loadedClip.frameCount == 31);
        CHECK(loadedClip.duration == doctest::Approx(1.f));
        REQUIRE(loadedClip.notifies.size() == 1);
        CHECK(loadedClip.notifies[0].nameHash == NoxNotifyHash("Hit"));
        CHECK(loadedClip.Frame(30)[1].rotation[1] == doctest::Approx(AxisAngle({0.f, 1.f, 0.f}, 90.f).y));
    }

    TEST_CASE("Loading checks the AssetID, the format and the size") {
        Scratch      scratch("reject");
        SkeletonData skeleton;
        REQUIRE(BuildSkeleton(TwoJoints(), 1.f, &skeleton));
        const AssetID     id   = AssetID::Generate();
        const std::string path = scratch.Path("rig.noxskel");
        REQUIRE(WriteNoxSkel(path.c_str(), id, skeleton));

        SkeletonAsset out;
        CHECK_FALSE(AnimationLoader::LoadSkeleton(path.c_str(), AssetID::Generate(), &out)); // someone else's
        CHECK_FALSE(AnimationLoader::LoadSkeleton(scratch.Path("missing.noxskel").c_str(), id, &out));
        CHECK_FALSE(AnimationLoader::LoadClip(path.c_str(), id, nullptr));

        // One byte short
        fs::resize_file(path, fs::file_size(path) - 1);
        CHECK_FALSE(AnimationLoader::LoadSkeleton(path.c_str(), id, &out));

        // A clip read as a skeleton (and the reverse): wrong magic
        const std::string clipPath = scratch.Path("turn.noxanim");
        REQUIRE(WriteNoxAnim(clipPath.c_str(), id, AssetID::Generate(), SpineTurn()));
        CHECK_FALSE(AnimationLoader::LoadSkeleton(clipPath.c_str(), id, &out));
        AnimationClipAsset clip;
        CHECK(AnimationLoader::LoadClip(clipPath.c_str(), id, &clip));
    }

    TEST_CASE("The registries load by AssetID, hot reload and unload") {
        Scratch      scratch("registries");
        SkeletonData skeleton;
        REQUIRE(BuildSkeleton(TwoJoints(), 1.f, &skeleton));
        const AssetID skelId = AssetID::Generate(), clipId = AssetID::Generate();
        REQUIRE(WriteNoxSkel(scratch.Cooked(skelId, AssetType::Skeleton).c_str(), skelId, skeleton));
        REQUIRE(WriteNoxAnim(scratch.Cooked(clipId, AssetType::AnimationClip).c_str(), clipId, skelId, SpineTurn()));

        SkeletonRegistry      skeletons;
        AnimationClipRegistry clips;
        skeletons.Init(scratch.root.string().c_str());
        clips.Init(scratch.root.string().c_str());

        const SkeletonAsset* loaded = skeletons.Load(skelId);
        REQUIRE(loaded);
        CHECK(loaded->joints.size() == 2);

        clips.Request(clipId);
        CHECK(clips.Get(clipId) == nullptr); // not until FlushPending
        clips.FlushPending();
        REQUIRE(clips.Get(clipId));
        CHECK(clips.Get(clipId)->skeleton == skelId);

        // Hot reload: re-cooked with a third joint
        skeleton.joints.push_back(skeleton.joints[1]);
        skeleton.joints[2].parent = 1;
        REQUIRE(WriteNoxSkel(scratch.Cooked(skelId, AssetType::Skeleton).c_str(), skelId, skeleton));
        skeletons.MarkStale(skelId);
        CHECK(skeletons.IsPending(skelId));
        skeletons.FlushPending();
        REQUIRE(skeletons.Get(skelId));
        CHECK(skeletons.Get(skelId)->joints.size() == 3);

        // A failed reload keeps the previous version
        fs::remove(scratch.Cooked(skelId, AssetType::Skeleton));
        skeletons.MarkStale(skelId);
        skeletons.FlushPending();
        REQUIRE(skeletons.Get(skelId));
        CHECK(skeletons.Get(skelId)->joints.size() == 3);

        skeletons.Unload(skelId);
        CHECK(skeletons.Get(skelId) == nullptr);
        CHECK(skeletons.Count() == 0);
        clips.Shutdown();
        CHECK(clips.Get(clipId) == nullptr);
    }

    TEST_CASE("An unknown or failed asset gives nullptr") {
        SkeletonRegistry skeletons;
        skeletons.Init(fs::temp_directory_path().string().c_str());
        CHECK(skeletons.Get(AssetID::Generate()) == nullptr);
        CHECK(skeletons.Load(AssetID::Generate()) == nullptr); // no cooked file
        CHECK(skeletons.Load(INVALID_ASSET) == nullptr);
    }
}