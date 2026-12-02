#pragma once

#include "../native_component.hpp"
#include "joint_attachment_component.hpp"

// ── nox.JointAttachment (Skeletal animation, step 3, D8) ───────────────────
// On a child of an animated entity: follows one joint of the parent's pose
// (AnimationSystem sets its local transform). The struct and its name live in
// joint_attachment_component.hpp (JointAttachmentDesc), so game.dll can Get<>
// it; this header adds the field list, metadata and the native-table entry.
//
// Order 48: after nox.Animator (47), before nox.Camera (50).

NOX_ENGINE_COMPONENT_FIELDS(JointAttachmentComponent, 48, joint, position, rotation)
NOX_META(JointAttachmentComponent) {
    r.Icon("bone");
    r.Meta(&JointAttachmentComponent::joint).Tooltip("Name of the parent skeleton's joint to follow");
    r.Meta(&JointAttachmentComponent::position).Tooltip("Offset from the joint, in the joint's space (m)");
    r.Meta(&JointAttachmentComponent::rotation).Angle().Tooltip("Rotation offset from the joint");
}