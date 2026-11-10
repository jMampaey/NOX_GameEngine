#pragma once
#include <cstdint>

#include "asset_id.hpp"

/// @file
/// The .noxskel cooked skeleton format (Skeletal animation, D1).
///
/// **File layout** (no padding between sections):
/// | Section        | Size                              |
/// |----------------|-----------------------------------|
/// | NoxSkelHeader  | 32 bytes, always at byte 0        |
/// | NoxJoint[]     | `jointCount * sizeof(NoxJoint)`   |
///
/// Joints are stored **parents first**: every joint's parent has a lower
/// index (IsValidJointTable), so model-space matrices are built in one pass
/// from index 0 up: `model[i] = local[i] * model[parent[i]]` (row vectors).
///
/// Everything above the root joints (glTF's "Armature" node, the model's
/// import scale) is baked into the root joints' rest pose and into every
/// clip's root poses by the cooker, so the runtime never sees it. Model
/// space is the space of the cooked .noxmesh vertices.
///
/// A skinning matrix is `inverseBind[i] * model[i]`; in the rest pose every
/// one is the identity.
///
/// **Versioning:** bump NOX_SKEL_VERSION on any incompatible layout change.

/// Magic number at the start of every .noxskel file ('NSKL' in little-endian).
constexpr uint32_t NOX_SKEL_MAGIC = 0x4C4B534E;

/// Current .noxskel version.
constexpr uint32_t NOX_SKEL_VERSION = 1;

/// Most joints a skeleton may have: skin weights store joint indices as uint8 (D2).
constexpr uint32_t NOX_SKEL_MAX_JOINTS = 256;

/// Size of NoxJoint::name, including the terminating NUL.
constexpr uint32_t NOX_JOINT_NAME_SIZE = 64;

/// Header at the start of every .noxskel file.
struct NoxSkelHeader {
    uint32_t magic;      ///< Must equal NOX_SKEL_MAGIC.
    uint32_t version;    ///< Must equal NOX_SKEL_VERSION.
    AssetID  id;         ///< The asset this file was cooked from.
    uint32_t jointCount; ///< Number of NoxJoint entries; 1 .. NOX_SKEL_MAX_JOINTS.
    uint32_t reserved;   ///< Always 0.
};
static_assert(sizeof(NoxSkelHeader) == 32, "NoxSkelHeader must be 32 bytes");

/// One joint: its place in the hierarchy, rest pose and inverse bind matrix.
struct NoxJoint {
    char     name[NOX_JOINT_NAME_SIZE]; ///< NUL-terminated (truncated if longer); sockets find joints by it. May be empty.
    int32_t  parent;                    ///< Index of the parent joint, lower than this one's; -1 for a root.
    float    translation[3];            ///< Rest pose, relative to the parent (roots: to model space).
    float    rotation[4];               ///< Rest pose rotation, unit quaternion (x, y, z, w).
    float    scale[3];                  ///< Rest pose scale.
    float    inverseBind[16];           ///< Row-vector matrix, `[row * 4 + column]`: model space to joint space.
    uint32_t reserved;                  ///< Always 0.
};
static_assert(sizeof(NoxJoint) == 176, "NoxJoint must be 176 bytes");

/// Checks a joint table: 1 .. NOX_SKEL_MAX_JOINTS joints, each parent -1 or
/// lower than the joint's own index, and every name NUL-terminated.
/// @param joints The table; may be null when @p count is 0.
/// @param count  Number of joints.
/// @return True if the table is valid.
inline bool IsValidJointTable(const NoxJoint* joints, const uint32_t count) {
    if (!joints || count == 0 || count > NOX_SKEL_MAX_JOINTS) return false;
    for (uint32_t i = 0; i < count; ++i) {
        const int32_t parent = joints[i].parent;
        if (parent < -1 || parent >= static_cast<int32_t>(i)) return false;
        bool terminated = false;
        for (uint32_t c = 0; c < NOX_JOINT_NAME_SIZE && !terminated; ++c) terminated = joints[i].name[c] == '\0';
        if (!terminated) return false;
    }
    return true;
}