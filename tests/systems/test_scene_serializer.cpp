#include <doctest/doctest.h>
#include "scene_serializer.hpp"
#include "scene_manager.hpp"
#include "material_registry.hpp"
#include "support/test_file_io.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── SceneSerializer tests (Phase 14, Step 2) ───────────────────────────────
// Real SceneManager + MaterialRegistry, no renderer. Round trips are compared
// field by field with exact == (floats survive JSON exactly), and every
// rejection must leave the live scene untouched.

namespace {

const AssetID k_cubeMesh    = {0x50f43bc6afc345a2ull, 0xb14d19633300de37ull};
const AssetID k_floorMesh   = {0x0900a0ed57984027ull, 0xb34f94868db7b885ull};
const AssetID k_checkerTex  = {0x5db91123181f43baull, 0xb75a792fa740a1b3ull};
const AssetID k_gridTex     = {0xe40e4eb2b20c41dbull, 0x8bd8ebb71a1d847dull};

// ── Scene builders ─────────────────────────────────────────────────────────

struct Scene {
    SceneManager     scene;
    MaterialRegistry materials;
};

// Floor + box like the game today, a small hierarchy with reordered siblings,
// every rigidbody shape and motion type, a shared material, an unused
// material, and floats that don't have short decimal forms
void BuildRichScene(Scene& s) {
    const MaterialHandle checker = s.materials.Create("checker", k_checkerTex, 0xFFFFFFFF);
    const MaterialHandle grid    = s.materials.Create("grid", k_gridTex, 0xFF8040C0);
    s.materials.Create("unused", k_checkerTex, 0x12345678); // referenced by nothing — not saved

    const EntityID floor = s.scene.CreateEntity("Floor");
    s.scene.SetSiblingOrder(floor, 0);
    s.scene.SetLocalPosition(floor, {0.f, -1.f, 0.f});
    s.scene.SetMesh(floor, k_floorMesh);
    s.scene.SetMaterial(floor, grid);
    RigidBodyDesc floorBody;
    floorBody.shape       = ShapeType::Box;
    floorBody.motion      = MotionType::Static;
    floorBody.halfExtents = {10.f, 0.5f, 10.f};
    s.scene.SetRigidBody(floor, &floorBody);

    const EntityID box = s.scene.CreateEntity("Box");
    s.scene.SetSiblingOrder(box, 1);
    s.scene.SetLocalPosition(box, {0.1f, 5.f, -3.25f});
    s.scene.SetLocalRotation(box, {12.345678f, -90.f, 1e-7f});
    s.scene.SetLocalScale(box, {1.f, 2.5f, 0.3333333f});
    s.scene.SetMesh(box, k_cubeMesh);
    s.scene.SetMaterial(box, checker, 0xFF0000FF);
    RigidBodyDesc boxBody;
    boxBody.mass = 2.75f;
    s.scene.SetRigidBody(box, &boxBody);

    // A parent whose children were created in the opposite of their order
    const EntityID group = s.scene.CreateEntity("Group");
    s.scene.SetSiblingOrder(group, 2);
    const EntityID c = s.scene.CreateEntity("C");
    const EntityID b = s.scene.CreateEntity("B");
    const EntityID a = s.scene.CreateEntity("A");
    for (const EntityID child : {c, b, a}) s.scene.SetParent(child, group);
    s.scene.SetSiblingOrder(a, 0);
    s.scene.SetSiblingOrder(b, 1);
    s.scene.SetSiblingOrder(c, 2);

    const EntityID ball = s.scene.CreateEntity("Ball");
    s.scene.SetParent(ball, b);
    s.scene.SetMesh(ball, k_cubeMesh);
    s.scene.SetMaterial(ball, checker); // shares "checker" with the box
    RigidBodyDesc sphere;
    sphere.shape  = ShapeType::Sphere;
    sphere.motion = MotionType::Kinematic;
    sphere.radius = 0.7f;
    sphere.mass   = 3.f;
    s.scene.SetRigidBody(ball, &sphere);

    const EntityID pill = s.scene.CreateEntity("Pill");
    s.scene.SetSiblingOrder(pill, 3);
    RigidBodyDesc capsule;
    capsule.shape      = ShapeType::Capsule;
    capsule.motion     = MotionType::Dynamic;
    capsule.radius     = 0.25f;
    capsule.halfHeight = 0.9f;
    capsule.mass       = 70.f;
    s.scene.SetRigidBody(pill, &capsule);
}

std::string Save(Scene& s) {
    std::string text;
    REQUIRE(SceneSerializer::SaveToString(text, &s.scene, &s.materials).ok);
    return text;
}

SceneResult Load(Scene& s, const std::string& text) {
    return SceneSerializer::LoadFromString(text.data(), text.size(), &s.scene, &s.materials);
}

// ── Deep comparison ────────────────────────────────────────────────────────

std::string NameOf(IScene& scene, const EntityID e) {
    char name[64];
    scene.GetEntityName(e, name, sizeof(name));
    return name;
}

std::vector<EntityID> Children(IScene& scene, const EntityID e) {
    uint32_t count = 0;
    scene.GetChildren(e, nullptr, 0, &count);
    std::vector<EntityID> children(count);
    if (count) scene.GetChildren(e, children.data(), count, &count);
    return children;
}

std::vector<EntityID> Roots(IScene& scene) {
    std::vector<EntityID> roots(scene.GetAllEntities(nullptr, 0));
    roots.resize(roots.empty() ? 0 : scene.GetRootEntities(roots.data(), static_cast<uint32_t>(roots.size())));
    return roots;
}

// Compares two entities and their subtrees, field by field, in sibling order
void CheckSameEntity(Scene& a, const EntityID ea, Scene& b, const EntityID eb) {
    CAPTURE(NameOf(a.scene, ea));
    CHECK(NameOf(a.scene, ea) == NameOf(b.scene, eb));

    vec3 pa, ra, sa, pb, rb, sb;
    a.scene.GetLocalTransform(ea, &pa, &ra, &sa);
    b.scene.GetLocalTransform(eb, &pb, &rb, &sb);
    CHECK(pa == pb); // exact — floats round-trip through JSON
    CHECK(ra == rb);
    CHECK(sa == sb);

    AssetID ma, mb;
    const bool hasMeshA = a.scene.GetMesh(ea, &ma), hasMeshB = b.scene.GetMesh(eb, &mb);
    CHECK(hasMeshA == hasMeshB);
    if (hasMeshA && hasMeshB) CHECK(ma == mb);

    MaterialHandle ha, hb;
    uint32_t ta, tb;
    a.scene.GetMaterial(ea, &ha, &ta);
    b.scene.GetMaterial(eb, &hb, &tb);
    CHECK((ha == INVALID_MATERIAL) == (hb == INVALID_MATERIAL));
    if (ha != INVALID_MATERIAL && hb != INVALID_MATERIAL) {
        CHECK(ta == tb);
        const MaterialAsset* assetA = a.materials.Get(ha);
        const MaterialAsset* assetB = b.materials.Get(hb);
        REQUIRE(assetA != nullptr);
        REQUIRE(assetB != nullptr);
        CHECK(strcmp(assetA->name, assetB->name) == 0);
        CHECK(assetA->texture == assetB->texture);
        CHECK(assetA->tint == assetB->tint);
    }

    RigidBodyDesc da, db;
    const bool hasBodyA = a.scene.GetRigidBody(ea, &da), hasBodyB = b.scene.GetRigidBody(eb, &db);
    CHECK(hasBodyA == hasBodyB);
    if (hasBodyA && hasBodyB) {
        CHECK(da.shape == db.shape);
        CHECK(da.motion == db.motion);
        if (da.shape == ShapeType::Box) CHECK(da.halfExtents == db.halfExtents);
        if (da.shape != ShapeType::Box) CHECK(da.radius == db.radius);
        if (da.shape == ShapeType::Capsule) CHECK(da.halfHeight == db.halfHeight);
        if (da.motion != MotionType::Static) CHECK(da.mass == db.mass);
    }

    const auto childrenA = Children(a.scene, ea);
    const auto childrenB = Children(b.scene, eb);
    REQUIRE(childrenA.size() == childrenB.size());
    for (size_t i = 0; i < childrenA.size(); ++i) CheckSameEntity(a, childrenA[i], b, childrenB[i]);
}

void CheckSameScene(Scene& a, Scene& b) {
    const auto rootsA = Roots(a.scene);
    const auto rootsB = Roots(b.scene);
    REQUIRE(rootsA.size() == rootsB.size());
    for (size_t i = 0; i < rootsA.size(); ++i) CheckSameEntity(a, rootsA[i], b, rootsB[i]);
    CHECK(a.scene.GetAllEntities(nullptr, 0) == b.scene.GetAllEntities(nullptr, 0));
}

// Every rejection must leave the target exactly as it was
void CheckRejected(const std::string& text, const char* expectedMessagePart = nullptr) {
    CAPTURE(text);
    Scene target;
    const MaterialHandle keep = target.materials.Create("keep");
    const EntityID existing = target.scene.CreateEntity("Existing");
    target.scene.SetMaterial(existing, keep);

    const SceneResult result = Load(target, text);
    CHECK_FALSE(result.ok);
    CHECK(result.message[0] != '\0');
    if (expectedMessagePart) CHECK(std::string(result.message).find(expectedMessagePart) != std::string::npos);

    CHECK(target.scene.GetAllEntities(nullptr, 0) == 1);
    CHECK(target.scene.FindEntityByName("Existing") == existing);
    CHECK(target.materials.Count() == 1);
    CHECK(target.materials.Get(keep) != nullptr);
}

// A minimal valid file with one entity; `entityExtra` is spliced into the
// entity object and `topExtra` into the top level, to build rejection cases
std::string MinimalFile(const std::string& entityExtra = "", const std::string& topExtra = "",
                        const std::string& transform =
                            R"("transform": { "position": [0,0,0], "rotation": [0,0,0], "scale": [1,1,1] })") {
    return R"({ "format": "noxscene", "version": 1, )" + topExtra +
           R"("materials": [ { "name": "m", "tint": "FFFFFFFF" } ],
               "entities": [ { "name": "E", "parent": -1, "order": 0, )" + transform + entityExtra + " } ] }";
}

} // namespace

// ── Round trips ────────────────────────────────────────────────────────────

TEST_SUITE("SceneSerializer - round trip") {

    TEST_CASE("Everything survives save -> load: names, hierarchy, order, transforms, components") {
        Scene original;
        BuildRichScene(original);

        Scene loaded;
        REQUIRE(Load(loaded, Save(original)).ok);
        CheckSameScene(original, loaded);
    }

    TEST_CASE("Save -> load -> save is byte-identical") {
        Scene original;
        BuildRichScene(original);
        const std::string first = Save(original);

        Scene loaded;
        REQUIRE(Load(loaded, first).ok);
        CHECK(Save(loaded) == first);
    }

    TEST_CASE("A shared material stays shared, and unused materials aren't saved") {
        Scene original;
        BuildRichScene(original);

        Scene loaded;
        REQUIRE(Load(loaded, Save(original)).ok);
        CHECK(loaded.materials.Count() == 2); // "unused" was dropped

        MaterialHandle boxMaterial, ballMaterial;
        loaded.scene.GetMaterial(loaded.scene.FindEntityByName("Box"), &boxMaterial, nullptr);
        loaded.scene.GetMaterial(loaded.scene.FindEntityByName("Ball"), &ballMaterial, nullptr);
        CHECK(boxMaterial != INVALID_MATERIAL);
        CHECK(boxMaterial == ballMaterial); // one handle, as before saving
    }

    TEST_CASE("Sibling order follows the order field, not creation order") {
        Scene original;
        BuildRichScene(original);

        Scene loaded;
        REQUIRE(Load(loaded, Save(original)).ok);
        const auto children = Children(loaded.scene, loaded.scene.FindEntityByName("Group"));
        REQUIRE(children.size() == 3);
        CHECK(NameOf(loaded.scene, children[0]) == "A");
        CHECK(NameOf(loaded.scene, children[1]) == "B");
        CHECK(NameOf(loaded.scene, children[2]) == "C");
    }

    TEST_CASE("An empty scene round-trips to an empty scene") {
        Scene empty;
        Scene loaded;
        loaded.scene.CreateEntity("Old"); // must be cleared by the load
        REQUIRE(Load(loaded, Save(empty)).ok);
        CHECK(loaded.scene.GetAllEntities(nullptr, 0) == 0);
        CHECK(loaded.materials.Count() == 0);
    }

    TEST_CASE("Loading replaces the previous scene and materials") {
        Scene original;
        BuildRichScene(original);

        Scene target;
        target.scene.CreateEntity("Leftover");
        target.materials.Create("leftover");

        REQUIRE(Load(target, Save(original)).ok);
        CHECK(target.scene.FindEntityByName("Leftover") == INVALID_ENTITY);
        CHECK(target.materials.Count() == 2);
        CheckSameScene(original, target);
    }

    TEST_CASE("An entity whose material was deleted is saved without one") {
        Scene original;
        const MaterialHandle gone = original.materials.Create("gone");
        const EntityID e = original.scene.CreateEntity("E");
        original.scene.SetMaterial(e, gone);
        original.materials.Destroy(gone);

        Scene loaded;
        REQUIRE(Load(loaded, Save(original)).ok);
        MaterialHandle handle = 0;
        loaded.scene.GetMaterial(loaded.scene.FindEntityByName("E"), &handle, nullptr);
        CHECK(handle == INVALID_MATERIAL);
        CHECK(loaded.materials.Count() == 0);
    }

    TEST_CASE("A well-formed but unknown mesh UUID still loads") {
        Scene target;
        REQUIRE(Load(target, MinimalFile(R"(, "mesh": "11111111-2222-4333-8444-555555555555")")).ok);
        AssetID mesh;
        REQUIRE(target.scene.GetMesh(target.scene.FindEntityByName("E"), &mesh));
        char text[AssetID::kStringSize];
        mesh.ToString(text, sizeof(text));
        CHECK(std::string(text) == "11111111-2222-4333-8444-555555555555");
    }

    TEST_CASE("Unknown keys are ignored") {
        Scene target;
        const std::string file = MinimalFile(R"(, "futureComponent": { "x": 1 })", R"("editorCamera": [1,2,3], )");
        REQUIRE(Load(target, file).ok);
        CHECK(target.scene.FindEntityByName("E") != INVALID_ENTITY);
    }

    TEST_CASE("The example from the design document loads") {
        const std::string example = R"({
          "format": "noxscene", "version": 1,
          "materials": [
            { "name": "checker", "texture": "8b1d4f60-2c3a-4e7b-9d15-0a6e3f2c7b91", "tint": "FFFFFFFF" },
            { "name": "grid",    "texture": "c47e0a92-5f18-4b3d-a6c2-91d8e4f0b536", "tint": "FFFFFFFF" } ],
          "entities": [
            { "name": "Floor", "parent": -1, "order": 0,
              "transform": { "position": [0, -1, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
              "mesh": "e2c95b07-1a4f-4d68-8b3e-7f0c2d9a6154",
              "material": { "index": 1, "tintOverride": "FFFFFFFF" },
              "rigidbody": { "shape": "box", "motion": "static", "halfExtents": [10, 0.5, 10] } },
            { "name": "Box", "parent": -1, "order": 1,
              "transform": { "position": [0, 5, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
              "mesh": "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47",
              "material": { "index": 0, "tintOverride": "FFFFFFFF" },
              "rigidbody": { "shape": "box", "motion": "dynamic", "halfExtents": [0.5, 0.5, 0.5], "mass": 1.0 } } ] })";
        Scene target;
        REQUIRE(Load(target, example).ok);
        CHECK(target.scene.GetAllEntities(nullptr, 0) == 2);

        RigidBodyDesc body;
        REQUIRE(target.scene.GetRigidBody(target.scene.FindEntityByName("Floor"), &body));
        CHECK(body.motion == MotionType::Static);
        CHECK(body.halfExtents == vec3{10.f, 0.5f, 10.f});
    }
}

// ── Rejections ─────────────────────────────────────────────────────────────

TEST_SUITE("SceneSerializer - rejected files leave the scene untouched") {

    TEST_CASE("Malformed JSON") { CheckRejected("{ \"format\": \"noxscene\", ", "not valid JSON"); }

    TEST_CASE("Not an object") { CheckRejected("[1, 2, 3]"); }

    TEST_CASE("Wrong format") {
        CheckRejected(R"({ "format": "noxmesh", "version": 1, "entities": [] })", "format");
    }

    TEST_CASE("Wrong version") {
        CheckRejected(R"({ "format": "noxscene", "version": 3, "entities": [] })", "version: 3 is not supported");
        CheckRejected(R"({ "format": "noxscene", "version": 0, "entities": [] })", "version: 0 is not supported");
    }

    TEST_CASE("Malformed mesh UUID") { CheckRejected(MinimalFile(R"(, "mesh": "not-a-uuid")"), "mesh"); }

    TEST_CASE("Parent index not smaller than the entity's own index") {
        CheckRejected(R"({ "format": "noxscene", "version": 1, "entities": [
            { "name": "A", "parent": -1, "transform": { "position": [0,0,0], "rotation": [0,0,0], "scale": [1,1,1] } },
            { "name": "B", "parent": 1,  "transform": { "position": [0,0,0], "rotation": [0,0,0], "scale": [1,1,1] } } ] })",
                      "entities[1].parent: 1 is not < 1");
    }

    TEST_CASE("Parent index below -1") {
        CheckRejected(R"({ "format": "noxscene", "version": 1, "entities": [
            { "name": "A", "parent": -2, "transform": { "position": [0,0,0], "rotation": [0,0,0], "scale": [1,1,1] } } ] })",
                      "entities[0].parent: -2");
    }

    TEST_CASE("Material index out of range") {
        CheckRejected(MinimalFile(R"(, "material": { "index": 5 })"), "material.index: 5 is out of range");
    }

    TEST_CASE("Unknown rigidbody shape") {
        CheckRejected(MinimalFile(R"(, "rigidbody": { "shape": "cone", "motion": "dynamic" })"), "shape");
    }

    TEST_CASE("Unknown rigidbody motion") {
        CheckRejected(MinimalFile(R"(, "rigidbody": { "shape": "box", "motion": "floating" })"), "motion");
    }

    TEST_CASE("A 2-element position") {
        CheckRejected(MinimalFile("", "",
                                  R"("transform": { "position": [0,0], "rotation": [0,0,0], "scale": [1,1,1] })"),
                      "transform.position");
    }

    TEST_CASE("Missing transform") {
        CheckRejected(R"({ "format": "noxscene", "version": 1, "entities": [ { "name": "E", "parent": -1 } ] })",
                      "transform");
    }

    TEST_CASE("Bad tint") {
        CheckRejected(MinimalFile(R"(, "material": { "index": 0, "tintOverride": "#FFF" })"), "tintOverride");
    }

    TEST_CASE("A string where a number belongs") {
        CheckRejected(MinimalFile(R"(, "rigidbody": { "shape": "box", "motion": "dynamic", "mass": "heavy" })"),
                      "mass");
    }
}

// ── Subtrees (Duplicate) ───────────────────────────────────────────────────

TEST_SUITE("SceneSerializer - subtree and additive load") {

    TEST_CASE("Duplicating a subtree adds a copy after its siblings and reuses its materials") {
        Scene s;
        BuildRichScene(s);
        const uint32_t entitiesBefore  = s.scene.GetAllEntities(nullptr, 0);
        const uint32_t materialsBefore = s.materials.Count();
        const EntityID group = s.scene.FindEntityByName("Group");
        const EntityID b     = Children(s.scene, group)[1]; // "B", with child "Ball"

        std::string text;
        REQUIRE(SceneSerializer::SaveSubtreeToString(text, b, &s.scene, &s.materials).ok);

        EntityID copy = INVALID_ENTITY;
        REQUIRE(SceneSerializer::LoadAdditiveFromString(text.data(), text.size(), &s.scene, &s.materials, group, &copy).ok);

        CHECK(s.scene.GetAllEntities(nullptr, 0) == entitiesBefore + 2); // B + Ball
        CHECK(s.materials.Count() == materialsBefore);                    // "checker" reused, not copied
        REQUIRE(copy != INVALID_ENTITY);
        CHECK(NameOf(s.scene, copy) == "B");

        const auto children = Children(s.scene, group);
        REQUIRE(children.size() == 4);
        CHECK(children[3] == copy); // placed after the existing siblings

        const auto copyChildren = Children(s.scene, copy);
        REQUIRE(copyChildren.size() == 1);
        CHECK(NameOf(s.scene, copyChildren[0]) == "Ball");

        MaterialHandle original, duplicated;
        s.scene.GetMaterial(Children(s.scene, b)[0], &original, nullptr);
        s.scene.GetMaterial(copyChildren[0], &duplicated, nullptr);
        CHECK(original == duplicated);
    }

    TEST_CASE("Additive load of roots places them after the existing roots") {
        Scene source;
        source.scene.CreateEntity("Extra");
        const std::string text = Save(source);

        Scene target;
        BuildRichScene(target);
        const size_t rootsBefore = Roots(target.scene).size();

        REQUIRE(SceneSerializer::LoadAdditiveFromString(text.data(), text.size(), &target.scene, &target.materials).ok);
        const auto roots = Roots(target.scene);
        REQUIRE(roots.size() == rootsBefore + 1);
        CHECK(NameOf(target.scene, roots.back()) == "Extra");
    }

    TEST_CASE("A failed additive load adds nothing") {
        Scene s;
        BuildRichScene(s);
        const uint32_t before = s.scene.GetAllEntities(nullptr, 0);
        const std::string broken = "{ nope";
        CHECK_FALSE(SceneSerializer::LoadAdditiveFromString(broken.data(), broken.size(), &s.scene, &s.materials).ok);
        CHECK(s.scene.GetAllEntities(nullptr, 0) == before);
    }

    TEST_CASE("SaveSubtreeToString rejects an entity that isn't in the scene") {
        Scene s;
        std::string text;
        CHECK_FALSE(SceneSerializer::SaveSubtreeToString(text, INVALID_ENTITY, &s.scene, &s.materials).ok);
        CHECK_FALSE(SceneSerializer::SaveSubtreeToString(text, 1234u, &s.scene, &s.materials).ok);
    }
}

// ── Files ──────────────────────────────────────────────────────────────────

TEST_SUITE("SceneSerializer - files") {

    TEST_CASE("SaveToFile -> LoadFromFile round-trips and leaves no temp file") {
        const char* path = "serializer_roundtrip.noxscene";
        Scene original;
        BuildRichScene(original);
        REQUIRE(SceneSerializer::SaveToFile(path, &original.scene, &original.materials).ok);
        CHECK_FALSE(std::filesystem::exists("serializer_roundtrip.noxscene.tmp"));

        Scene loaded;
        REQUIRE(SceneSerializer::LoadFromFile(path, &loaded.scene, &loaded.materials).ok);
        CheckSameScene(original, loaded);
        std::remove(path);
    }

    TEST_CASE("LoadFromFile of a missing file fails and names the file") {
        Scene s;
        const SceneResult result = SceneSerializer::LoadFromFile("no_such_scene.noxscene", &s.scene, &s.materials);
        CHECK_FALSE(result.ok);
        CHECK(std::string(result.message).find("no_such_scene.noxscene") != std::string::npos);
    }

    TEST_CASE("A broken file's error message names the file and the problem") {
        const char* path = "serializer_broken.noxscene";
        TestFiles::File file(path, "wb");
        REQUIRE(file.IsOpen());
        file.Puts(R"({ "format": "noxscene", "version": 7 })");
        REQUIRE(file.Close());

        Scene s;
        const SceneResult result = SceneSerializer::LoadFromFile(path, &s.scene, &s.materials);
        CHECK_FALSE(result.ok);
        CHECK(std::string(result.message).find("serializer_broken.noxscene: version: 7") != std::string::npos);
        std::remove(path);
    }
}


// ── Cameras ────────────────────────────────────────────────────────────────

TEST_SUITE("SceneSerializer - cameras") {
    TEST_CASE("Camera settings survive save -> load") {
        Scene original;
        const EntityID main = original.scene.CreateEntity("Main Camera");
        const EntityID side = original.scene.CreateEntity("Side Camera");
        original.scene.SetSiblingOrder(side, 1);

        CameraDesc a;
        a.fovYDegrees = 72.5f;
        a.nearPlane   = 0.05f;
        a.farPlane    = 2500.f;
        original.scene.SetCamera(main, &a);

        CameraDesc b;
        b.primary = false;
        original.scene.SetCamera(side, &b);

        Scene loaded;
        REQUIRE(Load(loaded, Save(original)).ok);

        CameraDesc la, lb;
        REQUIRE(loaded.scene.GetCamera(loaded.scene.FindEntityByName("Main Camera"), &la));
        REQUIRE(loaded.scene.GetCamera(loaded.scene.FindEntityByName("Side Camera"), &lb));
        CHECK(la.fovYDegrees == a.fovYDegrees);
        CHECK(la.nearPlane == a.nearPlane);
        CHECK(la.farPlane == a.farPlane);
        CHECK(la.primary);
        CHECK_FALSE(lb.primary);
        CHECK(loaded.scene.GetPrimaryCamera() == loaded.scene.FindEntityByName("Main Camera"));
    }

    TEST_CASE("Missing camera keys use the defaults") {
        Scene target;
        REQUIRE(Load(target, MinimalFile(R"(, "camera": {})")).ok);
        CameraDesc desc;
        REQUIRE(target.scene.GetCamera(target.scene.FindEntityByName("E"), &desc));
        const CameraDesc defaults;
        CHECK(desc.fovYDegrees == defaults.fovYDegrees);
        CHECK(desc.nearPlane == defaults.nearPlane);
        CHECK(desc.farPlane == defaults.farPlane);
        CHECK(desc.primary == defaults.primary);
    }

    TEST_CASE("Invalid cameras are rejected") {
        CheckRejected(MinimalFile(R"(, "camera": 5)"), "camera");
        CheckRejected(MinimalFile(R"(, "camera": { "fovY": 0 })"), "fovY");
        CheckRejected(MinimalFile(R"(, "camera": { "fovY": 180 })"), "fovY");
        CheckRejected(MinimalFile(R"(, "camera": { "fovY": "wide" })"), "fovY");
        CheckRejected(MinimalFile(R"(, "camera": { "near": 0 })"), "near");
        CheckRejected(MinimalFile(R"(, "camera": { "near": 10, "far": 5 })"), "far");
        CheckRejected(MinimalFile(R"(, "camera": { "primary": 1 })"), "primary");
    }
}


// ── Debug showcase ─────────────────────────────────────────────────────────

TEST_SUITE("SceneSerializer - debug showcase") {
    TEST_CASE("The marker survives save -> load, unmarked entities stay unmarked") {
        Scene original;
        const EntityID marked   = original.scene.CreateEntity("Showcase");
        const EntityID unmarked = original.scene.CreateEntity("Other");
        original.scene.SetSiblingOrder(unmarked, 1);
        original.scene.SetDebugShowcase(marked, true);

        const std::string text = Save(original);
        CHECK(text.find(R"("nox.DebugShowcase")") != std::string::npos);

        Scene loaded;
        REQUIRE(Load(loaded, text).ok);
        CHECK(loaded.scene.HasDebugShowcase(loaded.scene.FindEntityByName("Showcase")));
        CHECK_FALSE(loaded.scene.HasDebugShowcase(loaded.scene.FindEntityByName("Other")));
    }

    TEST_CASE("A scene without the marker doesn't write the key") {
        Scene original;
        original.scene.CreateEntity("Plain");
        CHECK(Save(original).find("debugShowcase") == std::string::npos);
    }

    TEST_CASE("false loads as no marker, a non-boolean is rejected") {
        Scene target;
        REQUIRE(Load(target, MinimalFile(R"(, "debugShowcase": false)")).ok);
        CHECK_FALSE(target.scene.HasDebugShowcase(target.scene.FindEntityByName("E")));
        CheckRejected(MinimalFile(R"(, "debugShowcase": 1)"), "debugShowcase");
    }
}

// ── Format version 2 (Phase 17, Step 5c) ───────────────────────────────────

TEST_SUITE("SceneSerializer - version 2") {

    TEST_CASE("Saving writes version 2: every component under components, no v1 keys") {
        Scene original;
        BuildRichScene(original);
        const std::string text = Save(original);

        CHECK(text.find(R"("version": 2)") != std::string::npos);
        // ("mesh" is also nox.Mesh's field name, so it can't be checked this way)
        for (const char* v1Key : {R"("transform")", R"("rigidbody")", R"("camera")", R"("debugShowcase")",
                                  R"("material":)"}) {
            CAPTURE(v1Key);
            CHECK(text.find(v1Key) == std::string::npos);
        }
        for (const char* name : {"nox.Transform", "nox.Mesh", "nox.Material", "nox.RigidBody"}) {
            CAPTURE(name);
            CHECK(text.find(name) != std::string::npos);
        }
        CHECK(text.find(R"("shape": "Sphere")") != std::string::npos);    // reflected enum names
        CHECK(text.find(R"("motion": "Kinematic")") != std::string::npos);
    }

    TEST_CASE("A version 1 file upgrades: v1 -> load -> save (v2) -> load gives the same scene") {
        // One v1 entity using every v1 key; the upgrade must keep all of it
        const std::string v1 = MinimalFile(
            R"(, "mesh": "50f43bc6-afc3-45a2-b14d-19633300de37",
                 "material": { "index": 0, "tintOverride": "FF0000FF" },
                 "rigidbody": { "shape": "capsule", "motion": "kinematic", "radius": 0.25, "halfHeight": 0.75 },
                 "camera": { "fovY": 75, "near": 0.5, "far": 250, "primary": false },
                 "debugShowcase": true)",
            "", R"("transform": { "position": [1,2,3], "rotation": [0,45,0], "scale": [2,2,2] })");

        Scene fromV1;
        REQUIRE(Load(fromV1, v1).ok);

        const std::string v2 = Save(fromV1);
        CHECK(v2.find(R"("version": 2)") != std::string::npos);

        Scene fromV2;
        const SceneResult loaded = Load(fromV2, v2);
        REQUIRE_MESSAGE(loaded.ok, loaded.message);
        CheckSameScene(fromV1, fromV2);
        CHECK(Save(fromV2) == v2); // and v2 is stable from here on
    }

    TEST_CASE("The rich scene survives a v2 round trip exactly") {
        Scene original;
        BuildRichScene(original);
        Scene loaded;
        REQUIRE(Load(loaded, Save(original)).ok);
        CheckSameScene(original, loaded);
    }

    TEST_CASE("A version 2 entity without nox.Transform is rejected") {
        CheckRejected(R"({ "format": "noxscene", "version": 2, "entities": [
            { "name": "E", "parent": -1, "components": { "nox.Mesh": { "mesh": null } } } ] })",
                      "nox.Transform is missing");
        CheckRejected(R"({ "format": "noxscene", "version": 2, "entities": [ { "name": "E", "parent": -1 } ] })",
                      "nox.Transform is missing");
    }

    TEST_CASE("Version 2 ignores the v1 keys") {
        Scene target;
        const SceneResult loaded = Load(target, R"({ "format": "noxscene", "version": 2, "entities": [
            { "name": "E", "parent": -1,
              "transform": { "position": [9, 9, 9], "rotation": [0, 0, 0], "scale": [1, 1, 1] },
              "components": { "nox.Transform": { "position": [1, 2, 3] } } } ] })");
        REQUIRE_MESSAGE(loaded.ok, loaded.message);
        vec3 pos, rot, scale;
        target.scene.GetLocalTransform(target.scene.FindEntityByName("E"), &pos, &rot, &scale);
        CHECK(pos == vec3(1.f, 2.f, 3.f));
        CHECK(scale == vec3(1.f, 1.f, 1.f)); // a missing field keeps its default
    }

    TEST_CASE("Version 2 checks engine components like any other: ranges, enums, Validate") {
        CheckRejected(R"({ "format": "noxscene", "version": 2, "entities": [ { "name": "E", "parent": -1,
            "components": { "nox.Transform": {}, "nox.Camera": { "nearPlane": 10, "farPlane": 5 } } } ] })",
                      "far must be greater than near");
        CheckRejected(R"({ "format": "noxscene", "version": 2, "entities": [ { "name": "E", "parent": -1,
            "components": { "nox.Transform": {}, "nox.RigidBody": { "shape": "box" } } } ] })",
                      "nox.RigidBody.shape");
        CheckRejected(R"({ "format": "noxscene", "version": 2, "materials": [], "entities": [ { "name": "E", "parent": -1,
            "components": { "nox.Transform": {}, "nox.Material": { "handle": 0 } } } ] })",
                      "nox.Material.handle");
    }
}