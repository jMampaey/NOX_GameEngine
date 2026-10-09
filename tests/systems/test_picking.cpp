#include <doctest/doctest.h>
#include "picking.hpp"
#include "camera_math.hpp"
#include "scene_manager.hpp"
#include "math.hpp"

#include <cmath>

// ── Picking tests (Phase 15, Step 3) ───────────────────────────────────────
// Real SceneManager, no renderer: every mesh is a unit cube (-0.5..0.5) via the
// bounds callback, except kUnloadedMesh, which has no bounds (not loaded).

namespace {

constexpr float kEps = 1e-3f;
bool Near(const float a, const float b) { return fabsf(a - b) < kEps; }
bool Near(const vec3& a, const vec3& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }

const AssetID kCubeMesh     = {0x1111111111114111ull, 0x8111111111111111ull};
const AssetID kUnloadedMesh = {0x2222222222224222ull, 0x8222222222222222ull};

bool UnitCubeBounds(const AssetID& mesh, vec3* outMin, vec3* outMax) {
    if (mesh == kUnloadedMesh) return false;
    *outMin = {-0.5f, -0.5f, -0.5f};
    *outMax = {0.5f, 0.5f, 0.5f};
    return true;
}

EntityID AddCube(SceneManager& scene, const char* name, const vec3& position, const vec3& rotation = {},
                 const vec3& scale = {1.f, 1.f, 1.f}) {
    const EntityID e = scene.CreateEntity(name);
    scene.SetLocalPosition(e, position);
    scene.SetLocalRotation(e, rotation);
    scene.SetLocalScale(e, scale);
    scene.SetMesh(e, kCubeMesh);
    return e;
}

// Down -Z from the origin, like a camera at rest
Ray ForwardRay(const vec3& origin = {}) { return {origin, {0.f, 0.f, -1.f}}; }

} // namespace

TEST_SUITE("Picking - ray vs box") {
    TEST_CASE("Hit in front returns the distance to the near face") {
        float t = -1.f;
        REQUIRE(Picking::IntersectAABB({0.f, 0.f, 5.f}, {0.f, 0.f, -1.f}, {-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f}, &t));
        CHECK(Near(t, 4.f));
    }

    TEST_CASE("Miss beside the box") {
        CHECK_FALSE(Picking::IntersectAABB({3.f, 0.f, 5.f}, {0.f, 0.f, -1.f}, {-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f},
                                           nullptr));
    }

    TEST_CASE("Box behind the origin is not hit") {
        CHECK_FALSE(Picking::IntersectAABB({0.f, 0.f, 5.f}, {0.f, 0.f, 1.f}, {-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f},
                                           nullptr));
    }

    TEST_CASE("Origin inside the box hits at distance 0") {
        float t = -1.f;
        REQUIRE(Picking::IntersectAABB({0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f}, &t));
        CHECK(Near(t, 0.f));
    }

    TEST_CASE("Ray parallel to a face: hit inside the slab, miss outside it") {
        CHECK(Picking::IntersectAABB({0.5f, 0.f, 5.f}, {0.f, 0.f, -1.f}, {-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f}, nullptr));
        CHECK_FALSE(Picking::IntersectAABB({1.5f, 0.f, 5.f}, {0.f, 0.f, -1.f}, {-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f},
                                           nullptr));
    }
}

TEST_SUITE("Picking - ray from the viewport") {
    TEST_CASE("The centre of the view is the camera's forward axis, starting on the near plane") {
        CameraDesc desc;
        const mat4 view = CameraMath::ViewFromWorld(Math::Identity());
        const mat4 proj = CameraMath::Projection(desc, 16.f / 9.f);

        const Ray ray = Picking::RayFromViewport(0.f, 0.f, view, proj);
        CHECK(Near(ray.direction, vec3{0.f, 0.f, -1.f}));
        CHECK(Near(ray.origin, vec3{0.f, 0.f, -desc.nearPlane}));
    }

    TEST_CASE("Right and up in NDC point right and up in the world") {
        CameraDesc desc;
        const mat4 view = CameraMath::ViewFromWorld(Math::Identity());
        const mat4 proj = CameraMath::Projection(desc, 1.f);

        CHECK(Picking::RayFromViewport(0.5f, 0.f, view, proj).direction.x > 0.f);
        CHECK(Picking::RayFromViewport(0.f, 0.5f, view, proj).direction.y > 0.f);
        CHECK(Near(Math::Length(Picking::RayFromViewport(0.7f, -0.3f, view, proj).direction), 1.f));
    }

    TEST_CASE("A ray through a projected point hits that point") {
        // Project a world point, then unproject its NDC: the ray passes through it
        const mat4 view = CameraMath::ViewFromWorld(Math::TRS({1.f, 2.f, 3.f}, {-10.f, 25.f, 0.f}, {1.f, 1.f, 1.f}));
        const mat4 proj = CameraMath::Projection(CameraDesc{}, 16.f / 9.f);
        const mat4 vp   = Math::MatMul(view, proj);

        const vec3  p  = {0.f, 0.5f, -4.f};
        const float cx = p.x * vp.m[0][0] + p.y * vp.m[1][0] + p.z * vp.m[2][0] + vp.m[3][0];
        const float cy = p.x * vp.m[0][1] + p.y * vp.m[1][1] + p.z * vp.m[2][1] + vp.m[3][1];
        const float cw = p.x * vp.m[0][3] + p.y * vp.m[1][3] + p.z * vp.m[2][3] + vp.m[3][3];
        REQUIRE(cw > 0.f);

        const Ray  ray      = Picking::RayFromViewport(cx / cw, cy / cw, view, proj);
        const vec3 toPoint  = p - ray.origin;
        const float along   = Math::Dot(toPoint, ray.direction);
        const vec3 closest  = ray.origin + ray.direction * along;
        CHECK(Near(closest, p));
    }
}

TEST_SUITE("Picking - entities") {
    TEST_CASE("Empty scene and a miss return INVALID_ENTITY") {
        SceneManager scene;
        CHECK(Picking::PickEntity(&scene, ForwardRay(), UnitCubeBounds) == INVALID_ENTITY);

        AddCube(scene, "Box", {0.f, 0.f, -5.f});
        CHECK(Picking::PickEntity(&scene, {{0.f, 0.f, 0.f}, {0.f, 0.f, 1.f}}, UnitCubeBounds) == INVALID_ENTITY);
    }

    TEST_CASE("The closest of two boxes wins, with the world distance") {
        SceneManager   scene;
        const EntityID farBox  = AddCube(scene, "Far", {0.f, 0.f, -10.f});
        const EntityID nearBox = AddCube(scene, "Near", {0.f, 0.f, -5.f});
        (void)farBox;

        float distance = -1.f;
        CHECK(Picking::PickEntity(&scene, ForwardRay(), UnitCubeBounds, &distance) == nearBox);
        CHECK(Near(distance, 4.5f));
    }

    TEST_CASE("Scale grows the pickable box, and the distance stays in world units") {
        SceneManager   scene;
        const EntityID wide = AddCube(scene, "Wide", {0.f, 0.f, -5.f}, {}, {4.f, 1.f, 2.f});

        float distance = -1.f;
        CHECK(Picking::PickEntity(&scene, ForwardRay({1.5f, 0.f, 0.f}), UnitCubeBounds, &distance) == wide);
        CHECK(Near(distance, 4.f)); // near face at z = -5 + 1
        CHECK(Picking::PickEntity(&scene, ForwardRay({2.5f, 0.f, 0.f}), UnitCubeBounds) == INVALID_ENTITY);
    }

    TEST_CASE("Rotation turns the box: a long box rotated 90 degrees about Y is long along Z") {
        SceneManager scene;
        AddCube(scene, "Rotated", {0.f, 0.f, -5.f}, {0.f, 90.f, 0.f}, {4.f, 1.f, 1.f});

        // Now 1 wide in X: x = 1.5 misses, and the near face is 2 closer
        CHECK(Picking::PickEntity(&scene, ForwardRay({1.5f, 0.f, 0.f}), UnitCubeBounds) == INVALID_ENTITY);
        float distance = -1.f;
        CHECK(Picking::PickEntity(&scene, ForwardRay(), UnitCubeBounds, &distance) != INVALID_ENTITY);
        CHECK(Near(distance, 3.f));
    }

    TEST_CASE("Children are picked at their world position") {
        SceneManager   scene;
        const EntityID parent = AddCube(scene, "Parent", {0.f, 0.f, -5.f});
        const EntityID child  = AddCube(scene, "Child", {3.f, 0.f, 0.f});
        scene.SetParent(child, parent);

        CHECK(Picking::PickEntity(&scene, ForwardRay({3.f, 0.f, 0.f}), UnitCubeBounds) == child);
        CHECK(Picking::PickEntity(&scene, ForwardRay(), UnitCubeBounds) == parent);
    }

    TEST_CASE("Entities without a mesh, with an unloaded mesh or with zero scale are skipped") {
        SceneManager scene;
        scene.CreateEntity("No mesh");
        const EntityID unloaded = AddCube(scene, "Unloaded", {0.f, 0.f, -3.f});
        scene.SetMesh(unloaded, kUnloadedMesh);
        AddCube(scene, "Flat", {0.f, 0.f, -4.f}, {}, {1.f, 0.f, 1.f});
        const EntityID visible = AddCube(scene, "Visible", {0.f, 0.f, -8.f});

        CHECK(Picking::PickEntity(&scene, ForwardRay(), UnitCubeBounds) == visible);
    }
}

TEST_SUITE("Picking - hierarchy") {
    // Root > Arm > Hand, plus a second branch Root > Leg, and a lone Box
    struct Tree {
        SceneManager scene;
        EntityID     root = INVALID_ENTITY, arm = INVALID_ENTITY, hand = INVALID_ENTITY, leg = INVALID_ENTITY,
                     box = INVALID_ENTITY;
        Tree() {
            root = scene.CreateEntity("Root");
            arm  = scene.CreateEntity("Arm");
            hand = scene.CreateEntity("Hand");
            leg  = scene.CreateEntity("Leg");
            box  = scene.CreateEntity("Box");
            scene.SetParent(arm, root);
            scene.SetParent(hand, arm);
            scene.SetParent(leg, root);
        }
        EntityID Click(const EntityID hit, const EntityID selected, const bool alt = false) {
            return Picking::SelectInHierarchy(&scene, hit, selected, alt);
        }
    };

    TEST_CASE("The first click on a child selects the root of its hierarchy") {
        Tree t;
        CHECK(t.Click(t.hand, INVALID_ENTITY) == t.root);
        CHECK(t.Click(t.hand, t.box) == t.root); // something unrelated was selected
    }

    TEST_CASE("Each further click goes one level deeper, then back to the root") {
        Tree t;
        EntityID selected = t.Click(t.hand, INVALID_ENTITY);
        CHECK(selected == t.root);
        selected = t.Click(t.hand, selected);
        CHECK(selected == t.arm);
        selected = t.Click(t.hand, selected);
        CHECK(selected == t.hand);
        selected = t.Click(t.hand, selected);
        CHECK(selected == t.root); // the hit itself was selected: start again
    }

    TEST_CASE("With the root selected, another branch drills into that branch") {
        Tree t;
        CHECK(t.Click(t.leg, t.root) == t.leg);
        CHECK(t.Click(t.hand, t.leg) == t.root); // leg isn't on the path to hand
    }

    TEST_CASE("Alt selects the hit directly, a lone entity selects itself, empty space stays empty") {
        Tree t;
        CHECK(t.Click(t.hand, INVALID_ENTITY, true) == t.hand);
        CHECK(t.Click(t.box, INVALID_ENTITY) == t.box);
        CHECK(t.Click(t.box, t.box) == t.box);
        CHECK(t.Click(INVALID_ENTITY, t.root) == INVALID_ENTITY);
        CHECK(Picking::SelectInHierarchy(nullptr, t.hand, INVALID_ENTITY, false) == t.hand);
    }
}