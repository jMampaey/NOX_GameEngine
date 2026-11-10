#include "animation_pose.hpp"
#include "anim_math.hpp"

#include <algorithm>
#include <cmath>

namespace AnimationPose {
    namespace {
        vec3 V3(const float v[3]) { return {v[0], v[1], v[2]}; }
        vec4 V4(const float v[4]) { return {v[0], v[1], v[2], v[3]}; }

        void Store(const vec3& v, float out[3]) {
            out[0] = v.x;
            out[1] = v.y;
            out[2] = v.z;
        }

        void Store(const vec4& v, float out[4]) {
            out[0] = v.x;
            out[1] = v.y;
            out[2] = v.z;
            out[3] = v.w;
        }

        NoxJointPose Mix(const NoxJointPose& a, const NoxJointPose& b, const float t) {
            NoxJointPose out{};
            Store(Math::Lerp(V3(a.translation), V3(b.translation), t), out.translation);
            Store(Math::QuatNlerp(V4(a.rotation), V4(b.rotation), t), out.rotation);
            Store(Math::Lerp(V3(a.scale), V3(b.scale), t), out.scale);
            return out;
        }
    }

    float ClipTime(const AnimationClipAsset& clip, const float time, const bool loop) {
        const float duration = clip.duration;
        if (!std::isfinite(time) || !(duration > 0.f)) return 0.f;
        if (!loop) return std::clamp(time, 0.f, duration);
        float t = std::fmod(time, duration);
        if (t < 0.f) t += duration;
        return t < duration ? t : 0.f; // fmod rounding can land exactly on the end
    }

    void Sample(const AnimationClipAsset& clip, const float time, const bool loop, NoxJointPose* out) {
        if (!out || clip.frameCount == 0 || clip.jointCount == 0) return;
        const uint32_t joints = clip.jointCount;
        if (clip.frameCount == 1 || !(clip.duration > 0.f)) {
            std::copy_n(clip.Frame(0), joints, out);
            return;
        }

        // Evenly spaced frames: position along the clip in frames
        const auto  intervals = static_cast<float>(clip.frameCount - 1);
        const float position  = ClipTime(clip, time, loop) / clip.duration * intervals;
        const auto  frame     = std::min(static_cast<uint32_t>(position), clip.frameCount - 2);
        const float t         = std::clamp(position - static_cast<float>(frame), 0.f, 1.f);

        const NoxJointPose* a = clip.Frame(frame);
        const NoxJointPose* b = clip.Frame(frame + 1);
        if (t == 0.f) {
            std::copy_n(a, joints, out);
            return;
        }
        if (t == 1.f) {
            std::copy_n(b, joints, out);
            return;
        }
        for (uint32_t j = 0; j < joints; ++j) out[j] = Mix(a[j], b[j], t);
    }

    void Blend(const NoxJointPose* a, const NoxJointPose* b, const uint32_t count, const float weight,
               NoxJointPose* out) {
        if (!a || !b || !out) return;
        const float w = std::isfinite(weight) ? std::clamp(weight, 0.f, 1.f) : 0.f;
        for (uint32_t j = 0; j < count; ++j) out[j] = Mix(a[j], b[j], w);
    }

    void RestPose(const SkeletonAsset& skeleton, NoxJointPose* out) {
        if (!out) return;
        for (size_t j = 0; j < skeleton.joints.size(); ++j) {
            const NoxJoint& joint = skeleton.joints[j];
            NoxJointPose&   pose  = out[j];
            std::copy_n(joint.translation, 3, pose.translation);
            std::copy_n(joint.rotation, 4, pose.rotation);
            std::copy_n(joint.scale, 3, pose.scale);
        }
    }

    void LocalToModel(const SkeletonAsset& skeleton, const NoxJointPose* local, mat4* model) {
        if (!local || !model) return;
        for (size_t j = 0; j < skeleton.joints.size(); ++j) {
            const NoxJointPose& pose   = local[j];
            const mat4          matrix = Math::ComposeTRS(V3(pose.translation), V4(pose.rotation), V3(pose.scale));
            const int32_t       parent = skeleton.joints[j].parent;
            model[j] = parent < 0 ? matrix : Math::MatMul(matrix, model[static_cast<size_t>(parent)]);
        }
    }

    void ModelToSkinning(const SkeletonAsset& skeleton, const mat4* model, mat4* skinning) {
        if (!model || !skinning) return;
        for (size_t j = 0; j < skeleton.joints.size(); ++j) {
            mat4 inverseBind;
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) inverseBind.m[r][c] = skeleton.joints[j].inverseBind[r * 4 + c];
            skinning[j] = Math::MatMul(inverseBind, model[j]); // a temporary: safe when skinning == model
        }
    }

    bool Fits(const AnimationClipAsset& clip, const SkeletonAsset& skeleton) {
        if (clip.jointCount == 0 || clip.jointCount != skeleton.joints.size()) return false;
        return !clip.skeleton.IsValid() || !skeleton.id.IsValid() || clip.skeleton == skeleton.id;
    }

} // namespace AnimationPose