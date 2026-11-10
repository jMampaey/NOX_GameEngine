#pragma once
#include <cstdint>

#include "asset_id.hpp"

/// @file
/// The .noxanim cooked animation clip format (Skeletal animation, D1, D3, D7, D11).
///
/// **File layout** (no padding between sections):
/// | Section          | Size                                             |
/// |------------------|--------------------------------------------------|
/// | NoxAnimHeader    | 88 bytes, always at byte 0                       |
/// | NoxAnimNotify[]  | `notifyCount * sizeof(NoxAnimNotify)`            |
/// | NoxJointPose[]   | `frameCount * jointCount * sizeof(NoxJointPose)` |
///
/// **Frames** (D3): the clip is resampled at import, so every frame holds
/// every joint's local pose (frame-major: frame f, joint j is at
/// `f * jointCount + j`), in the order of the clip's skeleton. Joints the
/// source file doesn't animate hold their rest pose. Step and cubic curves
/// are baked; sampling needs no key search: two frames and a lerp / nlerp.
///
/// Frames are evenly spaced over the clip: frame f is at time
/// `f * duration / (frameCount - 1)`, close to NOX_ANIM_FRAME_RATE apart
/// (exactly, unless the duration isn't a whole number of frames). A clip
/// with one frame is a still pose and has a duration of 0.
///
/// Root joints' poses include everything above the skeleton, like the
/// skeleton's rest pose (nox_skel.hpp).
///
/// **Bounds** (D11): the union of the skinned vertices of the skeleton's
/// meshes over every frame, in model space. Culling uses bind bounds ∪ these.
///
/// **Notifies** (D7): sorted by time, each within [0, duration].
///
/// **Versioning:** bump NOX_ANIM_VERSION on any incompatible layout change.

/// Magic number at the start of every .noxanim file ('NANM' in little-endian).
constexpr uint32_t NOX_ANIM_MAGIC = 0x4D4E414E;

/// Current .noxanim version.
constexpr uint32_t NOX_ANIM_VERSION = 1;

/// The rate clips are resampled at, in frames per second (D3).
constexpr float NOX_ANIM_FRAME_RATE = 30.f;

/// Most frames a clip may have (10 minutes at NOX_ANIM_FRAME_RATE); more is a corrupt file.
constexpr uint32_t NOX_ANIM_MAX_FRAMES = 18000;

/// Most notifies a clip may have.
constexpr uint32_t NOX_ANIM_MAX_NOTIFIES = 256;

/// Size of NoxAnimNotify::name, including the terminating NUL.
constexpr uint32_t NOX_NOTIFY_NAME_SIZE = 56;

/// Header at the start of every .noxanim file.
struct NoxAnimHeader {
    uint32_t magic;        ///< Must equal NOX_ANIM_MAGIC.
    uint32_t version;      ///< Must equal NOX_ANIM_VERSION.
    AssetID  id;           ///< The asset this file was cooked from.
    AssetID  skeleton;     ///< The skeleton the poses are for; its joint count equals #jointCount.
    uint32_t jointCount;   ///< Joints per frame; 1 .. NOX_SKEL_MAX_JOINTS.
    uint32_t frameCount;   ///< Frames; 1 .. NOX_ANIM_MAX_FRAMES.
    float    frameRate;    ///< `(frameCount - 1) / duration`; 0 for a single frame.
    float    duration;     ///< Seconds; 0 for a single frame.
    float    boundsMin[3]; ///< Model-space bounds of the skinned meshes over every frame.
    float    boundsMax[3]; ///< See #boundsMin.
    uint32_t notifyCount;  ///< Number of NoxAnimNotify entries after the header.
    uint32_t reserved;     ///< Always 0.
};
static_assert(sizeof(NoxAnimHeader) == 88, "NoxAnimHeader must be 88 bytes");

/// One joint's local pose in one frame.
struct NoxJointPose {
    float translation[3]; ///< Relative to the parent joint.
    float rotation[4];    ///< Unit quaternion (x, y, z, w).
    float scale[3];       ///< Per local axis.
};
static_assert(sizeof(NoxJointPose) == 40, "NoxJointPose must be 40 bytes");

/// A named moment in a clip, delivered to game code as it is passed (D7).
struct NoxAnimNotify {
    float    time;                       ///< Seconds from the clip's start; 0 .. duration.
    uint32_t nameHash;                   ///< NoxNotifyHash(#name): what game code compares.
    char     name[NOX_NOTIFY_NAME_SIZE]; ///< NUL-terminated (truncated if longer).
};
static_assert(sizeof(NoxAnimNotify) == 64, "NoxAnimNotify must be 64 bytes");

/// Hash of a notify name: 32-bit FNV-1a over its bytes.
///
/// constexpr, so game code can compare against `NoxNotifyHash("Hit")` at no cost.
/// @param name NUL-terminated name; null hashes like "".
/// @return The hash.
constexpr uint32_t NoxNotifyHash(const char* name) {
    uint32_t hash = 2166136261u;
    for (const char* c = name; c && *c; ++c) {
        hash ^= static_cast<uint8_t>(*c);
        hash *= 16777619u;
    }
    return hash;
}