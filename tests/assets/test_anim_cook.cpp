#include <doctest/doctest.h>
#include "anim_cook.hpp"
#include "anim_math.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── Skeleton and clip cooking (Skeletal animation, step 1) ─────────────────
// Built straight from ImportedSkin / ImportedAnimation (no glTF file): a
// two-joint chain under a non-joint parent scaled by 2, as Blender's
// "Armature" node often is.
//
//   above the skeleton: scale 2 (rootTransform)
//   Hip   (node 1, translate 0,1,0)    joints[0], the root
//   Spine (node 2, translate 0,0.5,0)  joints[1]

namespace {

    vec4 AxisAngle(const vec3& axis, const float degrees) {
        const float half = degrees * Math::TO_RAD * 0.5f;
        return {axis.x * sinf(half), axis.y * sinf(half), axis.z * sinf(half), cosf(half)};
    }

    mat4 JointMatrix(const ImportedJoint& j) { return Math::ComposeTRS(j.translation, j.rotation, j.scale); }

    ImportedSkin TwoJointSkin() {
        ImportedSkin skin;
        skin.key           = "skeleton:Armature";
        skin.rootTransform = Math::Scale({2.f, 2.f, 2.f});
        skin.joints.resize(2);
        skin.joints[0].name        = "Hip";
        skin.joints[0].node        = 1;
        skin.joints[0].translation = {0.f, 1.f, 0.f};
        skin.joints[1].name        = "Spine";
        skin.joints[1].node        = 2;
        skin.joints[1].parent      = 0;
        skin.joints[1].translation = {0.f, 0.5f, 0.f};

        // Inverse bind matrices as an exporter writes them: inverse of each joint's world matrix
        const mat4 hipWorld   = Math::MatMul(JointMatrix(skin.joints[0]), skin.rootTransform);
        const mat4 spineWorld = Math::MatMul(JointMatrix(skin.joints[1]), hipWorld);
        skin.joints[0].inverseBind = Math::Inverse(hipWorld);
        skin.joints[1].inverseBind = Math::Inverse(spineWorld);
        return skin;
    }

    ImportedChannel Channel(const uint32_t node, const ImportedChannelPath path, const ImportedInterpolation interpolation,
                            std::vector<float> times, std::vector<float> values) {
        ImportedChannel ch;
        ch.node          = node;
        ch.path          = path;
        ch.interpolation = interpolation;
        ch.times         = std::move(times);
        ch.values        = std::move(values);
        return ch;
    }

    ImportedAnimation Clip(std::vector<ImportedChannel> channels) {
        ImportedAnimation a;
        a.key      = "anim:Test";
        a.channels = std::move(channels);
        a.start    = a.channels.front().times.front();
        a.end      = a.channels.front().times.back();
        for (const ImportedChannel& ch : a.channels) {
            a.start = std::min(a.start, ch.times.front());
            a.end   = std::max(a.end, ch.times.back());
        }
        return a;
    }

    // Spine turning 90 degrees about Y over one second
    ImportedAnimation SpineTurn() {
        const vec4 end = AxisAngle({0.f, 1.f, 0.f}, 90.f);
        return Clip({Channel(2, ImportedChannelPath::Rotation, ImportedInterpolation::Linear, {0.f, 1.f},
                             {0.f, 0.f, 0.f, 1.f, end.x, end.y, end.z, end.w})});
    }

    const NoxJointPose& PoseAt(const ClipData& clip, const uint32_t frame, const uint32_t joint) {
        return clip.poses[static_cast<size_t>(frame) * clip.jointCount + joint];
    }

    bool IsIdentity(const mat4& m, const float epsilon = 1e-4f) {
        const mat4 identity = Math::Identity();
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                if (std::fabs(m.m[r][c] - identity.m[r][c]) > epsilon) return false;
        return true;
    }

    mat4 InverseBind(const NoxJoint& j) {
        mat4 m{};
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) m.m[r][c] = j.inverseBind[r * 4 + c];
        return m;
    }

    // A triangle bound fully to the Spine, 1 m in front of it (+Z), in the skin's bind space
    ImportedMesh SpineTriangle() {
        ImportedMesh mesh;
        mesh.skin = 0;
        ImportedPrimitive p;
        p.vertices.assign(3, Vertex{});
        const float y = 3.f; // Spine's bind height: (1 + 0.5) * 2
        const float positions[3][3] = {{0.f, y, 1.f}, {0.2f, y, 1.f}, {0.f, y + 0.2f, 1.f}};
        for (int v = 0; v < 3; ++v)
            for (int c = 0; c < 3; ++c) p.vertices[v].position[c] = positions[v][c];
        p.indices = {0, 1, 2};
        p.skin.assign(3, ImportedSkinWeights{});
        for (ImportedSkinWeights& w : p.skin) w.joints[0] = 1;
        mesh.primitives.push_back(std::move(p));
        return mesh;
    }

    std::filesystem::path TempDir() {
        const std::filesystem::path dir = std::filesystem::temp_directory_path() / "nox_anim_cook_tests";
        std::error_code error;
        std::filesystem::create_directories(dir, error);
        return dir;
    }

    std::vector<uint8_t> ReadAll(const std::filesystem::path& path) {
        std::vector<uint8_t> bytes;
        FILE* f = nullptr;
        if (fopen_s(&f, path.string().c_str(), "rb") != 0 || !f) return bytes;
        uint8_t buffer[4096];
        size_t  n = 0;
        while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) bytes.insert(bytes.end(), buffer, buffer + n);
        fclose(f);
        return bytes;
    }
}

TEST_SUITE("Animation cook - skeletons") {

    TEST_CASE("The transform above the skeleton is baked into the root joint only") {
        SkeletonData skeleton;
        REQUIRE(BuildSkeleton(TwoJointSkin(), 1.f, &skeleton));
        REQUIRE(skeleton.joints.size() == 2);
        CHECK(skeleton.joints[0].translation[1] == doctest::Approx(2.f)); // (0,1,0) under scale 2
        CHECK(skeleton.joints[0].scale[0] == doctest::Approx(2.f));
        CHECK(skeleton.joints[1].translation[1] == doctest::Approx(0.5f)); // local to the Hip: unchanged
        CHECK(skeleton.joints[1].scale[0] == doctest::Approx(1.f));
    }

    TEST_CASE("Names and parents are kept; a long name is truncated and terminated") {
        ImportedSkin skin = TwoJointSkin();
        skin.joints[1].name = std::string(100, 'x');
        SkeletonData skeleton;
        REQUIRE(BuildSkeleton(skin, 1.f, &skeleton));
        CHECK(std::string(skeleton.joints[0].name) == "Hip");
        CHECK(skeleton.joints[0].parent == -1);
        CHECK(skeleton.joints[1].parent == 0);
        CHECK(std::string(skeleton.joints[1].name).size() == NOX_JOINT_NAME_SIZE - 1);
        CHECK(IsValidJointTable(skeleton.joints.data(), 2));
    }

    TEST_CASE("Skinning matrices are the identity in the rest pose, at any import scale") {
        for (const float scale : {1.f, 0.01f, 3.f}) {
            CAPTURE(scale);
            SkeletonData skeleton;
            REQUIRE(BuildSkeleton(TwoJointSkin(), scale, &skeleton));
            const std::vector<NoxJointPose> rest = RestPose(skeleton);
            mat4 model[2];
            ComputeModelPose(skeleton, rest.data(), model);
            for (size_t j = 0; j < 2; ++j) CHECK(IsIdentity(Math::MatMul(InverseBind(skeleton.joints[j]), model[j])));
        }
    }

    TEST_CASE("Too many joints, a bad scale or a child before its parent are refused") {
        SkeletonData skeleton;
        std::string  error;

        ImportedSkin big;
        big.joints.resize(NOX_SKEL_MAX_JOINTS + 1);
        for (size_t i = 1; i < big.joints.size(); ++i) big.joints[i].parent = static_cast<int32_t>(i - 1);
        CHECK_FALSE(BuildSkeleton(big, 1.f, &skeleton, &error));
        CHECK(error.find("at most") != std::string::npos);

        CHECK_FALSE(BuildSkeleton(TwoJointSkin(), 0.f, &skeleton));
        CHECK_FALSE(BuildSkeleton(TwoJointSkin(), NAN, &skeleton));
        CHECK_FALSE(BuildSkeleton(ImportedSkin{}, 1.f, &skeleton));

        ImportedSkin unordered = TwoJointSkin();
        unordered.joints[0].parent = 1;
        CHECK_FALSE(BuildSkeleton(unordered, 1.f, &skeleton));
    }
}

TEST_SUITE("Animation cook - clips") {

    TEST_CASE("A one-second clip has 31 evenly spaced frames, every joint in each") {
        ClipData clip;
        REQUIRE(ResampleClip(SpineTurn(), TwoJointSkin(), 1.f, &clip));
        CHECK(clip.jointCount == 2);
        CHECK(clip.frameCount == 31);
        CHECK(clip.duration == doctest::Approx(1.f));
        CHECK(clip.poses.size() == 62);
    }

    TEST_CASE("Frame counts: whole frames, a partial last frame rounds up, a still pose is one frame") {
        auto frames = [](const float end) {
            ImportedAnimation a = SpineTurn();
            a.channels[0].times = {0.f, end};
            a.end               = end;
            ClipData clip;
            REQUIRE(ResampleClip(a, TwoJointSkin(), 1.f, &clip));
            return clip;
        };
        CHECK(frames(0.5f).frameCount == 16);
        CHECK(frames(1.01f).frameCount == 32);
        CHECK(frames(1.01f).duration == doctest::Approx(1.01f)); // exact length kept: frames slightly closer than 1/30 s
        const ClipData still = frames(0.f);
        CHECK(still.frameCount == 1);
        CHECK(still.duration == 0.f);
    }

    TEST_CASE("Linear rotations are slerped") {
        ClipData clip;
        REQUIRE(ResampleClip(SpineTurn(), TwoJointSkin(), 1.f, &clip));
        const NoxJointPose& half = PoseAt(clip, 15, 1); // t = 0.5: 45 degrees
        const vec4 expected = AxisAngle({0.f, 1.f, 0.f}, 45.f);
        CHECK(half.rotation[1] == doctest::Approx(expected.y));
        CHECK(half.rotation[3] == doctest::Approx(expected.w));
        CHECK(PoseAt(clip, 30, 1).rotation[1] == doctest::Approx(AxisAngle({0.f, 1.f, 0.f}, 90.f).y));
    }

    TEST_CASE("Joints the clip doesn't animate hold their rest pose, the root with the baked transform") {
        ClipData clip;
        REQUIRE(ResampleClip(SpineTurn(), TwoJointSkin(), 1.f, &clip));
        for (const uint32_t f : {0u, 15u, 30u}) {
            const NoxJointPose& hip = PoseAt(clip, f, 0);
            CHECK(hip.translation[1] == doctest::Approx(2.f));
            CHECK(hip.scale[0] == doctest::Approx(2.f));
            CHECK(hip.rotation[3] == doctest::Approx(1.f));
            CHECK(PoseAt(clip, f, 1).translation[1] == doctest::Approx(0.5f));
        }
    }

    TEST_CASE("An animated root joint gets the transform above the skeleton too") {
        const vec4 end = AxisAngle({0.f, 0.f, 1.f}, 90.f);
        const ImportedAnimation a = Clip({Channel(1, ImportedChannelPath::Rotation, ImportedInterpolation::Linear,
                                                  {0.f, 1.f}, {0.f, 0.f, 0.f, 1.f, end.x, end.y, end.z, end.w})});
        ClipData clip;
        REQUIRE(ResampleClip(a, TwoJointSkin(), 0.5f, &clip)); // import scale 0.5 x armature scale 2 = 1
        const NoxJointPose& last = PoseAt(clip, 30, 0);
        CHECK(last.scale[0] == doctest::Approx(1.f));
        CHECK(last.translation[1] == doctest::Approx(1.f));
        CHECK(last.rotation[2] == doctest::Approx(end.z));
    }

    TEST_CASE("The clip starts at its first key: a clip from 2 s to 3 s is one second long") {
        ImportedAnimation a = SpineTurn();
        a.channels[0].times = {2.f, 3.f};
        a.start             = 2.f;
        a.end               = 3.f;
        ClipData clip;
        REQUIRE(ResampleClip(a, TwoJointSkin(), 1.f, &clip));
        CHECK(clip.frameCount == 31);
        CHECK(PoseAt(clip, 0, 1).rotation[3] == doctest::Approx(1.f));  // the key at 2 s
        CHECK(PoseAt(clip, 15, 1).rotation[1] == doctest::Approx(AxisAngle({0.f, 1.f, 0.f}, 45.f).y));
    }

    TEST_CASE("Step keys hold until the next key") {
        // A step translation (0 until 0.5 s, then 1) and a linear channel that makes the clip 1 s long
        ImportedAnimation a = SpineTurn();
        a.channels.push_back(Channel(2, ImportedChannelPath::Translation, ImportedInterpolation::Step, {0.f, 0.5f},
                                     {0.f, 0.f, 0.f, 1.f, 0.f, 0.f}));
        ClipData clip;
        REQUIRE(ResampleClip(a, TwoJointSkin(), 1.f, &clip));
        CHECK(PoseAt(clip, 14, 1).translation[0] == doctest::Approx(0.f)); // t = 0.467
        CHECK(PoseAt(clip, 15, 1).translation[0] == doctest::Approx(1.f)); // t = 0.5
        CHECK(PoseAt(clip, 30, 1).translation[0] == doctest::Approx(1.f)); // held after the last key
    }

    TEST_CASE("Cubic splines follow glTF's Hermite curve") {
        // Scale 1 -> 3 over 1 s with zero tangents: a smoothstep
        const ImportedAnimation a = Clip({Channel(2, ImportedChannelPath::Scale, ImportedInterpolation::CubicSpline, {0.f, 1.f},
                                                  {0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 0.f, 0.f, 0.f,
                                                   0.f, 0.f, 0.f, 3.f, 3.f, 3.f, 0.f, 0.f, 0.f})});
        ClipData clip;
        REQUIRE(ResampleClip(a, TwoJointSkin(), 1.f, &clip));
        CHECK(PoseAt(clip, 15, 1).scale[0] == doctest::Approx(2.f));    // u = 0.5
        CHECK(PoseAt(clip, 6, 1).scale[0] == doctest::Approx(1.208f));  // u = 0.2: 1 + 2 * (3u^2 - 2u^3)

        // With tangents: a straight line from 1 to 3 has slope 2 at both ends
        const ImportedAnimation line = Clip({Channel(2, ImportedChannelPath::Scale, ImportedInterpolation::CubicSpline, {0.f, 1.f},
                                                     {2.f, 2.f, 2.f, 1.f, 1.f, 1.f, 2.f, 2.f, 2.f,
                                                      2.f, 2.f, 2.f, 3.f, 3.f, 3.f, 2.f, 2.f, 2.f})});
        REQUIRE(ResampleClip(line, TwoJointSkin(), 1.f, &clip));
        CHECK(PoseAt(clip, 6, 1).scale[0] == doctest::Approx(1.4f));
    }

    TEST_CASE("Channels on nodes outside the skeleton are ignored") {
        ImportedAnimation a = SpineTurn();
        a.channels.push_back(Channel(9, ImportedChannelPath::Translation, ImportedInterpolation::Linear, {0.f, 1.f},
                                     {0.f, 0.f, 0.f, 5.f, 5.f, 5.f}));
        ClipData clip;
        REQUIRE(ResampleClip(a, TwoJointSkin(), 1.f, &clip));
        CHECK(PoseAt(clip, 30, 0).translation[0] == doctest::Approx(0.f));
        CHECK(PoseAt(clip, 30, 1).translation[0] == doctest::Approx(0.f));
    }

    TEST_CASE("A clip too long to store is refused") {
        ImportedAnimation a = SpineTurn();
        a.channels[0].times = {0.f, 3600.f};
        a.end               = 3600.f;
        ClipData    clip;
        std::string error;
        CHECK_FALSE(ResampleClip(a, TwoJointSkin(), 1.f, &clip, &error));
        CHECK(error.find("frames") != std::string::npos);
    }

    TEST_CASE("A clip belongs to the skin whose joints it animates most") {
        ImportedScene scene;
        ImportedSkin  other;
        other.joints.resize(1);
        other.joints[0].node = 7;
        scene.skins = {other, TwoJointSkin()};
        CHECK(ClipSkin(scene, SpineTurn()) == 1);

        ImportedAnimation none = SpineTurn();
        none.channels[0].node  = 42;
        CHECK(ClipSkin(scene, none) == -1);
    }
}

TEST_SUITE("Animation cook - bounds and files") {

    TEST_CASE("A clip that doesn't move has the mesh's bind bounds, times the import scale") {
        const ImportedSkin skin = TwoJointSkin();
        SkeletonData       skeleton;
        REQUIRE(BuildSkeleton(skin, 0.5f, &skeleton));
        ImportedAnimation still = SpineTurn();
        still.channels[0].values = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
        ClipData clip;
        REQUIRE(ResampleClip(still, skin, 0.5f, &clip));

        const ImportedMesh mesh = SpineTriangle();
        ComputeClipBounds(skeleton, {&mesh}, 0.5f, &clip);
        CHECK(clip.boundsMin[0] == doctest::Approx(0.f));
        CHECK(clip.boundsMax[0] == doctest::Approx(0.1f));
        CHECK(clip.boundsMin[1] == doctest::Approx(1.5f));
        CHECK(clip.boundsMax[1] == doctest::Approx(1.6f));
        CHECK(clip.boundsMin[2] == doctest::Approx(0.5f));
    }

    TEST_CASE("Clip bounds contain every frame's skinned vertices") {
        const ImportedSkin skin = TwoJointSkin();
        SkeletonData       skeleton;
        REQUIRE(BuildSkeleton(skin, 1.f, &skeleton));
        ClipData clip;
        REQUIRE(ResampleClip(SpineTurn(), skin, 1.f, &clip));
        const ImportedMesh mesh = SpineTriangle();
        ComputeClipBounds(skeleton, {&mesh}, 1.f, &clip);

        // The Spine turns 90 degrees about Y: the triangle swings from +Z to +X
        CHECK(clip.boundsMax[0] >= 0.99f);
        CHECK(clip.boundsMax[2] >= 0.99f);

        for (uint32_t f = 0; f < clip.frameCount; ++f) {
            mat4 model[2];
            ComputeModelPose(skeleton, &clip.poses[static_cast<size_t>(f) * 2], model);
            const mat4 skinning = Math::MatMul(InverseBind(skeleton.joints[1]), model[1]);
            for (const Vertex& v : mesh.primitives[0].vertices) {
                const vec3 p = Math::TransformPoint({v.position[0], v.position[1], v.position[2]}, skinning);
                CHECK(p.x >= clip.boundsMin[0] - 1e-4f);
                CHECK(p.x <= clip.boundsMax[0] + 1e-4f);
                CHECK(p.z >= clip.boundsMin[2] - 1e-4f);
                CHECK(p.z <= clip.boundsMax[2] + 1e-4f);
            }
        }
    }

    TEST_CASE("A .noxskel is header plus joint table") {
        SkeletonData skeleton;
        REQUIRE(BuildSkeleton(TwoJointSkin(), 1.f, &skeleton));
        const AssetID id{0x1234, 0x5678};
        const std::filesystem::path path = TempDir() / "two.noxskel";
        REQUIRE(WriteNoxSkel(path.string().c_str(), id, skeleton));

        const std::vector<uint8_t> bytes = ReadAll(path);
        REQUIRE(bytes.size() == sizeof(NoxSkelHeader) + 2 * sizeof(NoxJoint));
        NoxSkelHeader header{};
        std::memcpy(&header, bytes.data(), sizeof(header));
        CHECK(header.magic == NOX_SKEL_MAGIC);
        CHECK(header.version == NOX_SKEL_VERSION);
        CHECK(header.id == id);
        CHECK(header.jointCount == 2);
        NoxJoint spine{};
        std::memcpy(&spine, bytes.data() + sizeof(header) + sizeof(NoxJoint), sizeof(spine));
        CHECK(std::string(spine.name) == "Spine");
        CHECK(spine.parent == 0);

        CHECK_FALSE(WriteNoxSkel(path.string().c_str(), id, SkeletonData{}));
        CHECK_FALSE(WriteNoxSkel(nullptr, id, skeleton));
    }

    TEST_CASE("A .noxanim is header, notifies, then frame-major poses") {
        ClipData clip;
        REQUIRE(ResampleClip(SpineTurn(), TwoJointSkin(), 1.f, &clip));
        clip.boundsMin[1] = -1.f;
        clip.boundsMax[1] = 4.f;
        NoxAnimNotify hit{};
        hit.time     = 0.5f;
        hit.nameHash = NoxNotifyHash("Hit");
        std::memcpy(hit.name, "Hit", 4);

        const AssetID id{1, 2}, skeleton{3, 4};
        const std::filesystem::path path = TempDir() / "turn.noxanim";
        REQUIRE(WriteNoxAnim(path.string().c_str(), id, skeleton, clip, {hit}));

        const std::vector<uint8_t> bytes = ReadAll(path);
        REQUIRE(bytes.size() == sizeof(NoxAnimHeader) + sizeof(NoxAnimNotify) + 62 * sizeof(NoxJointPose));
        NoxAnimHeader header{};
        std::memcpy(&header, bytes.data(), sizeof(header));
        CHECK(header.magic == NOX_ANIM_MAGIC);
        CHECK(header.version == NOX_ANIM_VERSION);
        CHECK(header.id == id);
        CHECK(header.skeleton == skeleton);
        CHECK(header.jointCount == 2);
        CHECK(header.frameCount == 31);
        CHECK(header.duration == doctest::Approx(1.f));
        CHECK(header.frameRate == doctest::Approx(30.f));
        CHECK(header.boundsMax[1] == 4.f);
        CHECK(header.notifyCount == 1);

        NoxJointPose last{};
        std::memcpy(&last, bytes.data() + bytes.size() - sizeof(NoxJointPose), sizeof(last)); // frame 30, Spine
        CHECK(last.rotation[1] == doctest::Approx(AxisAngle({0.f, 1.f, 0.f}, 90.f).y));
    }

    TEST_CASE("Bad clips and notifies are not written") {
        ClipData clip;
        REQUIRE(ResampleClip(SpineTurn(), TwoJointSkin(), 1.f, &clip));
        const std::string path = (TempDir() / "bad.noxanim").string();

        NoxAnimNotify late{};
        late.time = 2.f; // past the end
        CHECK_FALSE(WriteNoxAnim(path.c_str(), {1, 1}, {2, 2}, clip, {late}));

        NoxAnimNotify a{}, b{};
        a.time = 0.6f;
        b.time = 0.2f; // not sorted
        CHECK_FALSE(WriteNoxAnim(path.c_str(), {1, 1}, {2, 2}, clip, {a, b}));

        ClipData broken = clip;
        broken.poses.pop_back();
        CHECK_FALSE(WriteNoxAnim(path.c_str(), {1, 1}, {2, 2}, broken));
    }

    TEST_CASE("Notify hashes are FNV-1a and usable at compile time") {
        static_assert(NoxNotifyHash("") == 2166136261u);
        constexpr uint32_t hit = NoxNotifyHash("Hit");
        CHECK(hit == NoxNotifyHash("Hit"));
        CHECK(hit != NoxNotifyHash("hit"));
        CHECK(NoxNotifyHash(nullptr) == NoxNotifyHash(""));
    }
}