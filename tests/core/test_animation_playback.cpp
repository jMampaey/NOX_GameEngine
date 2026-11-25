#include <doctest/doctest.h>
#include "anim_math.hpp"
#include "animation_playback.hpp"
#include "animation_pose.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

// ── Playing clips: time, crossfades, notifies, poses (Skeletal animation, 2b)
// Clips are built by hand: one joint (a root) whose X translation is the
// clip's value, so a pose shows which clip(s) it came from. Every clip is
// 1 s long with 31 frames, as the cooker would resample it.

namespace {
    constexpr AssetID kSkeleton{1, 1};
    constexpr AssetID kWalk{2, 2};
    constexpr AssetID kRun{3, 3};

    // A 1-joint, 1 s clip whose X translation goes from `from` to `to`
    AnimationClipAsset Clip(const AssetID id, const float from, const float to,
                            const std::vector<std::pair<float, const char*>>& notifies = {}) {
        AnimationClipAsset clip;
        clip.id = id;
        clip.skeleton = kSkeleton;
        clip.jointCount = 1;
        clip.frameCount = 31;
        clip.duration = 1.f;
        clip.boundsMin[0] = std::min(from, to) - 0.5f;
        clip.boundsMax[0] = std::max(from, to) + 0.5f;
        clip.poses.resize(31);
        for (uint32_t f = 0; f < 31; ++f) {
            NoxJointPose& p = clip.poses[f];
            p.translation[0] = from + (to - from) * static_cast<float>(f) / 30.f;
            p.rotation[3] = 1.f;
            p.scale[0] = p.scale[1] = p.scale[2] = 1.f;
        }
        for (const auto& [time, name]: notifies) {
            NoxAnimNotify n{};
            n.time = time;
            n.nameHash = NoxNotifyHash(name);
            std::memcpy(n.name, name, std::min(std::strlen(name), sizeof(n.name) - 1));
            clip.notifies.push_back(n);
        }
        return clip;
    }

    SkeletonAsset Skeleton() {
        SkeletonAsset skeleton;
        skeleton.id = kSkeleton;
        skeleton.joints.resize(1);
        NoxJoint& root = skeleton.joints[0];
        root.parent = -1;
        root.rotation[3] = 1.f;
        root.scale[0] = root.scale[1] = root.scale[2] = 1.f;
        root.translation[0] = 9.f; // the rest pose: easy to tell from any clip
        for (int d = 0; d < 4; ++d) root.inverseBind[d * 5] = 1.f;
        return skeleton;
    }

    // Advance in steps and return the names of the notifies fired, as hashes
    std::vector<uint32_t> Run(AnimationPlayback::State& state, const AnimationClipAsset& clip,
                              const std::vector<float>& steps) {
        std::vector<FiredNotify> fired;
        for (const float dt: steps) AnimationPlayback::Advance(state, &clip, nullptr, dt, &fired);
        std::vector<uint32_t> hashes;
        for (const FiredNotify& n: fired) hashes.push_back(n.nameHash);
        return hashes;
    }

    size_t Count(const std::vector<uint32_t>& hashes, const char* name) {
        return static_cast<size_t>(std::count(hashes.begin(), hashes.end(), NoxNotifyHash(name)));
    }

    AnimationPlayback::State Playing(const AssetID clip, const bool loop = true) {
        AnimationPlayback::State state;
        AnimationPlayback::Play(state, clip, loop, 0.f);
        return state;
    }
}

TEST_SUITE("Animation playback - time") {
    TEST_CASE("Time advances by dt times speed and a looping clip wraps") {
        const AnimationClipAsset walk = Clip(kWalk, 0.f, 1.f);
        AnimationPlayback::State state = Playing(kWalk);
        AnimationPlayback::Advance(state, &walk, nullptr, 0.25f, nullptr);
        CHECK(state.time == doctest::Approx(0.25f));
        state.speed = 2.f;
        AnimationPlayback::Advance(state, &walk, nullptr, 0.5f, nullptr);
        CHECK(state.time == doctest::Approx(0.25f)); // 0.25 + 1.0, wrapped
    }

    TEST_CASE("A clip that doesn't loop stops on its last frame") {
        const AnimationClipAsset walk = Clip(kWalk, 0.f, 1.f);
        AnimationPlayback::State state = Playing(kWalk, false);
        AnimationPlayback::Advance(state, &walk, nullptr, 5.f, nullptr);
        CHECK(state.time == doctest::Approx(1.f));
        AnimationPlayback::Advance(state, &walk, nullptr, 1.f, nullptr);
        CHECK(state.time == doctest::Approx(1.f));
    }

    TEST_CASE("Speed 0 and negative speeds stand still and a bad dt is ignored") {
        const AnimationClipAsset walk = Clip(kWalk, 0.f, 1.f);
        AnimationPlayback::State state = Playing(kWalk);
        AnimationPlayback::Advance(state, &walk, nullptr, 0.3f, nullptr);
        for (const float speed: {0.f, -1.f, NAN}) {
            state.speed = speed;
            AnimationPlayback::Advance(state, &walk, nullptr, 0.5f, nullptr);
            CHECK(state.time == doctest::Approx(0.3f));
        }
        state.speed = 1.f;
        AnimationPlayback::Advance(state, &walk, nullptr, -1.f, nullptr);
        AnimationPlayback::Advance(state, &walk, nullptr, INFINITY, nullptr);
        CHECK(state.time == doctest::Approx(0.3f));
    }

    TEST_CASE("A clip that isn't loaded yet waits at its start") {
        AnimationPlayback::State state = Playing(kWalk);
        AnimationPlayback::Advance(state, nullptr, nullptr, 0.5f, nullptr);
        CHECK(state.time == 0.f);
        CHECK_FALSE(state.started);

        const AnimationClipAsset run = Clip(kRun, 0.f, 1.f); // the wrong clip's data
        AnimationPlayback::Advance(state, &run, nullptr, 0.5f, nullptr);
        CHECK(state.time == 0.f);
    }

    TEST_CASE("Playing the same clip again doesn't restart it") {
        const AnimationClipAsset walk = Clip(kWalk, 0.f, 1.f);
        AnimationPlayback::State state = Playing(kWalk);
        AnimationPlayback::Advance(state, &walk, nullptr, 0.4f, nullptr);
        CHECK_FALSE(AnimationPlayback::Play(state, kWalk, false, 0.2f));
        CHECK(state.time == doctest::Approx(0.4f));
        CHECK_FALSE(state.loop);
        CHECK_FALSE(state.fadingOut.IsValid());
    }
}

TEST_SUITE("Animation playback - notifies") {
    TEST_CASE("A notify fires once as playback passes it, in small or large steps") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.5f, "Hit"}});
        for (const float dt: {1.f / 60.f, 1.f / 30.f, 0.1f, 0.25f, 0.5f}) {
            CAPTURE(dt);
            AnimationPlayback::State state = Playing(kWalk, false);
            std::vector<float> steps(static_cast<size_t>(std::ceil(0.9f / dt)), dt);
            CHECK(Count(Run(state, clip, steps), "Hit") == 1);
        }
    }

    TEST_CASE("A notify exactly on an update boundary fires once") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.5f, "Hit"}});
        AnimationPlayback::State state = Playing(kWalk, false);
        const auto fired = Run(state, clip, {0.25f, 0.25f, 0.25f, 0.25f}); // the second update ends at exactly 0.5
        CHECK(Count(fired, "Hit") == 1);
    }

    TEST_CASE("Notifies at the start and the end of a clip that plays once") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.f, "Start"}, {1.f, "End"}});
        AnimationPlayback::State state = Playing(kWalk, false);
        const auto fired = Run(state, clip, {0.3f, 0.3f, 0.3f, 0.3f, 0.3f, 0.3f});
        CHECK(Count(fired, "Start") == 1);
        CHECK(Count(fired, "End") == 1);
        CHECK(fired.front() == NoxNotifyHash("Start"));
        CHECK(fired.back() == NoxNotifyHash("End"));
    }

    TEST_CASE("A time-0 notify fires once, on the first update that moves time") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.f, "Start"}});
        AnimationPlayback::State state = Playing(kWalk);
        CHECK(Run(state, clip, {0.f, 0.f}).empty()); // dt 0: nothing yet
        CHECK(Count(Run(state, clip, {0.1f}), "Start") == 1);
        CHECK(Count(Run(state, clip, {0.f, 0.1f}), "Start") == 0); // not again
    }

    TEST_CASE("A looping clip fires its notifies once per pass") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.f, "Step"}, {0.5f, "Hit"}, {1.f, "End"}});
        AnimationPlayback::State state = Playing(kWalk);
        std::vector<float> steps(12, 0.25f); // three passes, ending exactly at a wrap (exact in binary)
        const auto fired = Run(state, clip, steps);
        CHECK(Count(fired, "Hit") == 3);
        // Time 0 of passes 1, 2 and 3, and the end of passes 1, 2 and 3 (the last update ends exactly on it)
        CHECK(Count(fired, "Step") == 3);
        CHECK(Count(fired, "End") == 3);
    }

    TEST_CASE("A looping clip's notify on its last frame fires once per pass, whatever the step size") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{1.f, "Footstep"}});
        for (const float dt: {1.f / 60.f, 1.f / 30.f, 0.1f, 0.25f, 0.3f, 0.5f}) {
            CAPTURE(dt);
            AnimationPlayback::State state = Playing(kWalk);
            // About 3.5 passes: past the end of pass 3, well short of the end of pass 4
            std::vector<float> steps(static_cast<size_t>(3.5f / dt), dt);
            CHECK(Count(Run(state, clip, steps), "Footstep") == 3);
        }
    }

    TEST_CASE("A large dt fires the last-frame notify once per pass covered") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{1.f, "Footstep"}});
        AnimationPlayback::State state = Playing(kWalk);
        CHECK(Count(Run(state, clip, {2.75f}), "Footstep") == 2); // ends of passes 1 and 2
        CHECK(Count(Run(state, clip, {0.25f}), "Footstep") == 1); // 2.75 -> 3.0: the end of pass 3
        CHECK(Count(Run(state, clip, {0.1f}), "Footstep") == 0);  // not again at the start of pass 4
    }

    TEST_CASE("The last-frame notify and a time-0 notify alternate, never doubled") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.f, "Start"}, {1.f, "End"}});
        AnimationPlayback::State state = Playing(kWalk);
        const auto fired = Run(state, clip, std::vector<float>(8, 0.25f)); // exactly two passes
        CHECK(fired == std::vector<uint32_t>{NoxNotifyHash("Start"), NoxNotifyHash("End"),
                                             NoxNotifyHash("Start"), NoxNotifyHash("End")});
    }

    TEST_CASE("A large dt covering several passes fires every pass's notifies, up to the limit") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.5f, "Hit"}});
        {
            AnimationPlayback::State state = Playing(kWalk);
            CHECK(Count(Run(state, clip, {2.7f}), "Hit") == 3); // passes at 0.5, 1.5, 2.5
            CHECK(state.time == doctest::Approx(0.7f));
        }
        {
            AnimationPlayback::State state = Playing(kWalk);
            const auto fired = Run(state, clip, {100.25f}); // a 100 s hitch
            CHECK(Count(fired, "Hit") == AnimationPlayback::kMaxPassesPerUpdate);
            CHECK(state.time == doctest::Approx(0.25f));
        }
    }

    TEST_CASE("Speed 0 fires nothing and speed scales which notifies an update reaches") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.5f, "Hit"}});
        AnimationPlayback::State state = Playing(kWalk);
        Run(state, clip, {0.1f});
        state.speed = 0.f;
        CHECK(Run(state, clip, {1.f, 1.f, 1.f}).empty());
        state.speed = 4.f;
        CHECK(Count(Run(state, clip, {0.11f}), "Hit") == 1); // 0.1 -> 0.54 at 4x
    }

    TEST_CASE("A fired notify names its clip and time") {
        const AnimationClipAsset clip = Clip(kWalk, 0.f, 1.f, {{0.5f, "Hit"}});
        AnimationPlayback::State state = Playing(kWalk);
        std::vector<FiredNotify> fired;
        AnimationPlayback::Advance(state, &clip, nullptr, 0.6f, &fired);
        REQUIRE(fired.size() == 1);
        CHECK(fired[0].clip == kWalk);
        CHECK(fired[0].time == doctest::Approx(0.5f));
    }

    TEST_CASE("Only the clip fading in fires notifies") {
        const AnimationClipAsset walk = Clip(kWalk, 0.f, 1.f, {{0.5f, "WalkStep"}});
        const AnimationClipAsset run = Clip(kRun, 0.f, 1.f, {{0.9f, "RunStep"}});
        AnimationPlayback::State state = Playing(kWalk);
        AnimationPlayback::Advance(state, &walk, nullptr, 0.3f, nullptr);
        AnimationPlayback::Play(state, kRun, true, 0.5f);
        std::vector<FiredNotify> fired;
        AnimationPlayback::Advance(state, &run, &walk, 0.4f, &fired); // walk passes 0.5 while fading out
        CHECK(fired.empty());
    }
}

TEST_SUITE("Animation playback - crossfade and poses") {
    TEST_CASE("A crossfade's weight goes from 0 to 1 over its time, in real time") {
        const AnimationClipAsset walk = Clip(kWalk, 0.f, 1.f);
        const AnimationClipAsset run = Clip(kRun, 0.f, 1.f);
        AnimationPlayback::State state = Playing(kWalk);
        AnimationPlayback::Advance(state, &walk, nullptr, 0.3f, nullptr);

        CHECK(AnimationPlayback::Play(state, kRun, true, 0.4f));
        CHECK(state.fadingOut == kWalk);
        CHECK(state.fadingOutTime == doctest::Approx(0.3f));
        CHECK(state.time == 0.f);
        CHECK(AnimationPlayback::FadeWeight(state) == 0.f);

        state.speed = 0.5f; // the fade still takes 0.4 s of real time
        AnimationPlayback::Advance(state, &run, &walk, 0.1f, nullptr);
        CHECK(AnimationPlayback::FadeWeight(state) == doctest::Approx(0.25f));
        CHECK(state.fadingOutTime == doctest::Approx(0.35f)); // the old clip keeps playing underneath
        AnimationPlayback::Advance(state, &run, &walk, 0.3f, nullptr);
        CHECK(AnimationPlayback::FadeWeight(state) == 1.f);
        CHECK_FALSE(state.fadingOut.IsValid()); // done
    }

    TEST_CASE("No crossfade time, or nothing playing, switches at once") {
        AnimationPlayback::State state;
        AnimationPlayback::Play(state, kWalk, true, 0.5f); // nothing was playing
        CHECK_FALSE(state.fadingOut.IsValid());
        AnimationPlayback::Play(state, kRun, true, 0.f);
        CHECK_FALSE(state.fadingOut.IsValid());
        CHECK(state.clip == kRun);
        AnimationPlayback::Play(state, INVALID_ASSET, true, 0.5f); // stop: no fade to nothing
        CHECK_FALSE(state.clip.IsValid());
        CHECK_FALSE(state.fadingOut.IsValid());
    }

    TEST_CASE("The pose blends from the old clip to the new one") {
        const SkeletonAsset skeleton = Skeleton();
        const AnimationClipAsset walk = Clip(kWalk, 0.f, 0.f); // x = 0 throughout
        const AnimationClipAsset run = Clip(kRun, 4.f, 4.f); // x = 4 throughout
        AnimationPlayback::State state = Playing(kWalk);
        AnimationPoses poses;
        std::vector<NoxJointPose> scratch;

        AnimationPlayback::Play(state, kRun, true, 1.f);
        AnimationPlayback::Advance(state, &run, &walk, 0.25f, nullptr);
        EntityPose& pose = poses.Acquire(7, skeleton);
        AnimationPlayback::BuildPose(state, &run, &walk, skeleton, pose, scratch);
        CHECK(pose.local[0].translation[0] == doctest::Approx(1.f)); // a quarter of the way to 4
        CHECK(pose.model[0].m[3][0] == doctest::Approx(1.f));
        CHECK(pose.skinning[0].m[3][0] == doctest::Approx(1.f));

        // Both clips' bounds while fading
        REQUIRE(pose.hasBounds);
        CHECK(pose.boundsMin[0] == doctest::Approx(-0.5f));
        CHECK(pose.boundsMax[0] == doctest::Approx(4.5f));

        AnimationPlayback::Advance(state, &run, &walk, 1.f, nullptr);
        AnimationPlayback::BuildPose(state, &run, &walk, skeleton, pose, scratch);
        CHECK(pose.local[0].translation[0] == doctest::Approx(4.f));
        CHECK(pose.boundsMin[0] == doctest::Approx(3.5f)); // only the run's now
    }

    TEST_CASE("No clip, a clip not loaded, or one for another skeleton: the rest pose") {
        const SkeletonAsset skeleton = Skeleton();
        AnimationPoses poses;
        std::vector<NoxJointPose> scratch;
        EntityPose& pose = poses.Acquire(1, skeleton);

        AnimationPlayback::State none;
        AnimationPlayback::BuildPose(none, nullptr, nullptr, skeleton, pose, scratch);
        CHECK(pose.local[0].translation[0] == doctest::Approx(9.f));
        CHECK_FALSE(pose.hasBounds);

        AnimationPlayback::State state = Playing(kWalk);
        AnimationPlayback::BuildPose(state, nullptr, nullptr, skeleton, pose, scratch);
        CHECK(pose.local[0].translation[0] == doctest::Approx(9.f));

        AnimationClipAsset other = Clip(kWalk, 2.f, 2.f);
        other.skeleton = AssetID{5, 5};
        AnimationPlayback::BuildPose(state, &other, nullptr, skeleton, pose, scratch);
        CHECK(pose.local[0].translation[0] == doctest::Approx(9.f));
    }

    TEST_CASE("AnimationPoses keeps one pose per entity, sized to its skeleton") {
        SkeletonAsset skeleton = Skeleton();
        AnimationPoses poses;
        poses.Acquire(1, skeleton);
        skeleton.joints.resize(3);
        EntityPose& two = poses.Acquire(2, skeleton);
        CHECK(two.skinning.size() == 3);
        CHECK(poses.Count() == 2);
        REQUIRE(poses.Find(1));
        CHECK(poses.Find(1)->skinning.size() == 1);
        CHECK(poses.Find(3) == nullptr);
        poses.Remove(1);
        CHECK(poses.Find(1) == nullptr);
        poses.Clear();
        CHECK(poses.Count() == 0);
    }
}