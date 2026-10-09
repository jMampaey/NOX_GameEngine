#pragma once

#include "i_input.hpp"
#include "i_physics.hpp"
#include "i_scene.hpp"
#include "types.hpp"

// ── CameraRig (Phase 29, Step 5) ───────────────────────────────────────────
//
// Drives every nox.ThirdPersonCamera while playing. PlaySession calls Update
// once per frame, AFTER the game update (Decisions 4 and 7): the character has
// already moved in the fixed steps, so the camera follows where it is now and
// is smooth at any frame rate.
//
// Per camera:
//   1. orbit: yaw / pitch from the Look actions (Look = mouse, LookStick =
//      right stick); pitch clamped to minPitch..maxPitch
//   2. follow: the pivot (target position + pivotOffset) eases towards the
//      target with followLag
//   3. collide: a sphere cast from the pivot back to where the camera wants
//      to be, against World and Dynamic (not Character: the player never
//      blocks its own camera). Pulled in at once, eased back out at
//      returnSpeed — never clips, never pops outward.
//   4. writes the camera entity's local position and rotation (pitch, yaw, 0)
//
// All state lives in the component (its Transient fields), so the rig keeps
// nothing itself, survives a game.dll hot reload, and runs the same in the
// editor, game.exe and the tests. input and physics may be null: no Look, or
// no collision.
//
// Part of engine.systems.objects. Main thread only.

namespace CameraRig {

    constexpr const char* kLookAction      = "Look";      // mouse delta, per frame
    constexpr const char* kLookStickAction = "LookStick"; // right stick, -1..1

    // The layers that block the camera
    constexpr LayerMask kCollisionMask = LayerBit(CollisionLayer::World) | LayerBit(CollisionLayer::Dynamic);

    // The direction the camera looks for this yaw / pitch (degrees): the
    // entity's local -Z after Math::TRS's rotation (pitch about X, then yaw
    // about Y). Unit length.
    [[nodiscard]] vec3 Forward(float yawDegrees, float pitchDegrees);

    // Applies one frame of look input to yaw / pitch and clamps the pitch.
    // mouse: Look's value (counts, +y = mouse moved down); stick: LookStick's
    // value (+y = pushed up).
    void ApplyLook(ThirdPersonCameraDesc& camera, const vec2& mouse, const vec2& stick, float deltaTime);

    // The new camera distance: `allowed` (what the walls leave) at once when
    // it is shorter, otherwise easing out at returnSpeed
    [[nodiscard]] float EaseDistance(float current, float allowed, float returnSpeed, float deltaTime);

    // Updates every camera with the component. Returns how many were moved.
    uint32_t Update(IScene* scene, IPhysics* physics, const IInput* input, float deltaTime);

} // namespace CameraRig