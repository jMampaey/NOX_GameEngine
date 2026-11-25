#include <doctest/doctest.h>
#include "collider_shapes.hpp"
#include "math.hpp"
#include "module_loader.hpp"
#include "physics_sync.hpp"
#include "scene_manager.hpp"

#include <cmath>
#include <vector>

// ── Colliders in the Scene view (roadmap: Demo scene, step 0) ──────────────
// The collider Edit mode draws for an entity (Colliders::BodyFor) is the body
// Play creates: checked against the real engine.physics.dll, reading it back
// with GetDebugBodies the way the collider overlay does. Then which entities
// Colliders::Collect shows.

using namespace nox::editor;

namespace {

bool Near(const float a, const float b, const float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
bool Near(const vec3& a, const vec3& b, const float eps = 1e-3f) {
    return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
}

// Row-vector transform, as the overlay draws with (debug_draw_module.cpp)
vec3 TransformPoint(const mat4& m, const vec3& p) {
    return {p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
            p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
            p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2]};
}

// Two descriptions draw the same lines: same shape, size, colour inputs and
// pose. Euler angles can differ for the same rotation (Jolt hands back its
// own), so the pose is compared by where it puts three points
void CheckSameBody(const DebugBodyInfo& a, const DebugBodyInfo& b) {
    CHECK(a.shape == b.shape);
    CHECK(a.motionType == b.motionType);
    CHECK(a.sensor == b.sensor);
    CHECK(Near(a.halfExtents, b.halfExtents));
    const mat4 ma = Math::TRS(a.position, a.eulerDegrees, {1.f, 1.f, 1.f});
    const mat4 mb = Math::TRS(b.position, b.eulerDegrees, {1.f, 1.f, 1.f});
    for (const vec3& p : {vec3{0.f, 0.f, 0.f}, vec3{1.f, 0.f, 0.f}, vec3{0.f, 1.f, 0.f}, vec3{0.f, 0.f, 1.f}})
        CHECK(Near(TransformPoint(ma, p), TransformPoint(mb, p)));
}

struct ColliderWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;
    SceneManager           scene;
    PhysicsSync            sync;

    ColliderWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, 0.f, 0.f})); // no gravity: bodies stay where Begin put them
    }
    ~ColliderWorld() {
        sync.End();
        if (!physics) return;
        physics->Shutdown();
        module.Destroy(physics);
    }

    EntityID AddBody(const RigidBodyDesc& desc, const vec3& position = {}, const vec3& rotation = {}) {
        const EntityID e = scene.CreateEntity("Body");
        scene.SetLocalPosition(e, position);
        scene.SetLocalRotation(e, rotation);
        scene.SetRigidBody(e, &desc);
        return e;
    }

    // What Play creates for the scene's only collider, as the overlay reads it
    DebugBodyInfo PlayBody() {
        REQUIRE(sync.Begin(&scene, physics) <= 1);
        DebugBodyInfo bodies[4];
        REQUIRE(physics->GetDebugBodies(bodies, 4) == 1);
        return bodies[0];
    }

    DebugBodyInfo EditBody(const EntityID e) {
        DebugBodyInfo info;
        REQUIRE(Colliders::BodyFor(&scene, e, info));
        return info;
    }
};

std::vector<DebugBodyInfo> Collect(IScene* scene, const std::vector<EntityID>& selection,
                                   const Colliders::OtherFilter* others) {
    std::vector<DebugBodyInfo> out;
    std::vector<EntityID>      scratch;
    Colliders::Collect(scene, selection, others, out, scratch);
    return out;
}

} // namespace

TEST_SUITE("Colliders") {

    TEST_CASE("A box rigidbody is drawn as Play creates it, rotation included") {
        ColliderWorld w;
        RigidBodyDesc desc;
        desc.motion      = MotionType::Static;
        desc.halfExtents = {3.f, 0.25f, 1.5f};
        const EntityID wall = w.AddBody(desc, {1.f, 2.f, -4.f}, {0.f, 30.f, 10.f});

        const DebugBodyInfo edit = w.EditBody(wall);
        CHECK(edit.shape == ShapeType::Box);
        CHECK(Near(edit.halfExtents, {3.f, 0.25f, 1.5f}));
        CheckSameBody(edit, w.PlayBody());
    }

    TEST_CASE("A sphere rigidbody is drawn as Play creates it") {
        ColliderWorld w;
        RigidBodyDesc desc;
        desc.shape  = ShapeType::Sphere;
        desc.radius = 0.75f;
        const EntityID ball = w.AddBody(desc, {0.f, 1.f, 0.f});

        const DebugBodyInfo edit = w.EditBody(ball);
        CHECK(Near(edit.halfExtents, {0.75f, 0.75f, 0.75f}));
        CheckSameBody(edit, w.PlayBody());
    }

    TEST_CASE("A kinematic capsule rigidbody is drawn as Play creates it") {
        ColliderWorld w;
        RigidBodyDesc desc;
        desc.shape      = ShapeType::Capsule;
        desc.motion     = MotionType::Kinematic;
        desc.radius     = 0.4f;
        desc.halfHeight = 0.6f;
        const EntityID pillar = w.AddBody(desc, {2.f, 0.f, 2.f}, {90.f, 0.f, 0.f});

        const DebugBodyInfo edit = w.EditBody(pillar);
        CHECK(Near(edit.halfExtents, {0.4f, 1.0f, 0.4f})); // (r, half cylinder + r, r)
        CHECK(edit.motionType == MotionType::Kinematic);
        CheckSameBody(edit, w.PlayBody());
    }

    TEST_CASE("A trigger is a static sensor, as in Play") {
        ColliderWorld w;
        const EntityID gate = w.scene.CreateEntity("Gate");
        w.scene.SetLocalPosition(gate, {0.f, 1.f, 5.f});
        TriggerDesc* trigger = w.scene.Add<TriggerDesc>(gate);
        REQUIRE(trigger != nullptr);
        trigger->halfExtents = {2.f, 1.f, 0.5f};

        const DebugBodyInfo edit = w.EditBody(gate);
        CHECK(edit.sensor); // drawn yellow
        CHECK(edit.motionType == MotionType::Static);
        CheckSameBody(edit, w.PlayBody());
    }

    TEST_CASE("A character controller is drawn as the overlay draws a character") {
        ColliderWorld w;
        const EntityID player = w.scene.CreateEntity("Player");
        w.scene.SetLocalPosition(player, {1.f, 0.f, 3.f});
        w.scene.SetLocalRotation(player, {0.f, 45.f, 0.f}); // characters never turn their capsule
        CharacterControllerDesc* controller = w.scene.Add<CharacterControllerDesc>(player);
        REQUIRE(controller != nullptr);

        const DebugBodyInfo edit = w.EditBody(player);
        CHECK(edit.shape == ShapeType::Capsule);
        CHECK(Near(edit.position, {1.f, controller->height * 0.5f, 3.f})); // centre above the feet
        CheckSameBody(edit, w.PlayBody());
    }

    TEST_CASE("An offset collider is drawn where Play puts it, turning with the entity") {
        ColliderWorld w;
        RigidBodyDesc desc;
        desc.motion      = MotionType::Static;
        desc.halfExtents = {5.f, 0.1f, 5.f};
        desc.offset      = {1.f, -0.1f, 0.f}; // a thin floor whose surface is the entity's origin
        const EntityID floor = w.AddBody(desc, {0.f, 2.f, 0.f}, {0.f, 90.f, 0.f});

        const DebugBodyInfo edit = w.EditBody(floor);
        CHECK(Near(edit.position.y, 1.9f));
        CHECK(Near(std::fabs(edit.position.z), 1.f)); // +X turned 90 degrees about Y
        CHECK(Near(edit.position.x, 0.f));
        CheckSameBody(edit, w.PlayBody());
    }

    TEST_CASE("The physics body really is at the offset: a ray finds its top there") {
        ColliderWorld w;
        RigidBodyDesc desc;
        desc.motion      = MotionType::Static;
        desc.halfExtents = {0.5f, 0.5f, 0.5f};
        desc.offset      = {3.f, 0.f, 0.f};
        w.AddBody(desc);
        REQUIRE(w.sync.Begin(&w.scene, w.physics) == 1);

        RayHit hit;
        CHECK_FALSE(w.physics->RayCast({0.f, 5.f, 0.f}, {0.f, -1.f, 0.f}, 10.f, LAYER_MASK_ALL, &hit)); // not at the origin
        REQUIRE(w.physics->RayCast({3.f, 5.f, 0.f}, {0.f, -1.f, 0.f}, 10.f, LAYER_MASK_ALL, &hit));
        CHECK(Near(hit.point.y, 0.5f));
    }

    TEST_CASE("A trigger's offset is drawn where Play puts it") {
        ColliderWorld  w;
        const EntityID gate = w.scene.CreateEntity("Gate");
        w.scene.SetLocalPosition(gate, {0.f, 0.f, 5.f});
        TriggerDesc* trigger = w.scene.Add<TriggerDesc>(gate);
        REQUIRE(trigger != nullptr);
        trigger->offset = {0.f, 1.f, 0.f};

        const DebugBodyInfo edit = w.EditBody(gate);
        CHECK(Near(edit.position, {0.f, 1.f, 5.f}));
        CheckSameBody(edit, w.PlayBody());
    }

    TEST_CASE("Scale changes nothing, as in Play") {
        ColliderWorld w;
        const RigidBodyDesc desc;
        const EntityID      box = w.AddBody(desc);
        w.scene.SetLocalScale(box, {4.f, 4.f, 4.f});
        CHECK(Near(w.EditBody(box).halfExtents, {0.5f, 0.5f, 0.5f}));
    }

    TEST_CASE("A parented collider isn't drawn: Play makes no body for it") {
        ColliderWorld  w;
        const EntityID parent = w.scene.CreateEntity("Room");
        const EntityID crate  = w.AddBody(RigidBodyDesc{});
        w.scene.SetParent(crate, parent);

        DebugBodyInfo info;
        CHECK_FALSE(Colliders::BodyFor(&w.scene, crate, info));
        CHECK(w.sync.Begin(&w.scene, w.physics) == 0);
    }

    TEST_CASE("A rigidbody wins over a trigger, a controller over both") {
        ColliderWorld  w;
        const EntityID e = w.AddBody(RigidBodyDesc{});
        REQUIRE(w.scene.Add<TriggerDesc>(e) != nullptr);
        CHECK_FALSE(w.EditBody(e).sensor);
        CHECK(w.EditBody(e).motionType == MotionType::Dynamic);

        REQUIRE(w.scene.Add<CharacterControllerDesc>(e) != nullptr);
        CHECK(w.EditBody(e).motionType == MotionType::Kinematic);
        CHECK(w.EditBody(e).shape == ShapeType::Capsule);
    }

    TEST_CASE("No collider, no scene or no entity: nothing") {
        SceneManager scene;
        scene.Init();
        const EntityID empty = scene.CreateEntity("Empty");

        DebugBodyInfo info;
        CHECK_FALSE(Colliders::BodyFor(&scene, empty, info));
        CHECK_FALSE(Colliders::BodyFor(&scene, INVALID_ENTITY, info));
        CHECK_FALSE(Colliders::BodyFor(nullptr, empty, info));
        CHECK(Collect(nullptr, {empty}, nullptr).empty());
    }

    TEST_CASE("Selected colliders always, the others only when asked for") {
        SceneManager scene;
        scene.Init();
        RigidBodyDesc dynamicBox; // dynamic by default
        RigidBodyDesc floor;
        floor.motion = MotionType::Static;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        const EntityID c = scene.CreateEntity("C");
        scene.SetRigidBody(a, &dynamicBox);
        scene.SetRigidBody(b, &floor);
        scene.SetRigidBody(c, &dynamicBox);
        scene.SetLocalPosition(c, {7.f, 0.f, 0.f});

        // Debug drawing off: the selection only
        std::vector<DebugBodyInfo> shown = Collect(&scene, {c}, nullptr);
        REQUIRE(shown.size() == 1);
        CHECK(shown[0].position.x == 7.f);

        // On: everyone, the selection first and not twice
        const Colliders::OtherFilter all;
        shown = Collect(&scene, {c}, &all);
        REQUIRE(shown.size() == 3);
        CHECK(shown[0].position.x == 7.f);

        // The overlay's motion filters apply to the others, never to the selection
        Colliders::OtherFilter noStatic;
        noStatic.statics = false;
        shown = Collect(&scene, {b}, &noStatic);
        REQUIRE(shown.size() == 3); // b is static but selected
        CHECK(shown[0].motionType == MotionType::Static);
        shown = Collect(&scene, {a}, &noStatic);
        CHECK(shown.size() == 2); // a and c; b hidden
    }

        TEST_CASE("In Play with the overlay on, only the selected colliders its filter hides") {
        SceneManager scene;
        scene.Init();
        RigidBodyDesc dynamicBox; // dynamic by default
        RigidBodyDesc floor;
        floor.motion = MotionType::Static;
        TriggerDesc gate; // a static sensor
        const EntityID box     = scene.CreateEntity("Box");
        const EntityID ground  = scene.CreateEntity("Ground");
        const EntityID trigger = scene.CreateEntity("Trigger");
        scene.SetRigidBody(box, &dynamicBox);
        scene.SetRigidBody(ground, &floor);
        REQUIRE(scene.Add<TriggerDesc>(trigger) != nullptr);
        *scene.Get<TriggerDesc>(trigger) = gate;

        auto forView = [&](const std::vector<EntityID>& selection, const bool overlay, const bool playing,
                           const Colliders::OtherFilter& filter) {
            std::vector<DebugBodyInfo> out;
            std::vector<EntityID>      scratch;
            Colliders::CollectForView(&scene, selection, overlay, playing, filter, out, scratch);
            return out;
        };

        Colliders::OtherFilter noStatic;
        noStatic.statics = false;

        // The bug: a selected static trigger with "Static" unchecked drew nothing in Play
        auto shown = forView({trigger}, true, true, noStatic);
        REQUIRE(shown.size() == 1);
        CHECK(shown[0].sensor);

        // A selected body the overlay shows is left to the overlay: not drawn twice
        CHECK(forView({box}, true, true, noStatic).empty());

        // Unselected colliders are never added in Play with the overlay on
        CHECK(forView({}, true, true, Colliders::OtherFilter{}).empty());

        // Play with the overlay off: the selection, as in Edit mode
        CHECK(forView({box, ground}, false, true, noStatic).size() == 2);

        // Edit mode with the overlay on: unchanged (selection + filtered others)
        CHECK(forView({ground}, true, false, noStatic).size() == 2); // ground (selected) + box; trigger hidden
    }
}   