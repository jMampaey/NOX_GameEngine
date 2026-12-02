#pragma once
#pragma warning(disable: 4201) // nameless struct/union — used for vec swizzle aliases
#include <cstdint>

// Permanent asset identity — components and materials hold AssetIDs, never
// runtime handles
#include "asset_id.hpp"
#include "entity_uuid.hpp"
// MaterialAlphaMode, used by Material below
#include "nox_mat.hpp"

/// @file
/// Basic engine types shared across every module: IDs and handles, vectors
/// and matrices, physics enums, and the POD descriptions stored on entities.
///
/// Everything here is plain data and safe to pass across DLL boundaries.

/// @name Entities and errors
/// @{

/// Runtime slot of an entity in the ECS.
///
/// Changes whenever an entity is destroyed and recreated; use EntityUUID for a
/// permanent identity.
using EntityID = uint32_t;

/// The invalid entity.
constexpr auto INVALID_ENTITY = UINT32_MAX;

/// General-purpose error codes.
enum class ErrorCode : uint32_t {
    ok = 0,            ///< No error.
    unknown = 1,       ///< Unspecified failure.
    invalid_arg = 2,   ///< An argument was invalid.
    not_found = 3,     ///< Something that was looked up doesn't exist.
    out_of_memory = 4  ///< An allocation failed.
};

/// @}

/// @name Renderer handles
/// Opaque runtime handles. They change on every hot reload and are never
/// written to disk; files store AssetIDs instead.
/// @{

/// A mesh on the GPU, returned by IRenderer::UploadMesh.
using MeshHandle = uint32_t;
/// The invalid / unloaded mesh.
constexpr auto INVALID_MESH = UINT32_MAX;

/// An offscreen render target (colour + depth) that a panel samples, e.g. the
/// Scene view or the Game view. Returned by IRenderer::CreateView.
using ViewHandle = uint32_t;
/// The invalid view.
constexpr auto INVALID_VIEW = UINT32_MAX;
/// The view the renderer creates itself in Init; the legacy *Offscreen calls use it.
constexpr ViewHandle DEFAULT_VIEW = 0;

/// A texture on the GPU, returned by IRenderer::UploadTexture.
using TextureHandle = uint32_t;
/// The invalid / unloaded texture.
constexpr auto INVALID_TEXTURE = UINT32_MAX;

/// @}

/// Vertex layout: position, normal, UV, packed RGBA colour and tangent.
///
/// 52 bytes, no padding. Matches the input layout declared in the D3D12 PSOs
/// (POSITION 0, NORMAL 12, TEXCOORD 24, COLOR 32, TANGENT 36).
///
/// The tangent is new in PBR step 2 and sits last, so code that fills a
/// Vertex field by field or with a brace list of the first four members still
/// compiles; it is left zero there. Cooked meshes always have a unit tangent
/// (MikkTSpace, in the cooker); a zero tangent means "none" and the shader
/// falls back to an arbitrary frame.
/// @warning Changing this layout requires incrementing NOX_MESH_VERSION in nox_mesh.hpp.
struct Vertex {
    float position[3]; ///< Object-space XYZ.
    float normal[3];   ///< Object-space normal.
    float uv[2];       ///< Texture coordinates (U, V); V runs down (D3D).
    uint32_t colour;   ///< RGBA8 packed; use PackRGBA() from math.hpp.
    /// Object-space tangent along +U (xyz) and handedness (w, +1 or -1). The
    /// bitangent is `w * cross(normal, tangent.xyz)` and points along +V of
    /// the texture as authored (V up), the direction of a +Y normal map's
    /// green channel.
    float tangent[4];
};
static_assert(sizeof(Vertex) == 52, "Vertex must be 52 bytes with no padding (input layout and .noxmesh)");

/// Surface appearance for IRenderer::DrawMesh: a material asset
/// (MaterialData, nox_mat.hpp) with its textures resolved to GPU handles.
///
/// Built by MaterialRegistry::Resolve; RenderSystem multiplies nox.Material's
/// tintOverride into #tint. Every texture may be INVALID_TEXTURE: the renderer
/// then binds that slot's neutral default (white for base colour,
/// metallic-roughness, occlusion and emissive; flat (0.5, 0.5, 1) for the
/// normal map), so an empty slot changes nothing. The default value is a
/// white, half-rough dielectric.
struct Material {
    /// Base colour texture (sRGB), from IRenderer::UploadTexture.
    TextureHandle texture = INVALID_TEXTURE;
    /// RGBA8 packed base colour factor, multiplied with the base colour
    /// texture. 0xFFFFFFFF (white) is no tint; use PackRGBA() from math.hpp.
    uint32_t tint = 0xFFFFFFFF;
    // texture and tint stay first, in this order: `Material{handle, tint}`
    // brace lists written before the PBR fields existed keep their meaning

    /// @name The other textures
    /// @{
    TextureHandle metallicRoughnessTexture = INVALID_TEXTURE; ///< G roughness, B metallic.
    TextureHandle normalTexture            = INVALID_TEXTURE; ///< Tangent space, +Y.
    TextureHandle occlusionTexture         = INVALID_TEXTURE; ///< R occlusion.
    TextureHandle emissiveTexture          = INVALID_TEXTURE; ///< sRGB.
    /// @}

    /// @name Factors (see MaterialData for the ranges)
    /// @{
    float             metallic          = 0.f;   ///< 0 dielectric .. 1 metal; times the texture's B.
    float             roughness         = 0.5f;  ///< Perceptual, 0 .. 1; times the texture's G.
    float             normalStrength    = 1.f;   ///< Scales the normal map's X and Y; 0 = flat.
    float             occlusionStrength = 1.f;   ///< 0 = no occlusion, 1 = the texture as is.
    uint32_t          emissive          = 0xFFFFFFFF; ///< Packed RGBA8, sRGB.
    float             emissiveIntensity = 0.f;   ///< Multiplies the emissive colour; 0 = none.
    MaterialAlphaMode alphaMode         = MaterialAlphaMode::Opaque; ///< Opaque, or Mask (cut out below #alphaCutoff).
    float             alphaCutoff       = 0.5f;  ///< Mask only: alpha below this is discarded.
    /// @}
};

/// @name Physics
/// Shared by IPhysics (bodies) and IScene (RigidBodyComponent), so the scene
/// interface doesn't have to include the physics interface.
/// @{

/// Collider shape.
enum class ShapeType : uint32_t {
    Box,     ///< Box with half-extents per axis.
    Sphere,  ///< Sphere with a radius.
    Capsule  ///< Capsule along local Y: radius plus half height of the cylinder part.
};

/// How a body takes part in the simulation.
enum class MotionType : uint32_t {
    Static,    ///< Never moves.
    Dynamic,   ///< Driven by forces, gravity and collisions.
    Kinematic  ///< Moved only by SetVelocity / SetTransform; pushes dynamic bodies but isn't pushed back.
};

/// Collision layer. A fixed set; the collision matrix lives in the physics module.
enum class CollisionLayer : uint32_t {
    World,     ///< Static level geometry.
    Dynamic,   ///< Moving props (dynamic and kinematic bodies).
    Character, ///< Character controllers.
    Enemy,     ///< Reserved for enemies.
    Trigger,   ///< Reserved for trigger volumes.
    /// Not a real layer: "pick from the motion type" (Static becomes World,
    /// anything else Dynamic). The default, so older scenes load unchanged.
    /// Queries never see it; see ResolveLayer().
    Auto
};

/// Number of real collision layers (Auto excluded).
constexpr uint32_t COLLISION_LAYER_COUNT = 5;

/// One bit per CollisionLayer, for queries.
using LayerMask = uint32_t;

/// Returns the mask bit for a layer.
/// @param layer A real layer (not Auto).
/// @return `1 << layer`.
constexpr LayerMask LayerBit(const CollisionLayer layer) { return 1u << static_cast<uint32_t>(layer); }

/// A mask that includes every real layer.
constexpr LayerMask LAYER_MASK_ALL = (1u << COLLISION_LAYER_COUNT) - 1u;

/// Resolves CollisionLayer::Auto from a body's motion type.
/// @param layer  The configured layer.
/// @param motion The body's motion type.
/// @return @p layer itself for a real layer; for Auto, World if static, otherwise Dynamic.
constexpr CollisionLayer ResolveLayer(const CollisionLayer layer, const MotionType motion) {
    if (layer != CollisionLayer::Auto) return layer;
    return motion == MotionType::Static ? CollisionLayer::World : CollisionLayer::Dynamic;
}

/// What EffectiveBodyLayer changed about the configured layer, so the physics
/// module can say why.
enum class LayerFix : uint32_t {
    None,          ///< Used as configured (Auto resolved as usual).
    UnknownLayer,  ///< Out of range: the default for the motion type instead.
    MovingOnWorld, ///< A dynamic or kinematic body on World: Dynamic instead.
};

/// The layer a rigid body is actually put on: @p layer resolved
/// (ResolveLayer), an unknown value replaced by the motion type's default,
/// and a moving body taken off World (World doesn't collide with World, so it
/// would fall through the level). The one rule for IPhysics::CreateBody and
/// PhysicsSync, so they can't disagree. A sensor's Trigger layer is applied
/// on top by the physics module.
/// @param layer  The configured layer.
/// @param motion The body's motion type.
/// @param[out] fix What was changed; may be null.
/// @return A real layer (never Auto).
constexpr CollisionLayer EffectiveBodyLayer(const CollisionLayer layer, const MotionType motion,
                                            LayerFix* fix = nullptr) {
    LayerFix       why      = LayerFix::None;
    CollisionLayer resolved = ResolveLayer(layer, motion);
    if (static_cast<uint32_t>(resolved) >= COLLISION_LAYER_COUNT) {
        resolved = ResolveLayer(CollisionLayer::Auto, motion);
        why      = LayerFix::UnknownLayer;
    }
    if (resolved == CollisionLayer::World && motion != MotionType::Static) {
        resolved = CollisionLayer::Dynamic;
        why      = LayerFix::MovingOnWorld;
    }
    if (fix) *fix = why;
    return resolved;
}

/// @}

/// 2D vector. Plain POD; components can also be read as `u`/`v`.
struct vec2 {
    union {
        struct {
            float x; ///< X component.
            float y; ///< Y component.
        };

        struct {
            float u; ///< Alias of x, for texture coordinates.
            float v; ///< Alias of y, for texture coordinates.
        };
    };

    /// Zero vector.
    vec2() : x(0.f), y(0.f) {}
    /// @param x X component.
    /// @param y Y component.
    vec2(const float x, const float y) : x(x), y(y) {}

    /// @param o Vector to add. @return Component-wise sum.
    vec2 operator+(const vec2& o) const { return {x + o.x, y + o.y}; }
    /// @param o Vector to subtract. @return Component-wise difference.
    vec2 operator-(const vec2& o) const { return {x - o.x, y - o.y}; }
    /// @param s Scale factor. @return This vector scaled by @p s.
    vec2 operator*(const float s) const { return {x * s, y * s}; }
    /// @param s Divisor. @return This vector divided by @p s.
    vec2 operator/(const float s) const { return {x / s, y / s}; }

    /// @param o Vector to add. @return This vector.
    vec2& operator+=(const vec2& o) {
        x += o.x;
        y += o.y;
        return *this;
    }

    /// @param o Vector to subtract. @return This vector.
    vec2& operator-=(const vec2& o) {
        x -= o.x;
        y -= o.y;
        return *this;
    }

    /// @param s Scale factor. @return This vector.
    vec2& operator*=(const float s) {
        x *= s;
        y *= s;
        return *this;
    }

    /// @param s Divisor. @return This vector.
    vec2& operator/=(const float s) {
        x /= s;
        y /= s;
        return *this;
    }

    /// @param o Vector to compare with. @return True if all components are exactly equal.
    bool operator==(const vec2& o) const { return x == o.x && y == o.y; }
    /// @param o Vector to compare with. @return True if any component differs.
    bool operator!=(const vec2& o) const { return !(*this == o); }
};

/// Scales a vector, with the scalar on the left.
/// @param s Scale factor.
/// @param v Vector.
/// @return `v * s`.
inline vec2 operator*(const float s, const vec2& v) { return v * s; }

/// 3D vector. Plain POD; components can also be read as `r`/`g`/`b` for colours.
struct vec3 {
    union {
        struct {
            float x; ///< X component.
            float y; ///< Y component.
            float z; ///< Z component.
        };

        struct {
            float r; ///< Alias of x, for colours.
            float g; ///< Alias of y, for colours.
            float b; ///< Alias of z, for colours.
        };
    };

    /// Zero vector.
    vec3() : x(0.f), y(0.f), z(0.f) {}
    /// @param x X component.
    /// @param y Y component.
    /// @param z Z component.
    vec3(const float x, const float y, const float z) : x(x), y(y), z(z) {}

    /// @param o Vector to add. @return Component-wise sum.
    vec3 operator+(const vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    /// @param o Vector to subtract. @return Component-wise difference.
    vec3 operator-(const vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    /// @param s Scale factor. @return This vector scaled by @p s.
    vec3 operator*(const float s) const { return {x * s, y * s, z * s}; }
    /// @param s Divisor. @return This vector divided by @p s.
    vec3 operator/(const float s) const { return {x / s, y / s, z / s}; }
    /// @return The negated vector.
    vec3 operator-() const { return {-x, -y, -z}; }

    /// @param o Vector to add. @return This vector.
    vec3& operator+=(const vec3& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }

    /// @param o Vector to subtract. @return This vector.
    vec3& operator-=(const vec3& o) {
        x -= o.x;
        y -= o.y;
        z -= o.z;
        return *this;
    }

    /// @param s Scale factor. @return This vector.
    vec3& operator*=(const float s) {
        x *= s;
        y *= s;
        z *= s;
        return *this;
    }

    /// @param s Divisor. @return This vector.
    vec3& operator/=(const float s) {
        x /= s;
        y /= s;
        z /= s;
        return *this;
    }

    /// @param o Vector to compare with. @return True if all components are exactly equal.
    bool operator==(const vec3& o) const { return x == o.x && y == o.y && z == o.z; }
    /// @param o Vector to compare with. @return True if any component differs.
    bool operator!=(const vec3& o) const { return !(*this == o); }
};

/// Scales a vector, with the scalar on the left.
/// @param s Scale factor.
/// @param v Vector.
/// @return `v * s`.
inline vec3 operator*(const float s, const vec3& v) { return v * s; }

/// 4D vector. Plain POD; components can also be read as `r`/`g`/`b`/`a` for colours.
struct vec4 {
    union {
        struct {
            float x; ///< X component.
            float y; ///< Y component.
            float z; ///< Z component.
            float w; ///< W component.
        };

        struct {
            float r; ///< Alias of x, for colours.
            float g; ///< Alias of y, for colours.
            float b; ///< Alias of z, for colours.
            float a; ///< Alias of w, for colours.
        };
    };

    /// Zero vector.
    vec4() : x(0.f), y(0.f), z(0.f), w(0.f) {}
    /// @param x X component.
    /// @param y Y component.
    /// @param z Z component.
    /// @param w W component.
    vec4(const float x, const float y, const float z, const float w) : x(x), y(y), z(z), w(w) {}

    /// @param o Vector to add. @return Component-wise sum.
    vec4 operator+(const vec4& o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
    /// @param o Vector to subtract. @return Component-wise difference.
    vec4 operator-(const vec4& o) const { return {x - o.x, y - o.y, z - o.z, w - o.w}; }
    /// @param s Scale factor. @return This vector scaled by @p s.
    vec4 operator*(const float s) const { return {x * s, y * s, z * s, w * s}; }
    /// @param s Divisor. @return This vector divided by @p s.
    vec4 operator/(const float s) const { return {x / s, y / s, z / s, w / s}; }
    /// @return The negated vector.
    vec4 operator-() const { return {-x, -y, -z, -w}; }

    /// @param o Vector to add. @return This vector.
    vec4& operator+=(const vec4& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        w += o.w;
        return *this;
    }

    /// @param o Vector to subtract. @return This vector.
    vec4& operator-=(const vec4& o) {
        x -= o.x;
        y -= o.y;
        z -= o.z;
        w -= o.w;
        return *this;
    }

    /// @param s Scale factor. @return This vector.
    vec4& operator*=(const float s) {
        x *= s;
        y *= s;
        z *= s;
        w *= s;
        return *this;
    }

    /// @param s Divisor. @return This vector.
    vec4& operator/=(const float s) {
        x /= s;
        y /= s;
        z /= s;
        w /= s;
        return *this;
    }

    /// @param o Vector to compare with. @return True if all components are exactly equal.
    bool operator==(const vec4& o) const { return x == o.x && y == o.y && z == o.z && w == o.w; }
    /// @param o Vector to compare with. @return True if any component differs.
    bool operator!=(const vec4& o) const { return !(*this == o); }
};

/// Scales a vector, with the scalar on the left.
/// @param s Scale factor.
/// @param v Vector.
/// @return `v * s`.
inline vec4 operator*(const float s, const vec4& v) { return v * s; }

/// 4x4 matrix, row-major (D3D convention, row vectors). Plain POD.
struct mat4 {
    float m[4][4]; ///< Elements as `m[row][column]`.

    /// @param o Matrix to compare with. @return True if all 16 elements are exactly equal.
    bool operator==(const mat4& o) const {
        for (auto r = 0; r < 4; ++r) for (auto c = 0; c < 4; ++c) if (m[r][c] != o.m[r][c]) return false;
        return true;
    }

    /// @param o Matrix to compare with. @return True if any element differs.
    bool operator!=(const mat4& o) const { return !(*this == o); }
};

/// How IRenderer::DrawOutline draws a selection outline.
///
/// A band of widthPixels around the meshes' silhouette, in #color. Where the
/// outline runs behind other geometry, its alpha is multiplied by #hiddenAlpha.
struct OutlineStyle {
    vec4  color       = {0.34f, 0.61f, 1.f, 1.f}; ///< Outline colour (RGBA).
    float widthPixels = 2.f;                      ///< Band width in pixels, constant at any distance.
    float hiddenAlpha = 0.35f;                    ///< Alpha multiplier behind geometry; 0 hides it there.
};

/// A camera's lens settings, stored on an entity (CameraComponent) and in scene files.
///
/// Position and orientation come from the entity's world transform: the camera
/// looks down the entity's local -Z axis with +Y up, the same as EditorCamera
/// at zero yaw and pitch (see camera_math.hpp). Scale is ignored.
struct CameraDesc {
    float fovYDegrees = 60.f;   ///< Vertical field of view in degrees.
    float nearPlane   = 0.1f;   ///< Near clip distance.
    float farPlane    = 1000.f; ///< Far clip distance.
    /// The Game view (and game.dll) uses the primary camera. With several,
    /// IScene::GetPrimaryCamera returns the one with the lowest EntityID.
    bool  primary     = true;
};

/// A rigidbody's authored settings, stored on an entity (RigidBodyComponent) and in scene files.
///
/// No position or rotation: those come from the entity's transform when the
/// body is created (PhysicsSync, Play mode). Fill only the fields relevant to the shape:
/// - Box: #halfExtents
/// - Sphere: #radius
/// - Capsule: #radius, #halfHeight
struct RigidBodyDesc {
    ShapeType      shape       = ShapeType::Box;          ///< Collider shape.
    MotionType     motion      = MotionType::Dynamic;     ///< How the body moves.
    vec3           halfExtents = {0.5f, 0.5f, 0.5f};      ///< Box only: half size per axis.
    float          radius      = 0.5f;                    ///< Sphere and Capsule.
    float          halfHeight  = 0.5f;                    ///< Capsule only: half the cylinder part.
    float          mass        = 1.f;                     ///< Ignored for static bodies.
    CollisionLayer layer       = CollisionLayer::Auto;    ///< Auto picks World for static bodies, Dynamic for the rest.
    /// The collider's centre relative to the entity, in metres, in the
    /// entity's local space (it turns with the entity; scale doesn't apply).
    vec3           offset      = {};
};

/// A kinematic character controller (nox.CharacterController).
///
/// A capsule moved by velocity that collides, slides along walls, climbs
/// steps and sticks to the floor. While playing, PhysicsSync creates one per
/// root entity with the component and moves it in every fixed physics step;
/// the entity's position follows it (feet = the entity's position).
///
/// Game code drives it through the component, in Update:
/// @code
/// if (auto* cc = scene->Get<CharacterControllerComponent>(player)) {
///     cc->moveVelocity = {x, 0.f, z};          // horizontal, m/s
///     if (jumpPressed) cc->jumpSpeed = 7.f;    // jumps on the next step if grounded
///     bool onGround = cc->grounded;
/// }
/// @endcode
/// The runtime fields are Transient: hidden in the Inspector, never saved in
/// .noxscene, and kept across a game.dll hot reload.
///
/// The component name is declared here, next to the struct, so game.dll and
/// engine.systems can use `scene->Get<CharacterControllerComponent>()`
/// without including engine.scene's headers.
struct CharacterControllerDesc {
    /// @name Authored
    /// @{
    float radius       = 0.35f;  ///< Capsule radius.
    float height       = 1.8f;   ///< Feet to top; at least 2 x #radius.
    float maxSlope     = 50.f;   ///< Steepest walkable ground, in degrees.
    float stepHeight   = 0.35f;  ///< Highest step walked up without jumping.
    float snapDistance = 0.3f;   ///< How far it sticks to the floor walking down slopes and steps.
    float gravityScale = 1.f;    ///< Multiplier on world gravity.
    /// @}

    /// @name Runtime, game to engine
    /// @{
    vec3  moveVelocity;          ///< m/s; only x and z are used (gravity owns y).
    /// Greater than 0: jump with this upward speed on the next step if
    /// grounded. Used up by that step either way.
    float jumpSpeed    = 0.f;
    /// @}

    /// @name Runtime, engine to game
    /// @{
    vec3  velocity;              ///< What the character really did last step.
    bool  grounded     = false;  ///< On walkable ground.
    /// @}
};

/// The component type name for CharacterControllerDesc.
using CharacterControllerComponent = CharacterControllerDesc;

/// @cond INTERNAL
[[maybe_unused]] constexpr const char* NoxComponentName(const CharacterControllerDesc*) {
    return "nox.CharacterController";
}
/// @endcond

/// A follow camera, placed on the camera entity (nox.ThirdPersonCamera).
///
/// While playing, CameraRig (run by PlaySession every frame, after the game
/// update) orbits it around the target with the Look actions, keeps it
/// behind the target with a little lag, and pulls it in when a wall is
/// between the target and the camera.
///
/// - The target is referenced by EntityUUID, so renaming it doesn't break the
///   link, and the UUID survives save, Stop and hot reload. It is looked up
///   every frame; no target, or a missing one, leaves the camera where it is.
/// - Look (mouse, per frame) turns it by #mouseSensitivity degrees per count;
///   LookStick (right stick, -1..1) by #stickSpeed degrees per second left /
///   right and #stickPitchSpeed up / down.
/// - Pitch is clamped to #minPitch..#maxPitch; negative looks down.
///
/// It writes the camera entity's **local** transform, so the camera must be a
/// root entity.
///
/// Game code reads yaw to move relative to the camera:
/// @code
/// forward = (-sin(yaw), 0, -cos(yaw));
/// right   = ( cos(yaw), 0, -sin(yaw));
/// @endcode
/// The runtime fields are Transient: every Play starts behind the target.
struct ThirdPersonCameraDesc {
    /// @name Authored
    /// @{
    EntityUUID target;                          ///< The entity followed; none by default.
    vec3  pivotOffset      = {0.f, 1.5f, 0.f}; ///< The point orbited, relative to the target's position.
    float distance         = 4.f;               ///< Metres from the pivot when nothing is in the way.
    float minPitch         = -60.f;             ///< Lowest pitch, in degrees.
    float maxPitch         = 70.f;              ///< Highest pitch, in degrees.
    float mouseSensitivity = 0.15f;             ///< Degrees per mouse count (Look).
    float stickSpeed       = 360.f;             ///< Degrees per second at full stick, left / right (LookStick).
    float stickPitchSpeed  = 180.f;             ///< Degrees per second at full stick, up / down (LookStick).
    bool  invertY          = false;             ///< Invert vertical look.
    float followLag        = 0.08f;             ///< Seconds to catch up with the target; 0 locks it to the target.
    float returnSpeed      = 4.f;               ///< m/s, easing back out after a wall.
    float collisionRadius  = 0.25f;             ///< Metres; the camera's sphere for wall checks.
    /// @}

    /// @name Runtime, engine to game
    /// @{
    float yaw             = 0.f;                ///< Degrees; 0 looks down -Z.
    float pitch           = -15.f;              ///< Degrees; every Play starts here.
    float currentDistance = 0.f;                ///< Distance after collision.
    vec3  smoothedPivot;                        ///< The lagged pivot position.
    bool  active          = false;              ///< True once #smoothedPivot and #currentDistance are set.
    /// @}
};

/// The component type name for ThirdPersonCameraDesc.
using ThirdPersonCameraComponent = ThirdPersonCameraDesc;

/// @cond INTERNAL
[[maybe_unused]] constexpr const char* NoxComponentName(const ThirdPersonCameraDesc*) {
    return "nox.ThirdPersonCamera";
}
/// @endcond

/// A trigger volume (nox.Trigger): reports what enters and leaves it, never pushes anything.
///
/// While playing, PhysicsSync creates a static sensor on the Trigger layer
/// for each root entity with the component, at the entity's position and
/// rotation, and publishes EVENT_TRIGGER_ENTER / EVENT_TRIGGER_EXIT
/// (physics_events.hpp) for the entities that enter and leave it:
/// @code
/// static void OnEnter(const void* data, void* user) {
///     const auto* e = static_cast<const TriggerEvent*>(data);
///     if (e->trigger == lavaPit) { /* hurt e->other */ }
/// }
/// @endcode
/// - What can enter at all is the collision matrix's Trigger row
///   (settings.Project.Collision); the report flags narrow it per trigger.
/// - A body that comes to rest inside stays inside: no exit when it sleeps.
/// - An entity can't be a trigger and a rigidbody or character at once: the
///   trigger is skipped with a warning.
/// - Like rigidbodies, only root entities: collider sizes come from the
///   component, not the entity's scale.
///
/// Fill only the fields relevant to the shape:
/// - Box: #halfExtents
/// - Sphere: #radius
/// - Capsule: #radius, #halfHeight
struct TriggerDesc {
    ShapeType shape            = ShapeType::Box;   ///< Volume shape.
    vec3      halfExtents      = {1.f, 1.f, 1.f};  ///< Box only: half size per axis.
    float     radius           = 1.f;              ///< Sphere and Capsule.
    float     halfHeight       = 0.5f;             ///< Capsule only: half the cylinder part.
    bool      reportDynamic    = true;             ///< Report bodies on the Dynamic layer.
    bool      reportCharacters = true;             ///< Report bodies and characters on the Character layer.
    bool      reportEnemies    = true;             ///< Report bodies and characters on the Enemy layer.
    /// The volume's centre relative to the entity, in metres, in the
    /// entity's local space (it turns with the entity; scale doesn't apply).
    vec3      offset           = {};
};

/// The component type name for TriggerDesc.
using TriggerComponent = TriggerDesc;

/// @cond INTERNAL
[[maybe_unused]] constexpr const char* NoxComponentName(const TriggerDesc*) { return "nox.Trigger"; }
/// @endcond