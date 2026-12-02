#include <doctest/doctest.h>
#include "anim_cook.hpp"
#include "anim_math.hpp"
#include "animation_pose.hpp"

#include <cmath>
#include <vector>

// ── Sampling clips and building poses (Skeletal animation, step 2a) ────────
// Clips are made by the cooker's ResampleClip from a two-joint chain, so the
// runtime is tested on exactly the data it will load:
//   Hip   (root, translate 0,1,0)
//   Spine (child, translate 0,0.5,0), turning 90 degrees about Y in 1 s

namespace {

    vec4 AxisAngle(const vec3& axis, const float degrees) {
        const float half = degrees * Math::TO_RAD * 0.5f;
        return {axis.x * sinf(half), axis.y * sinf(half), axis.z * sinf(half), cosf(half)};
    }

    ImportedSkin TwoJoints() {
        ImportedSkin skin;
        skin.joints.resize(2);
        skin.joints[0].node        = 1;
        skin.joints[0].translation = {0.f, 1.f, 0.f};
        skin.joints[1].node        = 2;
        skin.joints[1].parent      = 0;
        skin.joints[1].translation = {0.f, 0.5f, 0.f};
        skin.joints[0].inverseBind = Math::Translate({0.f, -1.f, 0.f});
        skin.joints[1].inverseBind = Math::Translate({0.f, -1.5f, 0.f});
        return skin;
    }

    SkeletonAsset Skeleton() {
        SkeletonData data;
        REQUIRE(BuildSkeleton(TwoJoints(), 1.f, &data));
        SkeletonAsset skeleton;
        skeleton.id     = AssetID{1, 1};
        skeleton.joints = data.joints;
        return skeleton;
    }

    // A clip from one channel on the Spine (node 2)
    AnimationClipAsset Clip(const ImportedChannelPath path, std::vector<float> times, std::vector<float> values) {
        ImportedAnimation a;
        ImportedChannel   ch;
        ch.node   = 2;
        ch.path   = path;
        ch.times  = std::move(times);
        ch.values = std::move(values);
        a.start   = ch.times.front();
        a.end     = ch.times.back();
        a.channels.push_back(std::move(ch));

        ClipData data;
        REQUIRE(ResampleClip(a, TwoJoints(), 1.f, &data));
        AnimationClipAsset clip;
        clip.id         = AssetID{2, 2};
        clip.skeleton   = AssetID{1, 1};
        clip.jointCount = data.jointCount;
        clip.frameCount = data.frameCount;
        clip.duration   = data.duration;
        clip.poses      = data.poses;
        return clip;
    }

    AnimationClipAsset Turn() {
        const vec4 end = AxisAngle({0.f, 1.f, 0.f}, 90.f);
        return Clip(ImportedChannelPath::Rotation, {0.f, 1.f}, {0.f, 0.f, 0.f, 1.f, end.x, end.y, end.z, end.w});
    }

    // Spine moving 0 -> 3 along X in 1 s
    AnimationClipAsset Slide() {
        return Clip(ImportedChannelPath::Translation, {0.f, 1.f}, {0.f, 0.5f, 0.f, 3.f, 0.5f, 0.f});
    }

    float AngleY(const NoxJointPose& pose) { // the Y rotation of a pose, in degrees
        return 2.f * std::atan2(pose.rotation[1], pose.rotation[3]) * Math::TO_DEG;
    }

    bool IsIdentity(const mat4& m) {
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                if (std::fabs(m.m[r][c] - (r == c ? 1.f : 0.f)) > 1e-4f) return false;
        return true;
    }
}

TEST_SUITE("Animation pose - sampling") {

    TEST_CASE("At a frame's time the sample is that frame exactly") {
        const AnimationClipAsset clip = Turn();
        NoxJointPose             pose[2];
        for (const uint32_t frame : {0u, 1u, 15u, 30u}) {
            CAPTURE(frame);
            AnimationPose::Sample(clip, static_cast<float>(frame) / 30.f, false, pose);
            CHECK(pose[1].rotation[1] == doctest::Approx(clip.Frame(frame)[1].rotation[1]));
            CHECK(pose[1].rotation[3] == doctest::Approx(clip.Frame(frame)[1].rotation[3]));
        }
    }

    TEST_CASE("Between frames, translations lerp and rotations follow the turn") {
        NoxJointPose pose[2];
        AnimationPose::Sample(Slide(), 0.5f / 30.f, false, pose); // halfway between frames 0 and 1
        CHECK(pose[1].translation[0] == doctest::Approx(0.05f));
        CHECK(pose[1].translation[1] == doctest::Approx(0.5f));

        AnimationPose::Sample(Turn(), 0.51f, false, pose);
        CHECK(AngleY(pose[1]) == doctest::Approx(45.9f).epsilon(0.01));
        CHECK(Math::LengthSquared(vec4{pose[1].rotation[0], pose[1].rotation[1], pose[1].rotation[2],
                                       pose[1].rotation[3]}) == doctest::Approx(1.f));
    }

    TEST_CASE("Unanimated joints keep their rest pose") {
        NoxJointPose pose[2];
        AnimationPose::Sample(Turn(), 0.37f, true, pose);
        CHECK(pose[0].translation[1] == doctest::Approx(1.f));
        CHECK(pose[0].rotation[3] == doctest::Approx(1.f));
    }

    TEST_CASE("A looping clip wraps, negative times included") {
        const AnimationClipAsset clip = Slide();
        NoxJointPose             a[2], b[2];
        AnimationPose::Sample(clip, 0.25f, true, a);
        AnimationPose::Sample(clip, 1.25f, true, b);
        CHECK(b[1].translation[0] == doctest::Approx(a[1].translation[0]));
        AnimationPose::Sample(clip, 7.25f, true, b);
        CHECK(b[1].translation[0] == doctest::Approx(a[1].translation[0]));

        AnimationPose::Sample(clip, -0.25f, true, b); // = 0.75
        CHECK(b[1].translation[0] == doctest::Approx(2.25f));

        CHECK(AnimationPose::ClipTime(clip, 1.f, true) == doctest::Approx(0.f));
        CHECK(AnimationPose::ClipTime(clip, -0.25f, true) == doctest::Approx(0.75f));
    }

    TEST_CASE("A clip that doesn't loop holds its first and last frame") {
        const AnimationClipAsset clip = Slide();
        NoxJointPose             pose[2];
        AnimationPose::Sample(clip, 5.f, false, pose);
        CHECK(pose[1].translation[0] == doctest::Approx(3.f));
        AnimationPose::Sample(clip, -1.f, false, pose);
        CHECK(pose[1].translation[0] == doctest::Approx(0.f));
        CHECK(AnimationPose::ClipTime(clip, 1.f, false) == doctest::Approx(1.f));
        CHECK(AnimationPose::ClipTime(clip, NAN, false) == 0.f);
    }

    TEST_CASE("A single-frame clip is a still pose at any time") {
        const AnimationClipAsset clip = Clip(ImportedChannelPath::Translation, {0.f}, {4.f, 0.5f, 0.f});
        REQUIRE(clip.frameCount == 1);
        NoxJointPose pose[2];
        for (const float t : {0.f, 0.5f, 100.f, -3.f}) {
            AnimationPose::Sample(clip, t, true, pose);
            CHECK(pose[1].translation[0] == doctest::Approx(4.f));
        }
    }

    TEST_CASE("Rotations stored with opposite signs still blend the short way") {
        // Frame 1 holds -q: the same rotation. A plain lerp would pass through zero
        AnimationClipAsset clip = Turn();
        for (int c = 0; c < 4; ++c) clip.poses[1 * 2 + 1].rotation[c] = -clip.poses[1 * 2 + 1].rotation[c];
        NoxJointPose pose[2];
        AnimationPose::Sample(clip, 0.5f / 30.f, false, pose);
        CHECK(AngleY(pose[1]) == doctest::Approx(1.5f).epsilon(0.05)); // between frames 0 (0) and 1 (3 degrees)
    }
}

TEST_SUITE("Animation pose - blending and matrices") {

    TEST_CASE("Blend weights: 0 is the first pose, 1 the second, 0.5 halfway") {
        const AnimationClipAsset clip = Slide();
        NoxJointPose             a[2], b[2], out[2];
        AnimationPose::Sample(clip, 0.f, false, a);
        AnimationPose::Sample(clip, 1.f, false, b);
        AnimationPose::Blend(a, b, 2, 0.f, out);
        CHECK(out[1].translation[0] == doctest::Approx(0.f));
        AnimationPose::Blend(a, b, 2, 1.f, out);
        CHECK(out[1].translation[0] == doctest::Approx(3.f));
        AnimationPose::Blend(a, b, 2, 0.5f, out);
        CHECK(out[1].translation[0] == doctest::Approx(1.5f));
        AnimationPose::Blend(a, b, 2, 7.f, out); // clamped
        CHECK(out[1].translation[0] == doctest::Approx(3.f));
        AnimationPose::Blend(a, b, 2, 0.25f, a); // in place
        CHECK(a[1].translation[0] == doctest::Approx(0.75f));
    }

    TEST_CASE("Blending rotations stays unit length") {
        const AnimationClipAsset clip = Turn();
        NoxJointPose             a[2], b[2], out[2];
        AnimationPose::Sample(clip, 0.f, false, a);
        AnimationPose::Sample(clip, 1.f, false, b);
        AnimationPose::Blend(a, b, 2, 0.5f, out);
        CHECK(AngleY(out[1]) == doctest::Approx(45.f).epsilon(0.01));
    }

    TEST_CASE("In the rest pose every skinning matrix is the identity") {
        const SkeletonAsset skeleton = Skeleton();
        NoxJointPose        pose[2];
        mat4                model[2], skinning[2];
        AnimationPose::RestPose(skeleton, pose);
        AnimationPose::LocalToModel(skeleton, pose, model);
        AnimationPose::ModelToSkinning(skeleton, model, skinning);
        CHECK(IsIdentity(skinning[0]));
        CHECK(IsIdentity(skinning[1]));
        CHECK(model[1].m[3][1] == doctest::Approx(1.5f)); // the Spine sits at y = 1.5 in model space

        AnimationPose::ModelToSkinning(skeleton, model, model); // in place
        CHECK(IsIdentity(model[1]));
    }

    TEST_CASE("Model matrices chain through the parent: the Spine's turn moves a point off its axis") {
        const SkeletonAsset skeleton = Skeleton();
        NoxJointPose        pose[2];
        mat4                model[2], skinning[2];
        AnimationPose::Sample(Turn(), 1.f, false, pose); // 90 degrees about Y
        AnimationPose::LocalToModel(skeleton, pose, model);
        AnimationPose::ModelToSkinning(skeleton, model, skinning);

        // A vertex 1 m in front of the Spine (+Z) swings to +X
        const vec3 p = Math::TransformPoint({0.f, 1.5f, 1.f}, skinning[1]);
        CHECK(p.x == doctest::Approx(1.f));
        CHECK(p.y == doctest::Approx(1.5f));
        CHECK(p.z == doctest::Approx(0.f).epsilon(1e-4));
        CHECK(IsIdentity(skinning[0])); // the Hip didn't move
    }

    TEST_CASE("The runtime's model matrices match the cooker's") {
        const SkeletonAsset      skeleton = Skeleton();
        const AnimationClipAsset clip     = Turn();
        SkeletonData             cooked;
        cooked.joints = skeleton.joints;
        for (const uint32_t frame : {0u, 7u, 30u}) {
            mat4 runtime[2], cooker[2];
            AnimationPose::LocalToModel(skeleton, clip.Frame(frame), runtime);
            ComputeModelPose(cooked, clip.Frame(frame), cooker);
            for (int j = 0; j < 2; ++j)
                for (int r = 0; r < 4; ++r)
                    for (int c = 0; c < 4; ++c) CHECK(runtime[j].m[r][c] == doctest::Approx(cooker[j].m[r][c]));
        }
    }

    TEST_CASE("A clip fits a skeleton with its joint count and, when named, its UUID") {
        const SkeletonAsset skeleton = Skeleton();
        AnimationClipAsset  clip     = Turn();
        CHECK(AnimationPose::Fits(clip, skeleton));
        clip.skeleton = AssetID{9, 9};
        CHECK_FALSE(AnimationPose::Fits(clip, skeleton));
        clip.skeleton   = AssetID{1, 1};
        clip.jointCount = 3;
        CHECK_FALSE(AnimationPose::Fits(clip, skeleton));
    }
}