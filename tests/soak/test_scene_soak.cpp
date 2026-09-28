#include <doctest/doctest.h>
#include "play_controller.hpp"
#include "scene_edit.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"
#include "module_loader.hpp"

#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include <Windows.h>

// ── Scene soak (Phase 14, Step 6) ──────────────────────────────────────────
//
//   1. 1,000 Play -> Stop cycles on the default scene (real Jolt): after every
//      Stop the scene serializes to exactly the text it had before the first
//      Play, and no physics body is left.
//   2. 5,000 random entities — random hierarchy, meshes, materials, tints and
//      rigidbodies of every kind — survive save -> load -> save byte-identically,
//      which also proves the save order is deterministic.
//   3. 2,000 random scene-tree edits (create, create child, duplicate, delete
//      subtree, rename) — then the same round trip must still be exact.
//
// Randomness uses fixed seeds, so a failure always reproduces.

namespace {

std::string Serialize(IScene* scene, const MaterialRegistry* materials) {
    std::string text;
    REQUIRE(SceneSerializer::SaveToString(text, scene, materials).ok);
    return text;
}

DWORD HandleCount() {
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return count;
}

// The floor + box of default.noxscene, plus a few more boxes stacked above the
// floor so that bodies actually collide during the cycles
void BuildDefaultScene(IScene* scene, MaterialRegistry* materials) {
    const MaterialHandle grid    = materials->Create("Grid");
    const MaterialHandle checker = materials->Create("Checker");

    const EntityID floor = SceneEdit::CreateEntity(scene, "Floor");
    scene->SetLocalPosition(floor, {0.f, -1.f, 0.f});
    scene->SetMesh(floor, AssetID::Generate());
    scene->SetMaterial(floor, grid);
    RigidBodyDesc floorBody;
    floorBody.motion      = MotionType::Static;
    floorBody.halfExtents = {10.f, 0.5f, 10.f};
    scene->SetRigidBody(floor, &floorBody);

    for (int i = 0; i < 4; ++i) {
        const EntityID box = SceneEdit::CreateEntity(scene, i == 0 ? "Box" : "Stacked");
        scene->SetLocalPosition(box, {0.1f * static_cast<float>(i), 5.f + 1.5f * static_cast<float>(i), 0.f});
        scene->SetLocalRotation(box, {5.f * static_cast<float>(i), 0.f, 0.f});
        scene->SetMesh(box, AssetID::Generate());
        scene->SetMaterial(box, checker);
        const RigidBodyDesc body;
        scene->SetRigidBody(box, &body);
    }
}

// ── Random scene ───────────────────────────────────────────────────────────

struct RandomScene {
    std::mt19937 rng;
    explicit RandomScene(const uint32_t seed) : rng(seed) {}

    float Float(const float lo, const float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); }
    uint32_t Int(const uint32_t lo, const uint32_t hi) { return std::uniform_int_distribution<uint32_t>(lo, hi)(rng); }
    bool Chance(const float p) { return Float(0.f, 1.f) < p; }

    void RandomComponents(IScene* scene, const EntityID e, const std::vector<MaterialHandle>& materials,
                          const std::vector<AssetID>& meshes) {
        scene->SetLocalPosition(e, {Float(-100.f, 100.f), Float(-100.f, 100.f), Float(-100.f, 100.f)});
        scene->SetLocalRotation(e, {Float(-180.f, 180.f), Float(-180.f, 180.f), Float(-180.f, 180.f)});
        scene->SetLocalScale(e, {Float(0.01f, 10.f), Float(0.01f, 10.f), Float(0.01f, 10.f)});

        if (Chance(0.7f)) scene->SetMesh(e, meshes[Int(0, static_cast<uint32_t>(meshes.size() - 1))]);
        if (Chance(0.6f))
            scene->SetMaterial(e, materials[Int(0, static_cast<uint32_t>(materials.size() - 1))],
                               Chance(0.5f) ? 0xFFFFFFFFu : static_cast<uint32_t>(rng()));
        if (Chance(0.3f)) {
            RigidBodyDesc body;
            body.shape       = static_cast<ShapeType>(Int(0, 2));
            body.motion      = static_cast<MotionType>(Int(0, 2));
            body.halfExtents = {Float(0.01f, 5.f), Float(0.01f, 5.f), Float(0.01f, 5.f)};
            body.radius      = Float(0.01f, 5.f);
            body.halfHeight  = Float(0.01f, 5.f);
            body.mass        = Float(0.1f, 1000.f);
            scene->SetRigidBody(e, &body);
        }
    }
};

} // namespace

TEST_SUITE("Soak - scene") {

    TEST_CASE("1,000 Play -> Stop cycles always restore the authored scene exactly") {
        ScopedModule<IPhysics> module;
        REQUIRE(module.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        IPhysics* physics = module.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.81f, 0.f}));

        SceneManager     scene;
        MaterialRegistry materials;
        MeshRegistry     meshes;
        TextureRegistry  textures;
        BuildDefaultScene(&scene, &materials);
        const std::string authored = Serialize(&scene, &materials);
        const uint32_t    entities = scene.GetAllEntities(nullptr, 0);

        PlayController play;
        play.Init(&scene, physics, &materials, &meshes, &textures);

        DWORD handlesWarm = 0;
        const auto start  = std::chrono::steady_clock::now();
        for (int cycle = 0; cycle < 1000; ++cycle) {
            REQUIRE(play.Play());
            REQUIRE(play.BodyCount() == 5);
            // Vary the play length so bodies are stopped in every state:
            // falling, colliding, resting
            const int frames = 1 + cycle % 45;
            for (int f = 0; f < frames; ++f) play.Update(1.f / 60.f, nullptr);
            play.Stop();

            if (cycle == 50) handlesWarm = HandleCount(); // after warm-up (see test_integrated_soak)
            if (cycle % 100 == 0) {
                CAPTURE(cycle);
                // A full comparison every 100 cycles; counts every cycle below
                REQUIRE(Serialize(&scene, &materials) == authored);
            }
            REQUIRE(scene.GetAllEntities(nullptr, 0) == entities);
            REQUIRE(materials.Count() == 2);
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

        CHECK(Serialize(&scene, &materials) == authored); // every transform exactly as authored
        DebugBodyInfo bodies[16];
        CHECK(physics->GetDebugBodies(bodies, 16) == 0);
        CHECK(HandleCount() <= handlesWarm + 10);
        printf("Soak/Scene: 1000 Play/Stop cycles in %.2f s, handles %lu -> %lu\n", seconds, handlesWarm,
               HandleCount());

        physics->Shutdown();
        module.Destroy(physics);
    }

    TEST_CASE("5,000 random entities survive save -> load -> save byte-identically") {
        SceneManager     scene;
        MaterialRegistry materials;
        RandomScene      random(20260928);

        std::vector<MaterialHandle> handles;
        for (int i = 0; i < 40; ++i) {
            char name[32];
            snprintf(name, sizeof(name), "Material %d", i);
            handles.push_back(materials.Create(name, random.Chance(0.8f) ? AssetID::Generate() : INVALID_ASSET,
                                               static_cast<uint32_t>(random.rng())));
        }
        std::vector<AssetID> meshes(25);
        for (AssetID& id : meshes) id = AssetID::Generate();

        // Random hierarchy: every new entity is a root or a child of any
        // entity created before it — deep chains and wide fans both occur
        std::vector<EntityID> created;
        for (int i = 0; i < 5000; ++i) {
            char name[32];
            snprintf(name, sizeof(name), "Entity %d", i);
            const EntityID parent = (!created.empty() && random.Chance(0.8f))
                                        ? created[random.Int(0, static_cast<uint32_t>(created.size() - 1))]
                                        : INVALID_ENTITY;
            const EntityID e = SceneEdit::CreateEntity(&scene, name, parent);
            random.RandomComponents(&scene, e, handles, meshes);
            created.push_back(e);
        }

        const auto        start = std::chrono::steady_clock::now();
        const std::string first = Serialize(&scene, &materials);

        SceneManager     loadedScene;
        MaterialRegistry loadedMaterials;
        const SceneResult loaded =
            SceneSerializer::LoadFromString(first.data(), first.size(), &loadedScene, &loadedMaterials);
        REQUIRE(loaded.ok);
        CHECK(loadedScene.GetAllEntities(nullptr, 0) == 5000);

        const std::string second = Serialize(&loadedScene, &loadedMaterials);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

        CHECK(second.size() == first.size());
        CHECK(second == first);
        printf("Soak/Scene: 5000 entities, %zu bytes, save + load + save in %.2f s\n", first.size(), seconds);
    }

    TEST_CASE("2,000 random scene-tree edits keep save -> load -> save exact") {
        SceneManager     scene;
        MaterialRegistry materials;
        RandomScene      random(4242);

        std::vector<MaterialHandle> handles = {materials.Create("A", AssetID::Generate()),
                                               materials.Create("B", INVALID_ASSET, 0xFF00FF00)};
        const std::vector<AssetID> meshes = {AssetID::Generate(), AssetID::Generate()};

        auto randomEntity = [&]() -> EntityID {
            std::vector<EntityID> all(scene.GetAllEntities(nullptr, 0));
            if (all.empty()) return INVALID_ENTITY;
            all.resize(scene.GetAllEntities(all.data(), static_cast<uint32_t>(all.size())));
            return all[random.Int(0, static_cast<uint32_t>(all.size() - 1))];
        };

        for (int i = 0; i < 2000; ++i) {
            // Keep the scene from growing without bound: deletes get likelier
            const uint32_t count = scene.GetAllEntities(nullptr, 0);
            const uint32_t op    = count > 400 ? random.Int(2, 4) : random.Int(0, 4);
            const EntityID target = randomEntity();

            switch (op) {
                case 0: { // create a root
                    const EntityID e = SceneEdit::CreateEntity(&scene, "Root");
                    random.RandomComponents(&scene, e, handles, meshes);
                    break;
                }
                case 1: // create a child
                    if (target != INVALID_ENTITY) {
                        const EntityID e = SceneEdit::CreateEntity(&scene, "Child", target);
                        random.RandomComponents(&scene, e, handles, meshes);
                    }
                    break;
                case 2: // duplicate
                    if (target != INVALID_ENTITY) SceneEdit::Duplicate(&scene, &materials, target);
                    break;
                case 3: // delete a subtree
                    if (target != INVALID_ENTITY) SceneEdit::DeleteSubtree(&scene, target);
                    break;
                default: // rename
                    if (target != INVALID_ENTITY) {
                        char name[32];
                        snprintf(name, sizeof(name), "Renamed %d", i);
                        scene.SetEntityName(target, name);
                    }
                    break;
            }
        }

        // Duplicates share materials instead of copying them
        CHECK(materials.Count() == 2);

        const std::string first = Serialize(&scene, &materials);
        SceneManager     loadedScene;
        MaterialRegistry loadedMaterials;
        REQUIRE(SceneSerializer::LoadFromString(first.data(), first.size(), &loadedScene, &loadedMaterials).ok);
        CHECK(loadedScene.GetAllEntities(nullptr, 0) == scene.GetAllEntities(nullptr, 0));
        CHECK(Serialize(&loadedScene, &loadedMaterials) == first);
        printf("Soak/Scene: 2000 edits, %u entities left\n", scene.GetAllEntities(nullptr, 0));
    }
}
