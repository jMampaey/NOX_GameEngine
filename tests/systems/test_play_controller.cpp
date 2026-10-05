#include <doctest/doctest.h>
#include "play_controller.hpp"
#include "scene_manager.hpp"
#include "module_loader.hpp"

#include <cmath>
#include <cstring>

// ── PlayController tests (Phase 14, Step 5) ────────────────────────────────
// Real scene, real engine.physics.dll, and a counting fake game: Play steps
// physics and the game, Pause freezes both, Stop puts the authored scene back
// exactly as it was.

namespace {

// Counts Update calls and the time it was given — nothing else
struct CountingGame : IGameModule {
    int   updates = 0;
    float time    = 0.f;

    bool Init(const GameContext&) override { return true; }
    void Shutdown() override {}
    void Update(const float dt) override {
        ++updates;
        time += dt;
    }
    void SaveState(StateBlob&) override {}
    void LoadState(const StateBlob&) override {}
};

// The box's material asset (only its ID matters: Stop must restore the reference)
const AssetID kCheckerMaterial = {0xC4EC4E5000000001ull, 0x8000000000000001ull};

struct PlayWorld {
    ScopedModule<IPhysics> module;
    IPhysics*              physics = nullptr;
    SceneManager           scene;
    MaterialRegistry       materials;
    MeshRegistry           meshes;
    TextureRegistry        textures;
    PlayController         play;
    CountingGame           game;
    int                    restored = 0;

    PlayWorld() {
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));
        play.Init(&scene, physics, &materials, &meshes, &textures);
        play.onSceneRestored = [this] { ++restored; };

        // default.noxscene: a static floor and a dynamic box at y = 5
        const EntityID floor = scene.CreateEntity("Floor");
        scene.SetSiblingOrder(floor, 0);
        scene.SetLocalPosition(floor, {0.f, -1.f, 0.f});
        RigidBodyDesc floorBody;
        floorBody.motion      = MotionType::Static;
        floorBody.halfExtents = {10.f, 0.5f, 10.f};
        scene.SetRigidBody(floor, &floorBody);

        const EntityID box = scene.CreateEntity("Box");
        scene.SetSiblingOrder(box, 1);
        scene.SetLocalPosition(box, {0.25f, 5.f, -0.5f});
        scene.SetLocalRotation(box, {10.f, 20.f, 30.f});
        scene.SetMaterial(box, kCheckerMaterial, 0xFF0000FF);
        const RigidBodyDesc boxBody;
        scene.SetRigidBody(box, &boxBody);
    }

    ~PlayWorld() {
        if (!physics) return;
        if (!play.IsEditing()) play.Stop();
        physics->Shutdown();
        module.Destroy(physics);
    }

    vec3 Position(const char* name) {
        vec3 p, r, s;
        scene.GetLocalTransform(scene.FindEntityByName(name), &p, &r, &s);
        return p;
    }

    vec3 Rotation(const char* name) {
        vec3 p, r, s;
        scene.GetLocalTransform(scene.FindEntityByName(name), &p, &r, &s);
        return r;
    }

    void Frames(const int count, const float dt = 1.f / 60.f) {
        for (int i = 0; i < count; ++i) play.Update(dt, &game);
    }
};

} // namespace

TEST_SUITE("PlayController") {

    TEST_CASE("Edit mode runs neither physics nor the game") {
        PlayWorld w;
        w.Frames(60);
        CHECK(w.game.updates == 0);
        CHECK(w.Position("Box") == vec3{0.25f, 5.f, -0.5f});
        CHECK(w.play.BodyCount() == 0);
    }

    TEST_CASE("Play creates the bodies, and every frame steps physics and the game") {
        PlayWorld w;
        REQUIRE(w.play.Play());
        CHECK(w.play.Current() == PlayController::Mode::Play);
        CHECK(w.play.BodyCount() == 2);

        w.Frames(30);
        CHECK(w.game.updates == 30);
        CHECK(w.Position("Box").y < 5.f); // falling
    }

    TEST_CASE("Stop restores the authored scene exactly and destroys the bodies") {
        PlayWorld w;
        REQUIRE(w.play.Play());
        w.Frames(120); // the box falls and tumbles onto the floor

        // Play-time changes that must not survive
        w.scene.SetEntityName(w.scene.FindEntityByName("Floor"), "Renamed");
        w.scene.CreateEntity("SpawnedWhilePlaying");
        // (a material's own edits are asset edits, not scene state — Phase 19)
        w.scene.SetMaterial(w.scene.FindEntityByName("Box"), AssetID::Generate(), 0xFF00FF00);

        w.play.Stop();
        CHECK(w.play.IsEditing());
        CHECK(w.play.BodyCount() == 0);
        CHECK(w.restored == 1);

        CHECK(w.Position("Box") == vec3{0.25f, 5.f, -0.5f}); // exact
        CHECK(w.Rotation("Box") == vec3{10.f, 20.f, 30.f});
        CHECK(w.scene.FindEntityByName("Floor") != INVALID_ENTITY);
        CHECK(w.scene.FindEntityByName("SpawnedWhilePlaying") == INVALID_ENTITY);
        CHECK(w.scene.GetAllEntities(nullptr, 0) == 2);

        AssetID  material;
        uint32_t tint = 0;
        w.scene.GetMaterial(w.scene.FindEntityByName("Box"), &material, &tint);
        CHECK(material == kCheckerMaterial);
        CHECK(tint == 0xFF0000FF);
    }

    TEST_CASE("Pause freezes physics and the game, Step advances exactly one frame") {
        PlayWorld w;
        REQUIRE(w.play.Play());
        w.Frames(10);
        w.play.Pause();
        CHECK(w.play.Current() == PlayController::Mode::Paused);

        const vec3 frozen = w.Position("Box");
        const int  updates = w.game.updates;
        w.Frames(30);
        CHECK(w.Position("Box") == frozen);
        CHECK(w.game.updates == updates);

        w.play.StepOnce();
        w.Frames(5); // only the first of these steps
        CHECK(w.game.updates == updates + 1);
        CHECK(w.game.time > 0.f);
        CHECK(w.Position("Box") != frozen);

        w.play.Resume();
        w.Frames(3);
        CHECK(w.game.updates == updates + 4);
    }

    TEST_CASE("A transform edit while playing teleports the body") {
        PlayWorld w;
        REQUIRE(w.play.Play());
        w.Frames(20);

        const EntityID box = w.scene.FindEntityByName("Box");
        w.scene.SetLocalPosition(box, {4.f, 12.f, 3.f}); // what the inspector does
        w.play.OnTransformEdited(box);
        w.play.Update(1.f / 600.f, &w.game);

        const vec3 p = w.Position("Box");
        CHECK(fabsf(p.x - 4.f) < 0.01f);
        CHECK(fabsf(p.y - 12.f) < 0.01f);
        CHECK(fabsf(p.z - 3.f) < 0.01f);
    }

    TEST_CASE("Play twice, Stop in Edit, and Pause / Step / Resume outside Play are ignored") {
        PlayWorld w;
        w.play.Stop();     // Edit: nothing to stop
        w.play.Pause();
        w.play.Resume();
        w.play.StepOnce();
        CHECK(w.play.IsEditing());
        CHECK(w.restored == 0);

        REQUIRE(w.play.Play());
        CHECK_FALSE(w.play.Play()); // already playing
        CHECK(w.play.BodyCount() == 2);

        w.play.Stop();
        CHECK(w.restored == 1);
    }

    TEST_CASE("Play -> Stop repeatedly always returns to the same scene") {
        PlayWorld w;
        for (int round = 0; round < 5; ++round) {
            CAPTURE(round);
            REQUIRE(w.play.Play());
            w.Frames(40);
            w.play.Stop();
            CHECK(w.Position("Box") == vec3{0.25f, 5.f, -0.5f});
            CHECK(w.scene.GetAllEntities(nullptr, 0) == 2);
            CHECK(w.materials.Count() == 1);
        }
        DebugBodyInfo bodies[8];
        CHECK(w.physics->GetDebugBodies(bodies, 8) == 0);
    }

    TEST_CASE("Without a game loaded, Play still simulates the scene") {
        PlayWorld w;
        REQUIRE(w.play.Play());
        for (int i = 0; i < 30; ++i) w.play.Update(1.f / 60.f, nullptr);
        CHECK(w.Position("Box").y < 5.f);
    }
}