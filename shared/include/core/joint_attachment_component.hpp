#pragma once

#include "types.hpp"

/// @file
/// The nox.JointAttachment component's data, shared with game.dll (Skeletal animation D8).

/// Makes an entity follow one joint of its parent's animated skeleton
/// (nox.JointAttachment): a weapon in a hand, a helmet on a head.
///
/// Put it on a **child** of the entity with the nox.Animator and the skinned
/// mesh. After every animation update (and in Edit mode, on the clip's first
/// frame) AnimationSystem sets this entity's local transform to the joint's
/// model-space pose, with #position and #rotation as an offset in the joint's
/// space. The entity's own transform is overwritten each time, so move it
/// with the offset, not the gizmo.
///
/// Nothing happens while the parent has no pose (no Animator, a static mesh,
/// assets not loaded yet) or #joint names no joint of its skeleton.
struct JointAttachmentDesc {
    char joint[64] = {};          ///< The joint's name, as in the model (e.g. "hand.R").
    vec3 position  = {};          ///< Offset from the joint, in the joint's space.
    vec3 rotation  = {};          ///< Rotation offset, Euler degrees (as nox.Transform).
};

/// The component type name for JointAttachmentDesc.
using JointAttachmentComponent = JointAttachmentDesc;

/// @cond INTERNAL
[[maybe_unused]] constexpr const char* NoxComponentName(const JointAttachmentDesc*) {
    return "nox.JointAttachment";
}
/// @endcond