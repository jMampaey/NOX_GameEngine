#include "animation_system.hpp"
#include "animation_events.hpp"
#include "animation_pose.hpp"
#include "animator_component.hpp"
#include "joint_attachment_component.hpp"
#include "math.hpp"

#include <cstring>

#include <algorithm>

void AnimationSystem::Init(const MeshRegistry* meshes, SkeletonRegistry* skeletons, AnimationClipRegistry* clips,
                           EventBus* events) {
    m_meshes    = meshes;
    m_skeletons = skeletons;
    m_clips     = clips;
    m_events    = events;
    Clear();
}

void AnimationSystem::Clear() {
    m_poses.Clear();
    m_requested.clear();
}

bool AnimationSystem::FirstRequest(const AssetID& id) {
    if (std::find(m_requested.begin(), m_requested.end(), id) != m_requested.end()) return false;
    m_requested.push_back(id);
    return true;
}

const SkeletonAsset* AnimationSystem::Skeleton(const AssetID& id) {
    if (!id.IsValid() || !m_skeletons) return nullptr;
    const SkeletonAsset* skeleton = m_skeletons->Get(id);
    if (!skeleton && FirstRequest(id)) m_skeletons->Request(id);
    return skeleton;
}

const AnimationClipAsset* AnimationSystem::Clip(const AssetID& id) {
    if (!id.IsValid() || !m_clips) return nullptr;
    const AnimationClipAsset* clip = m_clips->Get(id);
    if (!clip && FirstRequest(id)) m_clips->Request(id);
    return clip;
}

void AnimationSystem::Update(IScene* scene, const float deltaTime) { Run(scene, deltaTime, false); }

void AnimationSystem::Preview(IScene* scene) { Run(scene, 0.f, true); }

void AnimationSystem::Run(IScene* scene, const float deltaTime, const bool preview) {
    m_animated.clear();
    if (scene && m_skeletons && m_clips) {
        const ComponentTypeID type  = ComponentID<AnimatorComponent>();
        const uint32_t        count = scene->GetEntitiesWith(type, nullptr, 0);
        m_entities.resize(count);
        const uint32_t found = count == 0 ? 0 : scene->GetEntitiesWith(type, m_entities.data(), count);
        m_entities.resize(found);

        for (const EntityID entity : m_entities) {
            // Fetched again for every entity: a notify handler may have
            // changed the scene since the previous one
            AnimatorComponent* animator = scene->Get<AnimatorComponent>(entity);
            if (animator && UpdateEntity(scene, entity, *animator, deltaTime, preview)) m_animated.push_back(entity);
        }
    }

    // Poses of entities that are no longer animated go
    std::sort(m_animated.begin(), m_animated.end());
    m_stale.clear();
    m_poses.ForEach([this](const EntityID entity, const EntityPose&) {
        if (!std::binary_search(m_animated.begin(), m_animated.end(), entity)) m_stale.push_back(entity);
    });
    for (const EntityID entity : m_stale) m_poses.Remove(entity);

    if (scene) ApplyAttachments(scene);
}

void AnimationSystem::ApplyAttachments(IScene* scene) {
    if (!m_skeletons || m_poses.Count() == 0) return;

    const ComponentTypeID type  = ComponentID<JointAttachmentComponent>();
    const uint32_t        count = scene->GetEntitiesWith(type, nullptr, 0);
    if (count == 0) return;
    m_entities.resize(count);
    const uint32_t found = scene->GetEntitiesWith(type, m_entities.data(), count);

    for (uint32_t i = 0; i < found; ++i) {
        const EntityID                  entity     = m_entities[i];
        const JointAttachmentComponent* attachment = scene->Get<JointAttachmentComponent>(entity);
        if (!attachment || attachment->joint[0] == '\0') continue;

        // The parent's pose and skeleton; none: the entity is left alone
        const EntityPose* pose = m_poses.Find(scene->GetParent(entity));
        if (!pose) continue;
        const SkeletonAsset* skeleton = m_skeletons->Get(pose->skeleton);
        if (!skeleton || skeleton->joints.size() != pose->model.size()) continue;

        size_t joint = skeleton->joints.size();
        for (size_t j = 0; j < skeleton->joints.size(); ++j) {
            if (std::strncmp(skeleton->joints[j].name, attachment->joint, sizeof(attachment->joint)) == 0) {
                joint = j;
                break;
            }
        }
        if (joint == skeleton->joints.size()) continue; // no such joint

        // The joint's model space is the parent entity's local space, so it is
        // the child's local transform; the offset goes first (row vectors)
        const mat4 offset = Math::TRS(attachment->position, attachment->rotation, {1.f, 1.f, 1.f});
        const mat4 local  = Math::MatMul(offset, pose->model[joint]);

        vec3 position, rotation, scale;
        Math::DecomposeTRS(local, &position, &rotation, &scale);
        scene->SetLocalPosition(entity, position);
        scene->SetLocalRotation(entity, rotation);
        scene->SetLocalScale(entity, scale);
    }
}

bool AnimationSystem::UpdateEntity(IScene* scene, const EntityID entity, AnimatorComponent& animator,
                                   const float deltaTime, const bool preview) {
    // The skeleton of the entity's own skinned mesh
    AssetID mesh;
    if (!m_meshes || !scene->GetMesh(entity, &mesh)) return false;
    const SkeletonAsset* skeleton = Skeleton(m_meshes->GetSkeleton(mesh));
    if (!skeleton) return false;

    AnimationPlayback::State state;
    if (preview) {
        // Edit mode: the authored clip at time 0; the component stays untouched
        state.clip = animator.clip;
        state.loop = animator.loop;
        const AnimationClipAsset* clip = Clip(state.clip);
        if (clip && !AnimationPose::Fits(*clip, *skeleton)) clip = nullptr;
        AnimationPlayback::BuildPose(state, clip, nullptr, *skeleton, m_poses.Acquire(entity, *skeleton), m_scratch);
        return true;
    }

    state.clip          = animator.playing;
    state.time          = animator.time;
    state.loop          = animator.loop;
    state.speed         = animator.speed;
    state.started       = animator.started;
    state.fadingOut     = animator.fadingOut;
    state.fadingOutTime = animator.fadingOutTime;
    state.fadingOutLoop = animator.fadingOutLoop;
    state.fadeElapsed   = animator.fadeElapsed;
    state.fadeDuration  = animator.fadeDuration;

    AnimationPlayback::Play(state, animator.clip, animator.loop, animator.crossfade);

    // A clip for another skeleton is treated as not there: rest pose, no notifies
    const AnimationClipAsset* clip      = Clip(state.clip);
    const AnimationClipAsset* fadingOut = Clip(state.fadingOut);
    if (clip && !AnimationPose::Fits(*clip, *skeleton)) clip = nullptr;
    if (fadingOut && !AnimationPose::Fits(*fadingOut, *skeleton)) fadingOut = nullptr;

    m_fired.clear();
    AnimationPlayback::Advance(state, clip, fadingOut, deltaTime, &m_fired);
    AnimationPlayback::BuildPose(state, clip, fadingOut, *skeleton, m_poses.Acquire(entity, *skeleton), m_scratch);

    // State back first: a notify handler may remove the component
    animator.playing       = state.clip;
    animator.time          = state.time;
    animator.started       = state.started;
    animator.fadingOut     = state.fadingOut;
    animator.fadingOutTime = state.fadingOutTime;
    animator.fadingOutLoop = state.fadingOutLoop;
    animator.fadeElapsed   = state.fadeElapsed;
    animator.fadeDuration  = state.fadeDuration;

    if (m_events) {
        for (const FiredNotify& fired : m_fired) {
            AnimationNotifyEvent event;
            event.entity   = entity;
            event.nameHash = fired.nameHash;
            event.clip     = fired.clip;
            event.time     = fired.time;
            m_events->Publish(EVENT_ANIMATION_NOTIFY, &event);
        }
    }
    return true;
}