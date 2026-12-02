#include "skeleton_debug.hpp"
#include "anim_math.hpp"

namespace SkeletonDebug {
    uint32_t Collect(IScene* scene, const AnimationPoses& poses, const SkeletonRegistry* skeletons,
                     std::vector<Bone>* bones, std::vector<vec3>* joints) {
        if (bones) bones->clear();
        if (joints) joints->clear();
        if (!scene || !skeletons) return 0;

        uint32_t drawn = 0;
        poses.ForEach([&](const EntityID entity, const EntityPose& pose) {
            const SkeletonAsset* skeleton = skeletons->Get(pose.skeleton);
            if (!skeleton || skeleton->joints.size() != pose.model.size()) return;

            mat4 world;
            scene->GetWorldTransform(entity, &world);

            // Joints are parents first, so a parent's position is always known
            // by the time its children need it
            const size_t count = pose.model.size();
            std::vector<vec3> positions(count);
            std::vector<bool> hasChild(count, false);
            for (size_t j = 0; j < count; ++j) {
                const mat4& model = pose.model[j];
                positions[j] = Math::TransformPoint({model.m[3][0], model.m[3][1], model.m[3][2]}, world);
                if (joints) joints->push_back(positions[j]);
                const int32_t parent = skeleton->joints[j].parent;
                if (parent < 0) continue;
                hasChild[static_cast<size_t>(parent)] = true;
                if (bones) bones->push_back({positions[static_cast<size_t>(parent)], positions[j]});
            }

            // A leaf joint has no child to draw towards. Use its own offset from
            // its parent, taken through its own matrix: the stub then turns with
            // the leaf's rotation and has the length of the bone before it
            if (bones) {
                for (size_t j = 0; j < count; ++j) {
                    if (hasChild[j] || skeleton->joints[j].parent < 0) continue;
                    const float* t = pose.local[j].translation;
                    const vec3 tip = Math::TransformPoint(Math::TransformPoint({t[0], t[1], t[2]}, pose.model[j]),
                                                          world);
                    bones->push_back({positions[j], tip});
                }
            }
            ++drawn;
        });
        return drawn;
    }

    void Draw(IScene* scene, const AnimationPoses& poses, const SkeletonRegistry* skeletons, IDebugDraw* debugDraw) {
        if (!debugDraw) return;
        static std::vector<Bone> bones; // reused between frames
        static std::vector<vec3> joints;
        if (Collect(scene, poses, skeletons, &bones, &joints) == 0) return;
        for (const Bone& bone: bones) debugDraw->DrawLine(bone.from, bone.to, kBoneColor);
        for (const vec3& joint: joints) debugDraw->DrawPoint(joint, kJointSize, kJointColor);
    }
} // namespace SkeletonDebug
