#include <doctest/doctest.h>
#include "camera_rig.hpp"
#include "physics_sync.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"
#include "module_loader.hpp"

#include <cmath>
#include <string>

// ── Follow camera (Phase 29, Step 5) ───────────────────────────────────────
// CameraRig's math on its own (orbit, clamp, distance easing), then Update on
// a real scene: following, the lag, and the real engine.physics.dll pulling
// the camera in front of a wall. Look input is tested through ApplyLook; the
// Update tests pass no input (cameras then only follow).

namespace {

constexpr float kFrame = 1.f / 60.f;

bool Near(const float a, const float b, const float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

bool Near(const vec3& a, const vec3& b, const float eps = 1e-3f) {
    return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
}

float Distance(const vec3& a, const vec3& b) {
    const vec3 d = a - b;
    return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

struct RigScene {
    SceneManager scene;
    EntityID     player = INVALID_ENTITY;
    EntityID     camera = INVALID_ENTITY;

    // Player at the origin, a follow camera with no lag looking straight ahead
    explicit RigScene(const float followLag = 0.f) {
        player = scene.CreateEntity("Player");
        camera = scene.CreateEntity("Camera");
        ThirdPersonCameraComponent* rig = scene.Add<ThirdPersonCameraComponent>(camera);
        REQUIRE(rig != nullptr);
        rig->target    = scene.GetEntityUUID(player);
        rig->followLag = followLag;
        rig->pitch     = 0.f;
        rig->yaw       = 0.f;
    }

    ThirdPersonCameraComponent& Rig() {
        ThirdPersonCameraComponent* rig = scene.Get<ThirdPersonCameraComponent>(camera);
        REQUIRE(rig != nullptr);
        return *rig;
    }

    vec3 PositionOf(const EntityID e) {
        vec3 p, r, s;
        scene.GetLocalTransform(e, &p, &r, &s);
        return p;
    }

    vec3 RotationOf(const EntityID e) {
        vec3 p, r, s;
        scene.GetLocalTransform(e, &p, &r, &s);
        return r;
    }

    vec3 Pivot() { return PositionOf(player) + Rig().pivotOffset; }
};

} // namespace

TEST_SUITE("CameraRig - math") {

    TEST_CASE("Forward follows the transform convention: yaw 0 looks down -Z, positive yaw turns towards -X") {
        CHECK(Near(CameraRig::Forward(0.f, 0.f), {0.f, 0.f, -1.f}));
        CHECK(Near(CameraRig::Forward(90.f, 0.f), {-1.f, 0.f, 0.f}));
        CHECK(Near(CameraRig::Forward(0.f, -90.f), {0.f, -1.f, 0.f})); // negative pitch looks down
    }

    TEST_CASE("Mouse right turns right, mouse down looks down, scaled by the sensitivity") {
        ThirdPersonCameraDesc camera;
        camera.yaw              = 0.f;
        camera.pitch            = 0.f;
        camera.mouseSensitivity = 0.5f;
        CameraRig::ApplyLook(camera, {10.f, 4.f}, {}, kFrame);
        CHECK(Near(camera.yaw, -5.f));
        CHECK(Near(camera.pitch, -2.f));
    }

    TEST_CASE("The stick turns at stickSpeed and looks up at stickPitchSpeed degrees per second") {
        ThirdPersonCameraDesc camera;
        camera.yaw             = 0.f;
        camera.pitch           = 0.f;
        camera.stickSpeed      = 120.f;
        camera.stickPitchSpeed = 40.f;
        CameraRig::ApplyLook(camera, {}, {1.f, 0.5f}, 0.5f);
        CHECK(Near(camera.yaw, -60.f));  // 1 x 120 x 0.5
        CHECK(Near(camera.pitch, 10.f)); // 0.5 x 40 x 0.5, not stickSpeed
    }

    TEST_CASE("The vertical stick speed defaults to half the horizontal one") {
        const ThirdPersonCameraDesc camera;
        CHECK(camera.stickSpeed == 360.f);
        CHECK(camera.stickPitchSpeed == 180.f);
    }

    TEST_CASE("The mouse ignores both stick speeds") {
        ThirdPersonCameraDesc camera;
        camera.yaw              = 0.f;
        camera.pitch            = 0.f;
        camera.mouseSensitivity = 1.f;
        camera.stickSpeed       = 999.f;
        camera.stickPitchSpeed  = 0.f;
        CameraRig::ApplyLook(camera, {2.f, -3.f}, {}, kFrame);
        CHECK(Near(camera.yaw, -2.f));
        CHECK(Near(camera.pitch, 3.f));
    }

    TEST_CASE("invertY flips the vertical look only") {
        ThirdPersonCameraDesc camera;
        camera.yaw              = 0.f;
        camera.pitch            = 0.f;
        camera.mouseSensitivity = 1.f;
        camera.invertY          = true;
        CameraRig::ApplyLook(camera, {2.f, 3.f}, {}, kFrame);
        CHECK(Near(camera.yaw, -2.f));
        CHECK(Near(camera.pitch, 3.f));
    }

    TEST_CASE("Pitch stays between minPitch and maxPitch") {
        ThirdPersonCameraDesc camera;
        camera.pitch            = 0.f;
        camera.mouseSensitivity = 1.f;
        CameraRig::ApplyLook(camera, {0.f, 1000.f}, {}, kFrame);
        CHECK(camera.pitch == camera.minPitch);
        CameraRig::ApplyLook(camera, {0.f, -1000.f}, {}, kFrame);
        CHECK(camera.pitch == camera.maxPitch);
    }

    TEST_CASE("Yaw wraps into -180..180 instead of growing forever") {
        ThirdPersonCameraDesc camera;
        camera.yaw              = 170.f;
        camera.mouseSensitivity = 1.f;
        CameraRig::ApplyLook(camera, {-20.f, 0.f}, {}, kFrame); // +20 degrees
        CHECK(Near(camera.yaw, -170.f));
    }

    TEST_CASE("Distance: in at once when blocked, back out at returnSpeed, never past what is allowed") {
        CHECK(CameraRig::EaseDistance(4.f, 1.5f, 4.f, kFrame) == 1.5f);
        CHECK(Near(CameraRig::EaseDistance(1.5f, 4.f, 4.f, 0.25f), 2.5f));
        CHECK(CameraRig::EaseDistance(3.9f, 4.f, 4.f, 0.25f) == 4.f);
    }
}

TEST_SUITE("CameraRig - Update") {

    TEST_CASE("Without a scene or a camera nothing happens") {
        CHECK(CameraRig::Update(nullptr, nullptr, nullptr, kFrame) == 0);
        SceneManager scene;
        scene.CreateEntity("Player");
        CHECK(CameraRig::Update(&scene, nullptr, nullptr, kFrame) == 0);
    }

    TEST_CASE("The camera sits distance behind the pivot, looking along its yaw and pitch") {
        RigScene s;
        s.scene.SetLocalPosition(s.player, {2.f, 0.f, 3.f});
        CHECK(CameraRig::Update(&s.scene, nullptr, nullptr, kFrame) == 1);

        const vec3 expected = s.Pivot() + vec3{0.f, 0.f, s.Rig().distance}; // yaw 0: behind is +Z
        CHECK(Near(s.PositionOf(s.camera), expected));
        CHECK(Near(s.RotationOf(s.camera), {0.f, 0.f, 0.f}));
        CHECK(s.Rig().active);
    }

    TEST_CASE("A camera with a missing target stays where it is") {
        RigScene s;
        s.Rig().target = EntityUUID::Generate(); // no entity has it
        s.scene.SetLocalPosition(s.camera, {1.f, 2.f, 3.f});
        CHECK(CameraRig::Update(&s.scene, nullptr, nullptr, kFrame) == 0);
        CHECK(Near(s.PositionOf(s.camera), {1.f, 2.f, 3.f}));
    }

    TEST_CASE("No target set: the camera stays where it is") {
        RigScene s;
        s.Rig().target = INVALID_ENTITY_UUID;
        s.scene.SetLocalPosition(s.camera, {1.f, 2.f, 3.f});
        CHECK(CameraRig::Update(&s.scene, nullptr, nullptr, kFrame) == 0);
        CHECK(Near(s.PositionOf(s.camera), {1.f, 2.f, 3.f}));
    }

    TEST_CASE("The target is a UUID: renaming the player keeps the link, and it survives save and load") {
        RigScene s;
        s.scene.SetEntityName(s.player, "Hero");
        CHECK(CameraRig::Update(&s.scene, nullptr, nullptr, kFrame) == 1);

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &s.scene).ok);
        SceneManager loaded;
        REQUIRE(SceneSerializer::LoadFromString(text.data(), text.size(), &loaded).ok);

        const EntityID camera = loaded.FindEntityByName("Camera");
        const EntityID hero   = loaded.FindEntityByName("Hero");
        REQUIRE(camera != INVALID_ENTITY);
        const ThirdPersonCameraComponent* rig = loaded.Get<ThirdPersonCameraComponent>(camera);
        REQUIRE(rig != nullptr);
        CHECK(rig->target == loaded.GetEntityUUID(hero));
        CHECK(rig->stickPitchSpeed == ThirdPersonCameraDesc{}.stickPitchSpeed);
        CHECK(loaded.FindEntityByUUID(rig->target) == hero);
    }

    TEST_CASE("A parented camera is skipped: the rig writes the local transform") {
        RigScene s;
        const EntityID holder = s.scene.CreateEntity("Holder");
        s.scene.SetParent(s.camera, holder);
        CHECK(CameraRig::Update(&s.scene, nullptr, nullptr, kFrame) == 0);
    }

    TEST_CASE("The first frame snaps to the target, then the lag catches up over time") {
        RigScene s(0.1f);
        CameraRig::Update(&s.scene, nullptr, nullptr, kFrame);
        CHECK(Near(s.Rig().smoothedPivot, s.Pivot()));

        s.scene.SetLocalPosition(s.player, {5.f, 0.f, 0.f});
        CameraRig::Update(&s.scene, nullptr, nullptr, kFrame);
        const float behind = Distance(s.Rig().smoothedPivot, s.Pivot());
        CHECK(behind > 0.5f); // lagging
        CHECK(behind < 5.f);  // but moving

        for (int i = 0; i < 120; ++i) CameraRig::Update(&s.scene, nullptr, nullptr, kFrame);
        CHECK(Near(s.Rig().smoothedPivot, s.Pivot(), 1e-2f));
    }

    TEST_CASE("A wall between the player and the camera pulls it in, and it eases back out when gone") {
        ScopedModule<IPhysics> module;
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        IPhysics* physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));

        RigScene s;
        // Static wall 2 m behind the pivot (camera would be at +4 on Z)
        const EntityID wall = s.scene.CreateEntity("Wall");
        s.scene.SetLocalPosition(wall, {0.f, 1.5f, 2.5f});
        RigidBodyDesc desc;
        desc.motion      = MotionType::Static;
        desc.halfExtents = {5.f, 5.f, 0.5f};
        s.scene.SetRigidBody(wall, &desc);

        PhysicsSync sync;
        REQUIRE(sync.Begin(&s.scene, physics) == 1);

        CameraRig::Update(&s.scene, physics, nullptr, kFrame);
        const float pulledIn = s.Rig().currentDistance;
        CHECK(pulledIn < 2.f); // in front of the wall face at z = 2
        CHECK(pulledIn > 1.f);
        CHECK(s.PositionOf(s.camera).z < 2.f);

        // Wall gone: back out gradually, not in one frame
        sync.End();
        CameraRig::Update(&s.scene, physics, nullptr, kFrame);
        CHECK(s.Rig().currentDistance > pulledIn);
        CHECK(s.Rig().currentDistance < s.Rig().distance);
        for (int i = 0; i < 120; ++i) CameraRig::Update(&s.scene, physics, nullptr, kFrame);
        CHECK(s.Rig().currentDistance == s.Rig().distance);

        physics->Shutdown();
        module.Destroy(physics);
    }
}