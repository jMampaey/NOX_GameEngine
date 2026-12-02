#include "animation_playback.hpp"
#include "animation_pose.hpp"

#include <algorithm>
#include <cmath>

// ── AnimationPoses ─────────────────────────────────────────────────────────

EntityPose& AnimationPoses::Acquire(const EntityID entity, const SkeletonAsset& skeleton) {
    EntityPose&  pose  = m_poses[entity];
    const size_t count = skeleton.joints.size();
    pose.skeleton      = skeleton.id;
    pose.local.resize(count);
    pose.model.resize(count);
    pose.skinning.resize(count);
    return pose;
}

const EntityPose* AnimationPoses::Find(const EntityID entity) const {
    const auto it = m_poses.find(entity);
    return it == m_poses.end() ? nullptr : &it->second;
}

// ── AnimationPlayback ──────────────────────────────────────────────────────

namespace AnimationPlayback {
    namespace {
        float SafeSpeed(const float speed) { return std::isfinite(speed) && speed > 0.f ? speed : 0.f; }

        // Notifies with a <= time < b (or <= b when `includeEnd`), in clip order
        void Fire(const AnimationClipAsset& clip, const float a, const float b, const bool includeEnd,
                  std::vector<FiredNotify>* out) {
            if (!out) return;
            for (const NoxAnimNotify& n : clip.notifies)
                if (n.time >= a && (n.time < b || (includeEnd && n.time == b)))
                    out->push_back({clip.id, n.nameHash, n.time});
        }

        // The fading-out clip's time moves on silently
        float Move(const AnimationClipAsset* clip, const float time, const float step, const bool loop) {
            if (!clip || !(clip->duration > 0.f)) return time;
            const float t = time + step;
            if (!loop) return std::min(t, clip->duration);
            return std::fmod(t, clip->duration);
        }
    }

    bool Play(State& state, const AssetID clip, const bool loop, const float crossfade) {
        if (clip == state.clip) {
            state.loop = loop;
            return false;
        }
        const bool fade = state.clip.IsValid() && clip.IsValid() && std::isfinite(crossfade) && crossfade > 0.f;
        if (fade) {
            state.fadingOut     = state.clip;
            state.fadingOutTime = state.time;
            state.fadingOutLoop = state.loop;
            state.fadeElapsed   = 0.f;
            state.fadeDuration  = crossfade;
        } else {
            state.fadingOut    = INVALID_ASSET;
            state.fadeElapsed  = 0.f;
            state.fadeDuration = 0.f;
        }
        state.clip    = clip;
        state.time    = 0.f;
        state.loop    = loop;
        state.started = false;
        return true;
    }

    float FadeWeight(const State& state) {
        if (!state.fadingOut.IsValid() || !(state.fadeDuration > 0.f)) return 1.f;
        return std::clamp(state.fadeElapsed / state.fadeDuration, 0.f, 1.f);
    }

    void Advance(State& state, const AnimationClipAsset* clip, const AnimationClipAsset* fadingOut, float dt,
                 std::vector<FiredNotify>* notifies) {
        if (!std::isfinite(dt) || dt < 0.f) dt = 0.f;
        const float step = dt * SafeSpeed(state.speed);

        // ── The fade: real time, whatever the speed ────────────────────────
        if (state.fadingOut.IsValid()) {
            state.fadingOutTime = Move(fadingOut, state.fadingOutTime, step, state.fadingOutLoop);
            state.fadeElapsed += dt;
            if (state.fadeElapsed >= state.fadeDuration) {
                state.fadingOut    = INVALID_ASSET;
                state.fadeElapsed  = 0.f;
                state.fadeDuration = 0.f;
            }
        }

        // Not loaded yet: wait at the start, notifies included
        if (!clip || clip->id != state.clip || !state.clip.IsValid()) return;

        // Nothing moves (speed 0, dt 0): nothing fires, and a clip that hasn't
        // started yet keeps its time-0 notifies for the first update that moves
        if (step == 0.f) return;

        const bool  first    = !state.started;
        const float duration = clip->duration;
        state.started        = true;

        // A still pose: its notifies (all at 0) fire once
        if (!(duration > 0.f)) {
            if (first) Fire(*clip, 0.f, 0.f, true, notifies);
            state.time = 0.f;
            return;
        }

        float t = std::clamp(std::isfinite(state.time) ? state.time : 0.f, 0.f, duration);

        // ── A clip that plays once ─────────────────────────────────────────
        if (!state.loop) {
            if (t >= duration && !first) return; // finished: stays on its last frame
            const float end = std::min(t + step, duration);
            Fire(*clip, t, end, end >= duration, notifies);
            state.time = end;
            return;
        }

        // ── A looping clip: pass by pass ───────────────────────────────────
        if (t >= duration) t = 0.f;
        float    remaining = step;
        uint32_t passes    = 0;
        while (remaining > 0.f) {
            const float toEnd = duration - t;
            if (remaining < toEnd) {
                Fire(*clip, t, t + remaining, false, notifies);
                t += remaining;
                break;
            }
            // The wrap: [t, duration] inclusive, so a notify on the last frame fires at the end
            // of this pass. The next pass starts at 0 and never revisits `duration`: once per loop
            Fire(*clip, t, duration, true, notifies);
            remaining -= toEnd;
            t = 0.f;
            if (++passes >= kMaxPassesPerUpdate) remaining = std::fmod(remaining, duration); // a long hitch
        }
        state.time = t < duration ? t : 0.f;
    }

    void BuildPose(const State& state, const AnimationClipAsset* clip, const AnimationClipAsset* fadingOut,
                   const SkeletonAsset& skeleton, EntityPose& pose, std::vector<NoxJointPose>& scratch) {
        const auto count = static_cast<uint32_t>(skeleton.joints.size());
        pose.skeleton    = skeleton.id;
        pose.local.resize(count);
        pose.model.resize(count);
        pose.skinning.resize(count);
        pose.hasBounds = false;
        if (count == 0) return;

        auto usable = [&](const AnimationClipAsset* c, const AssetID wanted) {
            return c && wanted.IsValid() && c->id == wanted && AnimationPose::Fits(*c, skeleton) ? c : nullptr;
        };
        const AnimationClipAsset* in  = usable(clip, state.clip);
        const AnimationClipAsset* out = usable(fadingOut, state.fadingOut);

        auto addBounds = [&](const AnimationClipAsset& c) {
            for (int i = 0; i < 3; ++i) {
                pose.boundsMin[i] = pose.hasBounds ? std::min(pose.boundsMin[i], c.boundsMin[i]) : c.boundsMin[i];
                pose.boundsMax[i] = pose.hasBounds ? std::max(pose.boundsMax[i], c.boundsMax[i]) : c.boundsMax[i];
            }
            pose.hasBounds = true;
        };

        // The clip fading in (or the rest pose) ...
        if (in) {
            AnimationPose::Sample(*in, state.time, state.loop, pose.local.data());
            addBounds(*in);
        } else {
            AnimationPose::RestPose(skeleton, pose.local.data());
        }

        // ... blended over the one fading out
        const float weight = FadeWeight(state);
        if (out && weight < 1.f) {
            scratch.resize(count);
            AnimationPose::Sample(*out, state.fadingOutTime, state.fadingOutLoop, scratch.data());
            AnimationPose::Blend(scratch.data(), pose.local.data(), count, weight, pose.local.data());
            addBounds(*out);
        }

        AnimationPose::LocalToModel(skeleton, pose.local.data(), pose.model.data());
        AnimationPose::ModelToSkinning(skeleton, pose.model.data(), pose.skinning.data());
    }

} // namespace AnimationPlayback