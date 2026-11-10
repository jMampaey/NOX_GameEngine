#include "anim_cook.hpp"

#include "anim_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace {

    void SetError(std::string* error, std::string text) {
        if (error) *error = std::move(text);
    }

    bool ValidScale(const float scale) { return std::isfinite(scale) && scale > 0.f; }

    vec3 ToVec3(const float v[3]) { return {v[0], v[1], v[2]}; }
    vec4 ToVec4(const float v[4]) { return {v[0], v[1], v[2], v[3]}; }

    NoxJointPose MakePose(const vec3& t, const vec4& r, const vec3& s) {
        NoxJointPose pose{};
        pose.translation[0] = t.x;
        pose.translation[1] = t.y;
        pose.translation[2] = t.z;
        pose.rotation[0]    = r.x;
        pose.rotation[1]    = r.y;
        pose.rotation[2]    = r.z;
        pose.rotation[3]    = r.w;
        pose.scale[0]       = s.x;
        pose.scale[1]       = s.y;
        pose.scale[2]       = s.z;
        return pose;
    }

    mat4 PoseMatrix(const NoxJointPose& pose) {
        return Math::ComposeTRS(ToVec3(pose.translation), ToVec4(pose.rotation), ToVec3(pose.scale));
    }

    // A root joint's local pose with everything above the skeleton baked in:
    // local * rootTransform * Scale(s)
    NoxJointPose BakeRoot(const vec3& t, const vec4& r, const vec3& s, const mat4& above) {
        const mat4 baked = Math::MatMul(Math::ComposeTRS(t, r, s), above);
        vec3       bt, bs;
        vec4       br;
        Math::DecomposeTRSQuat(baked, &bt, &br, &bs);
        return MakePose(bt, br, bs);
    }

    mat4 AboveSkeleton(const ImportedSkin& skin, const float scale) {
        return Math::MatMul(skin.rootTransform, Math::Scale({scale, scale, scale}));
    }

    bool ParentsFirst(const ImportedSkin& skin) {
        for (size_t i = 0; i < skin.joints.size(); ++i)
            if (skin.joints[i].parent < -1 || skin.joints[i].parent >= static_cast<int32_t>(i)) return false;
        return true;
    }

    // ── Channel sampling ───────────────────────────────────────────────────

    // The channel's value at time t (`components` floats into out)
    void SampleChannel(const ImportedChannel& ch, const float t, float* out) {
        const uint32_t n         = ch.Components();
        const size_t   keys      = ch.times.size();
        const bool     cubic     = ch.interpolation == ImportedInterpolation::CubicSpline;
        const size_t   stride    = cubic ? 3u * n : n;      // floats per key
        const size_t   valueAt   = cubic ? n : 0u;          // the value inside a key (after the in-tangent)
        auto           value     = [&](const size_t k) { return &ch.values[k * stride + valueAt]; };

        if (t <= ch.times.front() || keys == 1) {
            std::copy_n(value(0), n, out);
            return;
        }
        if (t >= ch.times.back()) {
            std::copy_n(value(keys - 1), n, out);
            return;
        }
        // Last key at or before t
        const size_t k  = static_cast<size_t>(std::upper_bound(ch.times.begin(), ch.times.end(), t) - ch.times.begin()) - 1;
        const float  t0 = ch.times[k], t1 = ch.times[k + 1];
        const float  dt = t1 - t0;
        const float  u  = dt > 0.f ? (t - t0) / dt : 1.f;

        switch (ch.interpolation) {
            case ImportedInterpolation::Step:
                std::copy_n(value(k), n, out);
                break;
            case ImportedInterpolation::Linear:
                if (ch.path == ImportedChannelPath::Rotation) {
                    const vec4 q = Math::QuatSlerp(Math::QuatNormalize(ToVec4(value(k))),
                                                   Math::QuatNormalize(ToVec4(value(k + 1))), u);
                    out[0] = q.x;
                    out[1] = q.y;
                    out[2] = q.z;
                    out[3] = q.w;
                } else {
                    for (uint32_t c = 0; c < n; ++c) out[c] = Math::Lerp(value(k)[c], value(k + 1)[c], u);
                }
                break;
            case ImportedInterpolation::CubicSpline: {
                // glTF Hermite: v_k, out-tangent b_k, in-tangent a_k+1, v_k+1
                const float* outTangent = &ch.values[k * stride + 2u * n];
                const float* inTangent  = &ch.values[(k + 1) * stride];
                const float  u2 = u * u, u3 = u2 * u;
                const float  h00 = 2.f * u3 - 3.f * u2 + 1.f;
                const float  h10 = u3 - 2.f * u2 + u;
                const float  h01 = -2.f * u3 + 3.f * u2;
                const float  h11 = u3 - u2;
                for (uint32_t c = 0; c < n; ++c)
                    out[c] = h00 * value(k)[c] + h10 * dt * outTangent[c] + h01 * value(k + 1)[c] + h11 * dt * inTangent[c];
                if (ch.path == ImportedChannelPath::Rotation) {
                    const vec4 q = Math::QuatNormalize(ToVec4(out));
                    out[0] = q.x;
                    out[1] = q.y;
                    out[2] = q.z;
                    out[3] = q.w;
                }
                break;
            }
        }
    }

    void CopyName(char* dst, const size_t size, const std::string& name) {
        std::memset(dst, 0, size);
        std::memcpy(dst, name.data(), std::min(name.size(), size - 1));
    }
}

// ── Skeleton ───────────────────────────────────────────────────────────────

bool BuildSkeleton(const ImportedSkin& skin, const float scale, SkeletonData* out, std::string* error) {
    if (!out) return false;
    if (!ValidScale(scale)) {
        SetError(error, "the import scale is not finite and positive");
        return false;
    }
    if (skin.joints.empty()) {
        SetError(error, "has no joints");
        return false;
    }
    if (skin.joints.size() > NOX_SKEL_MAX_JOINTS) {
        SetError(error, "has " + std::to_string(skin.joints.size()) + " joints, at most " +
                            std::to_string(NOX_SKEL_MAX_JOINTS) + " are supported");
        return false;
    }
    if (!ParentsFirst(skin)) {
        SetError(error, "its joints are not in parents-first order");
        return false;
    }

    const mat4 above      = AboveSkeleton(skin, scale);
    const mat4 unscale    = Math::Scale({1.f / scale, 1.f / scale, 1.f / scale});
    SkeletonData data;
    data.joints.resize(skin.joints.size());
    for (size_t i = 0; i < skin.joints.size(); ++i) {
        const ImportedJoint& in = skin.joints[i];
        NoxJoint&            j  = data.joints[i];
        j = NoxJoint{};
        CopyName(j.name, sizeof(j.name), in.name);
        j.parent = in.parent;

        const NoxJointPose rest = in.parent < 0 ? BakeRoot(in.translation, in.rotation, in.scale, above)
                                                : MakePose(in.translation, Math::QuatNormalize(in.rotation), in.scale);
        std::memcpy(j.translation, rest.translation, sizeof(j.translation));
        std::memcpy(j.rotation, rest.rotation, sizeof(j.rotation));
        std::memcpy(j.scale, rest.scale, sizeof(j.scale));

        // Model space is scaled by `scale`: p' * S^-1 * IBM * (W * S) == p * IBM * W * S
        const mat4 ibm = Math::MatMul(unscale, in.inverseBind);
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) j.inverseBind[r * 4 + c] = ibm.m[r][c];
    }

    *out = std::move(data);
    return true;
}

std::vector<NoxJointPose> RestPose(const SkeletonData& skeleton) {
    std::vector<NoxJointPose> pose(skeleton.joints.size());
    for (size_t i = 0; i < pose.size(); ++i) {
        const NoxJoint& j = skeleton.joints[i];
        pose[i]           = MakePose(ToVec3(j.translation), ToVec4(j.rotation), ToVec3(j.scale));
    }
    return pose;
}

void ComputeModelPose(const SkeletonData& skeleton, const NoxJointPose* pose, mat4* model) {
    for (size_t i = 0; i < skeleton.joints.size(); ++i) {
        const mat4    local  = PoseMatrix(pose[i]);
        const int32_t parent = skeleton.joints[i].parent;
        model[i] = parent < 0 ? local : Math::MatMul(local, model[static_cast<size_t>(parent)]);
    }
}

// ── Clips ──────────────────────────────────────────────────────────────────

bool ResampleClip(const ImportedAnimation& animation, const ImportedSkin& skin, const float scale, ClipData* out,
                  std::string* error) {
    if (!out) return false;
    if (!ValidScale(scale)) {
        SetError(error, "the import scale is not finite and positive");
        return false;
    }
    if (skin.joints.empty() || skin.joints.size() > NOX_SKEL_MAX_JOINTS || !ParentsFirst(skin)) {
        SetError(error, "its skeleton is not valid");
        return false;
    }

    const float duration = std::max(0.f, animation.end - animation.start);
    const float frames   = std::ceil(duration * NOX_ANIM_FRAME_RATE - 1e-3f); // intervals; 0 for a still pose
    if (!std::isfinite(frames) || frames + 1.f > static_cast<float>(NOX_ANIM_MAX_FRAMES)) {
        SetError(error, "is longer than " + std::to_string(NOX_ANIM_MAX_FRAMES) + " frames");
        return false;
    }
    const uint32_t intervals  = frames > 0.f ? static_cast<uint32_t>(frames) : 0u;
    const uint32_t frameCount = intervals + 1u;
    const auto     jointCount = static_cast<uint32_t>(skin.joints.size());

    // Which channels drive which joint
    std::unordered_map<uint32_t, uint32_t> jointOfNode;
    for (uint32_t j = 0; j < jointCount; ++j) jointOfNode.emplace(skin.joints[j].node, j);
    struct JointChannels {
        const ImportedChannel* t = nullptr;
        const ImportedChannel* r = nullptr;
        const ImportedChannel* s = nullptr;
    };
    std::vector<JointChannels> channels(jointCount);
    for (const ImportedChannel& ch : animation.channels) {
        const auto it = jointOfNode.find(ch.node);
        if (it == jointOfNode.end() || ch.times.empty()) continue;
        JointChannels& jc = channels[it->second];
        switch (ch.path) {
            case ImportedChannelPath::Translation: jc.t = &ch; break;
            case ImportedChannelPath::Rotation:    jc.r = &ch; break;
            case ImportedChannelPath::Scale:       jc.s = &ch; break;
        }
    }

    const mat4 above = AboveSkeleton(skin, scale);
    ClipData   clip;
    clip.jointCount = jointCount;
    clip.frameCount = frameCount;
    clip.duration   = intervals > 0 ? duration : 0.f;
    clip.poses.resize(static_cast<size_t>(frameCount) * jointCount);

    for (uint32_t f = 0; f < frameCount; ++f) {
        // Evenly spaced; the last frame lands exactly on the clip's end
        const float t = animation.start +
                        (intervals > 0 ? duration * static_cast<float>(f) / static_cast<float>(intervals) : 0.f);
        for (uint32_t j = 0; j < jointCount; ++j) {
            const ImportedJoint& joint = skin.joints[j];
            float tr[3] = {joint.translation.x, joint.translation.y, joint.translation.z};
            float ro[4] = {joint.rotation.x, joint.rotation.y, joint.rotation.z, joint.rotation.w};
            float sc[3] = {joint.scale.x, joint.scale.y, joint.scale.z};
            if (channels[j].t) SampleChannel(*channels[j].t, t, tr);
            if (channels[j].r) SampleChannel(*channels[j].r, t, ro);
            if (channels[j].s) SampleChannel(*channels[j].s, t, sc);

            const vec4 rotation = Math::QuatNormalize(ToVec4(ro));
            clip.poses[static_cast<size_t>(f) * jointCount + j] =
                joint.parent < 0 ? BakeRoot(ToVec3(tr), rotation, ToVec3(sc), above)
                                 : MakePose(ToVec3(tr), rotation, ToVec3(sc));
        }
    }

    *out = std::move(clip);
    return true;
}

int32_t ClipSkin(const ImportedScene& scene, const ImportedAnimation& animation) {
    int32_t  best      = -1;
    uint32_t bestCount = 0;
    for (size_t s = 0; s < scene.skins.size(); ++s) {
        std::unordered_map<uint32_t, bool> isJoint;
        for (const ImportedJoint& joint : scene.skins[s].joints) isJoint.emplace(joint.node, true);
        uint32_t count = 0;
        for (const ImportedChannel& ch : animation.channels)
            if (isJoint.find(ch.node) != isJoint.end()) ++count;
        if (count > bestCount) {
            best      = static_cast<int32_t>(s);
            bestCount = count;
        }
    }
    return best;
}

void ComputeClipBounds(const SkeletonData& skeleton, const std::vector<const ImportedMesh*>& meshes, const float scale,
                       ClipData* clip) {
    if (!clip) return;
    for (int c = 0; c < 3; ++c) clip->boundsMin[c] = clip->boundsMax[c] = 0.f;
    const size_t jointCount = skeleton.joints.size();
    if (jointCount == 0 || clip->jointCount != jointCount || clip->poses.size() != clip->frameCount * jointCount) return;

    std::vector<mat4> inverseBind(jointCount), model(jointCount), skinning(jointCount);
    for (size_t j = 0; j < jointCount; ++j)
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c) inverseBind[j].m[r][c] = skeleton.joints[j].inverseBind[r * 4 + c];

    bool any = false;
    vec3 lo, hi;
    for (uint32_t f = 0; f < clip->frameCount; ++f) {
        ComputeModelPose(skeleton, &clip->poses[static_cast<size_t>(f) * jointCount], model.data());
        for (size_t j = 0; j < jointCount; ++j) skinning[j] = Math::MatMul(inverseBind[j], model[j]);

        for (const ImportedMesh* mesh : meshes) {
            if (!mesh) continue;
            for (const ImportedPrimitive& p : mesh->primitives) {
                for (size_t v = 0; v < p.vertices.size(); ++v) {
                    const vec3 rest = ToVec3(p.vertices[v].position) * scale;
                    vec3       skinned;
                    if (v < p.skin.size()) {
                        const ImportedSkinWeights& w = p.skin[v];
                        for (int k = 0; k < 4; ++k)
                            if (w.weights[k] > 0.f && w.joints[k] < jointCount)
                                skinned += Math::TransformPoint(rest, skinning[w.joints[k]]) * w.weights[k];
                    } else {
                        skinned = rest;
                    }
                    if (!any) {
                        lo = hi = skinned;
                        any     = true;
                    } else {
                        lo = {std::min(lo.x, skinned.x), std::min(lo.y, skinned.y), std::min(lo.z, skinned.z)};
                        hi = {std::max(hi.x, skinned.x), std::max(hi.y, skinned.y), std::max(hi.z, skinned.z)};
                    }
                }
            }
        }
    }
    if (!any) return;
    clip->boundsMin[0] = lo.x;
    clip->boundsMin[1] = lo.y;
    clip->boundsMin[2] = lo.z;
    clip->boundsMax[0] = hi.x;
    clip->boundsMax[1] = hi.y;
    clip->boundsMax[2] = hi.z;
}

// ── Writers ────────────────────────────────────────────────────────────────

bool WriteNoxSkel(const char* dst, const AssetID id, const SkeletonData& skeleton) {
    const auto count = static_cast<uint32_t>(skeleton.joints.size());
    if (!dst || !IsValidJointTable(skeleton.joints.data(), count)) return false;

    NoxSkelHeader header{};
    header.magic      = NOX_SKEL_MAGIC;
    header.version    = NOX_SKEL_VERSION;
    header.id         = id;
    header.jointCount = count;

    FILE* f = nullptr;
    if (fopen_s(&f, dst, "wb") != 0 || !f) return false;
    bool ok = fwrite(&header, sizeof(header), 1, f) == 1;
    ok = ok && fwrite(skeleton.joints.data(), sizeof(NoxJoint), count, f) == count;
    return fclose(f) == 0 && ok;
}

bool WriteNoxAnim(const char* dst, const AssetID id, const AssetID skeleton, const ClipData& clip,
                  const std::vector<NoxAnimNotify>& notifies) {
    if (!dst || clip.jointCount == 0 || clip.jointCount > NOX_SKEL_MAX_JOINTS || clip.frameCount == 0 ||
        clip.frameCount > NOX_ANIM_MAX_FRAMES || clip.poses.size() != static_cast<size_t>(clip.frameCount) * clip.jointCount ||
        notifies.size() > NOX_ANIM_MAX_NOTIFIES || !std::isfinite(clip.duration) || clip.duration < 0.f ||
        (clip.frameCount == 1) != (clip.duration == 0.f))
        return false;
    for (size_t i = 0; i < notifies.size(); ++i) {
        const float t = notifies[i].time;
        if (!(t >= 0.f && t <= clip.duration) || (i > 0 && t < notifies[i - 1].time)) return false;
    }

    NoxAnimHeader header{};
    header.magic       = NOX_ANIM_MAGIC;
    header.version     = NOX_ANIM_VERSION;
    header.id          = id;
    header.skeleton    = skeleton;
    header.jointCount  = clip.jointCount;
    header.frameCount  = clip.frameCount;
    header.duration    = clip.duration;
    header.frameRate   = clip.frameCount > 1 ? static_cast<float>(clip.frameCount - 1) / clip.duration : 0.f;
    header.notifyCount = static_cast<uint32_t>(notifies.size());
    std::memcpy(header.boundsMin, clip.boundsMin, sizeof(header.boundsMin));
    std::memcpy(header.boundsMax, clip.boundsMax, sizeof(header.boundsMax));

    FILE* f = nullptr;
    if (fopen_s(&f, dst, "wb") != 0 || !f) return false;
    bool ok = fwrite(&header, sizeof(header), 1, f) == 1;
    ok = ok && (notifies.empty() || fwrite(notifies.data(), sizeof(NoxAnimNotify), notifies.size(), f) == notifies.size());
    ok = ok && fwrite(clip.poses.data(), sizeof(NoxJointPose), clip.poses.size(), f) == clip.poses.size();
    return fclose(f) == 0 && ok;
}