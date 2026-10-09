#pragma once
#pragma warning(disable: 4201) // nameless struct/union — used for vec swizzle aliases
#include <cstdint>

// Permanent asset identity (Phase 13) — components and materials hold
// AssetIDs, never runtime handles (Phase 14, Decision 2)
#include "asset_id.hpp"
#include "entity_uuid.hpp"

// ── Primitive types ────────────────────────────────────────────────────────

using EntityID = uint32_t;
constexpr auto INVALID_ENTITY = UINT32_MAX;

enum class ErrorCode : uint32_t {
    ok = 0,
    unknown = 1,
    invalid_arg = 2,
    not_found = 3,
    out_of_memory = 4
};

// ── Mesh types ─────────────────────────────────────────────────────────────
// Opaque handle returned by IRenderer::UploadMesh.
// UINT32_MAX means invalid/unloaded.

using MeshHandle = uint32_t;
constexpr auto INVALID_MESH = UINT32_MAX;

// ── View types ─────────────────────────────────────────────────────────────
// Opaque handle returned by IRenderer::CreateView: one offscreen render target
// (colour + depth) that a panel samples, e.g. the Scene view and the Game view.
// UINT32_MAX means invalid. The renderer creates DEFAULT_VIEW itself in Init;
// the legacy *Offscreen calls operate on it.

using ViewHandle = uint32_t;
constexpr auto INVALID_VIEW = UINT32_MAX;
constexpr ViewHandle DEFAULT_VIEW = 0;

// ── Texture types ──────────────────────────────────────────────────────────
// Opaque handle returned by IRenderer::UploadTexture.
// UINT32_MAX means invalid/unloaded.

using TextureHandle = uint32_t;
constexpr auto INVALID_TEXTURE = UINT32_MAX;

// Vertex layout: position + normal + UV + packed RGBA colour.
// Matches the input layout declared in the D3D12 PSO.
// NOTE: bumping this layout requires incrementing NOX_MESH_VERSION in nox_mesh.hpp.
struct Vertex {
    float position[3]; // object-space XYZ
    float normal[3]; // object-space normal
    float uv[2]; // texture coordinates (U, V)
    uint32_t colour; // RGBA8 packed — use PackRGBA() from math.hpp
};

// ── Material ───────────────────────────────────────────────────────────────
// Passed to IRenderer::DrawMesh to control surface appearance.
// texture — handle returned by IRenderer::UploadTexture, or INVALID_TEXTURE
//           to use the white 1x1 fallback (mesh renders with tint colour only).
// tint    — RGBA8 packed multiplier applied to the texture sample in the PS.
//           0xFFFFFFFF (white) = no tint; use PackRGBA() from math.hpp.
struct Material {
    TextureHandle texture = INVALID_TEXTURE;
    uint32_t tint = 0xFFFFFFFF;
};

// ── Physics shape types ─────────────────────────────────────────────────────
// Shared by IPhysics (bodies) and IScene (RigidBodyComponent), so the scene
// interface doesn't have to include the physics interface.

enum class ShapeType : uint32_t {
    Box,
    Sphere,
    Capsule
};

// How a body participates in the simulation.
//   Static    — never moves
//   Dynamic   — driven by forces, gravity and collisions
//   Kinematic — moved only by SetVelocity / SetTransform, pushes dynamic
//               bodies but is not pushed back
enum class MotionType : uint32_t {
    Static,
    Dynamic,
    Kinematic
};

// ── Collision layers (Phase 29, Decision 6) ────────────────────────────────
// A fixed set; the collision matrix lives in the physics module.
//   World     — static level geometry
//   Dynamic   — moving props (dynamic and kinematic bodies)
//   Character — character controllers
//   Enemy     — reserved for enemies
//   Trigger   — reserved for trigger volumes (backlog)
//   Auto      — not a real layer: "pick from the motion type" (Static → World,
//               anything else → Dynamic). The default, so scenes saved before
//               Phase 29 load unchanged. Queries never see it.
enum class CollisionLayer : uint32_t {
    World,
    Dynamic,
    Character,
    Enemy,
    Trigger,
    Auto
};

constexpr uint32_t COLLISION_LAYER_COUNT = 5; // real layers, Auto excluded

// One bit per CollisionLayer, for queries
using LayerMask = uint32_t;
constexpr LayerMask LayerBit(const CollisionLayer layer) { return 1u << static_cast<uint32_t>(layer); }
constexpr LayerMask LAYER_MASK_ALL = (1u << COLLISION_LAYER_COUNT) - 1u;

// Resolves Auto; real layers are returned as they are
constexpr CollisionLayer ResolveLayer(const CollisionLayer layer, const MotionType motion) {
    if (layer != CollisionLayer::Auto) return layer;
    return motion == MotionType::Static ? CollisionLayer::World : CollisionLayer::Dynamic;
}

// ── Math types ─────────────────────────────────────────────────────────────
// Plain POD structs — safe to pass across DLL boundaries.

struct vec2 {
    union {
        struct {
            float x, y;
        };

        struct {
            float u, v;
        };
    };

    vec2() : x(0.f), y(0.f) {}
    vec2(const float x, const float y) : x(x), y(y) {}

    vec2 operator+(const vec2& o) const { return {x + o.x, y + o.y}; }
    vec2 operator-(const vec2& o) const { return {x - o.x, y - o.y}; }
    vec2 operator*(const float s) const { return {x * s, y * s}; }
    vec2 operator/(const float s) const { return {x / s, y / s}; }

    vec2& operator+=(const vec2& o) {
        x += o.x;
        y += o.y;
        return *this;
    }

    vec2& operator-=(const vec2& o) {
        x -= o.x;
        y -= o.y;
        return *this;
    }

    vec2& operator*=(const float s) {
        x *= s;
        y *= s;
        return *this;
    }

    vec2& operator/=(const float s) {
        x /= s;
        y /= s;
        return *this;
    }

    bool operator==(const vec2& o) const { return x == o.x && y == o.y; }
    bool operator!=(const vec2& o) const { return !(*this == o); }
};

inline vec2 operator*(const float s, const vec2& v) { return v * s; }

struct vec3 {
    union {
        struct {
            float x, y, z;
        };

        struct {
            float r, g, b;
        };
    };

    vec3() : x(0.f), y(0.f), z(0.f) {}
    vec3(const float x, const float y, const float z) : x(x), y(y), z(z) {}

    vec3 operator+(const vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    vec3 operator-(const vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    vec3 operator*(const float s) const { return {x * s, y * s, z * s}; }
    vec3 operator/(const float s) const { return {x / s, y / s, z / s}; }
    vec3 operator-() const { return {-x, -y, -z}; }

    vec3& operator+=(const vec3& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }

    vec3& operator-=(const vec3& o) {
        x -= o.x;
        y -= o.y;
        z -= o.z;
        return *this;
    }

    vec3& operator*=(const float s) {
        x *= s;
        y *= s;
        z *= s;
        return *this;
    }

    vec3& operator/=(const float s) {
        x /= s;
        y /= s;
        z /= s;
        return *this;
    }

    bool operator==(const vec3& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const vec3& o) const { return !(*this == o); }
};

inline vec3 operator*(const float s, const vec3& v) { return v * s; }

struct vec4 {
    union {
        struct {
            float x, y, z, w;
        };

        struct {
            float r, g, b, a;
        };
    };

    vec4() : x(0.f), y(0.f), z(0.f), w(0.f) {}
    vec4(const float x, const float y, const float z, const float w) : x(x), y(y), z(z), w(w) {}

    vec4 operator+(const vec4& o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
    vec4 operator-(const vec4& o) const { return {x - o.x, y - o.y, z - o.z, w - o.w}; }
    vec4 operator*(const float s) const { return {x * s, y * s, z * s, w * s}; }
    vec4 operator/(const float s) const { return {x / s, y / s, z / s, w / s}; }
    vec4 operator-() const { return {-x, -y, -z, -w}; }

    vec4& operator+=(const vec4& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        w += o.w;
        return *this;
    }

    vec4& operator-=(const vec4& o) {
        x -= o.x;
        y -= o.y;
        z -= o.z;
        w -= o.w;
        return *this;
    }

    vec4& operator*=(const float s) {
        x *= s;
        y *= s;
        z *= s;
        w *= s;
        return *this;
    }

    vec4& operator/=(const float s) {
        x /= s;
        y /= s;
        z /= s;
        w /= s;
        return *this;
    }

    bool operator==(const vec4& o) const { return x == o.x && y == o.y && z == o.z && w == o.w; }
    bool operator!=(const vec4& o) const { return !(*this == o); }
};

inline vec4 operator*(const float s, const vec4& v) { return v * s; }

struct mat4 {
    float m[4][4];

    bool operator==(const mat4& o) const {
        for (auto r = 0; r < 4; ++r) for (auto c = 0; c < 4; ++c) if (m[r][c] != o.m[r][c]) return false;
        return true;
    }

    bool operator!=(const mat4& o) const { return !(*this == o); }
};

// ── OutlineStyle ───────────────────────────────────────────────────────────
// How IRenderer::DrawOutline draws a selection outline: a band of widthPixels
// around the meshes' silhouette, in color. Where the outline runs behind other
// geometry its alpha is multiplied by hiddenAlpha (0 = don't show it there).
struct OutlineStyle {
    vec4  color       = {0.34f, 0.61f, 1.f, 1.f};
    float widthPixels = 2.f;
    float hiddenAlpha = 0.35f;
};

// ── CameraDesc ─────────────────────────────────────────────────────────────
// A camera's lens settings, stored on an entity (CameraComponent) and in scene
// files. Position and orientation come from the entity's world transform: the
// camera looks down the entity's local -Z axis with +Y up — the same as
// EditorCamera at zero yaw/pitch (see camera_math.hpp). Scale is ignored.
// primary: the Game view (and game.dll) uses the primary camera; with several,
// IScene::GetPrimaryCamera returns the one with the lowest EntityID.
// NOTE: POD struct — safe to pass across DLL boundaries.
struct CameraDesc {
    float fovYDegrees = 60.f;
    float nearPlane   = 0.1f;
    float farPlane    = 1000.f;
    bool  primary     = true;
};

// ── RigidBodyDesc ──────────────────────────────────────────────────────────
// A rigidbody's authored settings, stored on an entity (RigidBodyComponent)
// and in scene files. No position or rotation: those come from the entity's
// transform when the body is created (PhysicsSync, Play mode).
// Fill only the fields relevant to the shape:
//   Box     — halfExtents
//   Sphere  — radius
//   Capsule — radius, halfHeight (half the cylinder part)
// mass is ignored for static bodies.
// layer: Auto picks World for static bodies, Dynamic for the rest (Phase 29).
// NOTE: POD struct — safe to pass across DLL boundaries.
struct RigidBodyDesc {
    ShapeType      shape       = ShapeType::Box;
    MotionType     motion      = MotionType::Dynamic;
    vec3           halfExtents = {0.5f, 0.5f, 0.5f};
    float          radius      = 0.5f;
    float          halfHeight  = 0.5f;
    float          mass        = 1.f;
    CollisionLayer layer       = CollisionLayer::Auto;
};

// ── CharacterControllerDesc (Phase 29, Step 3) ─────────────────────────────
// A kinematic character (nox.CharacterController): a capsule moved by
// velocity that collides, slides along walls, climbs steps and sticks to the
// floor. While playing, CharacterSync (PhysicsSync) creates one per ROOT
// entity with the component and moves it in every fixed physics step; the
// entity's position follows it (feet = the entity's position).
//
// Game code drives it through the component (Decision 3), in Update:
//     if (auto* cc = scene->Get<CharacterControllerComponent>(player)) {
//         cc->moveVelocity = {x, 0.f, z};          // horizontal, m/s
//         if (jumpPressed) cc->jumpSpeed = 7.f;    // jumps on the next step if grounded
//         bool onGround = cc->grounded;
//     }
// The runtime fields are Transient: hidden in the Inspector, never saved in
// .noxscene, kept across a game.dll hot reload.
//
// The component name lives here, next to the struct, so game.dll and
// engine.systems can use scene->Get<CharacterControllerComponent>() without
// including engine.scene's headers (NOX_ENGINE_COMPONENT_FIELDS, Phase 29).
// NOTE: POD struct — safe to pass across DLL boundaries.
struct CharacterControllerDesc {
    // Authored
    float radius       = 0.35f;
    float height       = 1.8f;   // feet to top, at least 2 x radius
    float maxSlope     = 50.f;   // degrees
    float stepHeight   = 0.35f;
    float snapDistance = 0.3f;
    float gravityScale = 1.f;

    // Runtime, game -> engine
    vec3  moveVelocity;          // m/s; only x and z are used (gravity owns y)
    float jumpSpeed    = 0.f;    // > 0: jump with this upward speed on the next step if
                                 // grounded; used up by that step either way

    // Runtime, engine -> game
    vec3  velocity;              // what the character really did last step
    bool  grounded     = false;  // on walkable ground
};

using CharacterControllerComponent = CharacterControllerDesc;

[[maybe_unused]] constexpr const char* NoxComponentName(const CharacterControllerDesc*) {
    return "nox.CharacterController";
}

// ── ThirdPersonCameraDesc (Phase 29, Step 5) ───────────────────────────────
// A follow camera on the camera entity (nox.ThirdPersonCamera). While playing,
// CameraRig (PlaySession, every frame after the game update) orbits it around
// the target with the Look actions, keeps it behind the target with a little
// lag, and pulls it in when a wall is between the target and the camera:
//   - target: the entity followed, by EntityUUID — renaming it doesn't break
//     the link, and the UUID survives save, Stop and hot reload. Looked up
//     every frame; none or a missing entity leaves the camera where it is.
//   - Look (mouse, per frame) turns it by mouseSensitivity degrees per count;
//     LookStick (right stick, -1..1) by stickSpeed degrees per second.
//   - pitch is clamped to minPitch..maxPitch; negative looks down.
// Writes the camera entity's LOCAL transform: it must be a root entity.
//
// Game code reads `yaw` to move relative to the camera (Decision 11):
//     forward = (-sin(yaw), 0, -cos(yaw)), right = (cos(yaw), 0, -sin(yaw))
// The runtime fields are Transient: every Play starts behind the target.
// NOTE: POD struct — safe to pass across DLL boundaries.
struct ThirdPersonCameraDesc {
    // Authored
    EntityUUID target;                          // the entity followed; none by default
    vec3  pivotOffset      = {0.f, 1.5f, 0.f}; // the point orbited, from the target's position
    float distance         = 4.f;               // m from the pivot, when nothing is in the way
    float minPitch         = -60.f;             // degrees
    float maxPitch         = 70.f;
    float mouseSensitivity = 0.15f;             // degrees per mouse count (Look)
    float stickSpeed       = 360.f;             // degrees per second at full stick (LookStick)
    bool  invertY          = false;
    float followLag        = 0.08f;             // s to catch up with the target; 0 = locked to it
    float returnSpeed      = 4.f;               // m/s easing back out after a wall
    float collisionRadius  = 0.25f;             // m, the camera's sphere for wall checks

    // Runtime (engine -> game)
    float yaw             = 0.f;                // degrees; 0 looks down -Z
    float pitch           = -15.f;              // degrees; every Play starts here
    float currentDistance = 0.f;                // after collision
    vec3  smoothedPivot;
    bool  active          = false;              // smoothedPivot / currentDistance are set
};

using ThirdPersonCameraComponent = ThirdPersonCameraDesc;

[[maybe_unused]] constexpr const char* NoxComponentName(const ThirdPersonCameraDesc*) {
    return "nox.ThirdPersonCamera";
}