#include <doctest/doctest.h>
#include "scene_edit.hpp"
#include "scene_manager.hpp"

#include <cstring>
#include <string>
#include <vector>

// ── SceneEdit tests (Phase 14, Step 4) ─────────────────────────────────────
// The scene tree's Create / Delete / Duplicate, without any UI.

namespace {

std::string NameOf(IScene& scene, const EntityID e) {
    char name[64];
    scene.GetEntityName(e, name, sizeof(name));
    return name;
}

std::vector<std::string> ChildNames(IScene& scene, const EntityID parent) {
    uint32_t count = 0;
    scene.GetChildren(parent, nullptr, 0, &count);
    std::vector<EntityID> children(count);
    if (count) scene.GetChildren(parent, children.data(), count, &count);
    std::vector<std::string> names;
    for (const EntityID c : children) names.push_back(NameOf(scene, c));
    return names;
}

std::vector<std::string> RootNames(IScene& scene) {
    std::vector<EntityID> roots(scene.GetAllEntities(nullptr, 0) + 1);
    roots.resize(scene.GetRootEntities(roots.data(), static_cast<uint32_t>(roots.size())));
    std::vector<std::string> names;
    for (const EntityID r : roots) names.push_back(NameOf(scene, r));
    return names;
}

} // namespace

TEST_SUITE("SceneEdit") {

    TEST_CASE("CreateEntity appends to the end of the roots or of a parent's children") {
        SceneManager scene;
        const EntityID a = SceneEdit::CreateEntity(&scene, "A");
        SceneEdit::CreateEntity(&scene, "B");
        SceneEdit::CreateEntity(&scene, "C");
        CHECK(RootNames(scene) == std::vector<std::string>{"A", "B", "C"});

        SceneEdit::CreateEntity(&scene, "A1", a);
        SceneEdit::CreateEntity(&scene, "A2", a);
        CHECK(ChildNames(scene, a) == std::vector<std::string>{"A1", "A2"});
        CHECK(scene.GetParent(scene.FindEntityByName("A2")) == a);
    }

    TEST_CASE("DeleteSubtree removes the entity and every descendant, nothing else") {
        SceneManager scene;
        const EntityID a  = SceneEdit::CreateEntity(&scene, "A");
        const EntityID a1 = SceneEdit::CreateEntity(&scene, "A1", a);
        SceneEdit::CreateEntity(&scene, "A1x", a1);
        SceneEdit::CreateEntity(&scene, "A2", a);
        SceneEdit::CreateEntity(&scene, "B");

        CHECK(SceneEdit::DeleteSubtree(&scene, a) == 4);
        CHECK(scene.GetAllEntities(nullptr, 0) == 1);
        CHECK(scene.FindEntityByName("B") != INVALID_ENTITY);
        CHECK(scene.FindEntityByName("A1x") == INVALID_ENTITY); // nothing was moved up
    }

    TEST_CASE("DeleteSubtree of a middle entity keeps its parent and siblings") {
        SceneManager scene;
        const EntityID a  = SceneEdit::CreateEntity(&scene, "A");
        const EntityID a1 = SceneEdit::CreateEntity(&scene, "A1", a);
        SceneEdit::CreateEntity(&scene, "A1x", a1);
        SceneEdit::CreateEntity(&scene, "A2", a);

        CHECK(SceneEdit::DeleteSubtree(&scene, a1) == 2);
        CHECK(ChildNames(scene, a) == std::vector<std::string>{"A2"});
    }

    TEST_CASE("DeleteSubtree of an unknown entity does nothing") {
        SceneManager scene;
        SceneEdit::CreateEntity(&scene, "A");
        CHECK(SceneEdit::DeleteSubtree(&scene, INVALID_ENTITY) == 0);
        CHECK(SceneEdit::DeleteSubtree(&scene, 777u) == 0);
        CHECK(scene.GetAllEntities(nullptr, 0) == 1);
    }

    TEST_CASE("IsInSubtree follows the parent chain") {
        SceneManager scene;
        const EntityID a   = SceneEdit::CreateEntity(&scene, "A");
        const EntityID a1  = SceneEdit::CreateEntity(&scene, "A1", a);
        const EntityID a1x = SceneEdit::CreateEntity(&scene, "A1x", a1);
        const EntityID b   = SceneEdit::CreateEntity(&scene, "B");

        CHECK(SceneEdit::IsInSubtree(&scene, a, a));
        CHECK(SceneEdit::IsInSubtree(&scene, a, a1x));
        CHECK_FALSE(SceneEdit::IsInSubtree(&scene, a1, a));
        CHECK_FALSE(SceneEdit::IsInSubtree(&scene, a, b));
        CHECK_FALSE(SceneEdit::IsInSubtree(&scene, a, INVALID_ENTITY));
    }

    TEST_CASE("Duplicate copies the subtree with its components under the same parent") {
        SceneManager     scene;
        MaterialRegistry materials;
        const EntityID parent = SceneEdit::CreateEntity(&scene, "Parent");
        const EntityID box    = SceneEdit::CreateEntity(&scene, "Box", parent);
        SceneEdit::CreateEntity(&scene, "Other", parent);
        const EntityID lid = SceneEdit::CreateEntity(&scene, "Lid", box);

        const AssetID mesh = AssetID::Generate();
        scene.SetLocalPosition(box, {1.f, 2.f, 3.f});
        scene.SetMesh(box, mesh);
        scene.SetMaterial(box, materials.Create("Wood"), 0xFF00FF00);
        const RigidBodyDesc body;
        scene.SetRigidBody(box, &body);
        scene.SetLocalPosition(lid, {0.f, 1.f, 0.f});

        const EntityID copy = SceneEdit::Duplicate(&scene, &materials, box);
        REQUIRE(copy != INVALID_ENTITY);
        CHECK(copy != box);
        CHECK(scene.GetParent(copy) == parent);
        CHECK(ChildNames(scene, parent) == std::vector<std::string>{"Box", "Other", "Box"}); // appended
        CHECK(ChildNames(scene, copy) == std::vector<std::string>{"Lid"});

        vec3 p, r, s;
        scene.GetLocalTransform(copy, &p, &r, &s);
        CHECK(p == vec3{1.f, 2.f, 3.f});
        AssetID copiedMesh;
        REQUIRE(scene.GetMesh(copy, &copiedMesh));
        CHECK(copiedMesh == mesh);
        CHECK(scene.GetRigidBody(copy, nullptr));

        MaterialHandle original, copied;
        uint32_t       tint = 0;
        scene.GetMaterial(box, &original, nullptr);
        scene.GetMaterial(copy, &copied, &tint);
        CHECK(copied == original);    // shared, not copied
        CHECK(tint == 0xFF00FF00);
        CHECK(materials.Count() == 1);
    }

    TEST_CASE("Duplicate of a root appends a root, of an unknown entity fails") {
        SceneManager     scene;
        MaterialRegistry materials;
        const EntityID a = SceneEdit::CreateEntity(&scene, "A");
        SceneEdit::CreateEntity(&scene, "B");

        const EntityID copy = SceneEdit::Duplicate(&scene, &materials, a);
        REQUIRE(copy != INVALID_ENTITY);
        CHECK(scene.GetParent(copy) == INVALID_ENTITY);
        CHECK(RootNames(scene) == std::vector<std::string>{"A", "B", "A"});

        CHECK(SceneEdit::Duplicate(&scene, &materials, 999u) == INVALID_ENTITY);
        CHECK(scene.GetAllEntities(nullptr, 0) == 3);
    }
}
