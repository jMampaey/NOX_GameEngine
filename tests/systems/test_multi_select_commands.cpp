#include <doctest/doctest.h>
#include "editor_commands.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"
#include "math.hpp"

#include <cmath>
#include <string>
#include <vector>

// ── Multi-select commands (roadmap: Multi-select, step 4) ──────────────────
// Delete, Duplicate and Reparent on several entities, each one undo step, on
// a real SceneManager. "Exact" means the serialized text is identical.

namespace {

struct Fixture {
    SceneManager   scene;
    UndoStack      stack;
    EditorCommands commands;

    Fixture() {
        commands.SetScene(&scene);
        commands.SetUndoStack(&stack);
    }

    std::string Text() {
        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &scene).ok);
        return text;
    }

    std::string Name(const EntityID e) {
        char name[64] = {};
        scene.GetEntityName(e, name, sizeof(name));
        return name;
    }

    std::vector<std::string> Names(const EntityID parent) {
        std::vector<EntityID> list;
        if (parent == INVALID_ENTITY) {
            list.resize(scene.GetAllEntities(nullptr, 0));
            if (!list.empty()) list.resize(scene.GetRootEntities(list.data(), static_cast<uint32_t>(list.size())));
        } else {
            uint32_t count = 0;
            scene.GetChildren(parent, nullptr, 0, &count);
            list.resize(count);
            if (count > 0) scene.GetChildren(parent, list.data(), count, &count);
        }
        std::vector<std::string> names;
        for (const EntityID e : list) names.push_back(Name(e));
        return names;
    }

    vec3 WorldPosition(const EntityID e) {
        mat4 world;
        scene.GetWorldTransform(e, &world);
        return {world.m[3][0], world.m[3][1], world.m[3][2]};
    }
};

bool Near(const vec3& a, const vec3& b) {
    return std::fabs(a.x - b.x) < 1e-4f && std::fabs(a.y - b.y) < 1e-4f && std::fabs(a.z - b.z) < 1e-4f;
}

} // namespace

TEST_SUITE("Multi-select commands - delete and duplicate") {

    TEST_CASE("Deleting two siblings is one step, undo puts both back in their places, exactly") {
        Fixture f;
        f.commands.CreateEntity("A");
        const EntityID b = f.commands.CreateEntity("B");
        f.commands.CreateEntity("C");
        const EntityID d = f.commands.CreateEntity("D");
        f.commands.CreateEntity("E");
        f.commands.CreateEntity("B1", b);
        f.stack.Clear();
        const std::string start = f.Text();

        CHECK(f.commands.DeleteSubtrees({b, d}) == 3);
        CHECK(f.Names(INVALID_ENTITY) == std::vector<std::string>{"A", "C", "E"});
        CHECK(f.stack.UndoCount() == 1);
        CHECK(f.stack.UndoLabel() == "Delete 2 entities");
        const std::string deleted = f.Text();

        f.commands.Undo();
        CHECK(f.Text() == start);
        CHECK(f.Names(INVALID_ENTITY) == std::vector<std::string>{"A", "B", "C", "D", "E"});
        f.commands.Redo();
        CHECK(f.Text() == deleted);
    }

    TEST_CASE("The selection order doesn't matter: picked last-to-first, the undo order is still right") {
        Fixture f;
        f.commands.CreateEntity("A");
        const EntityID b = f.commands.CreateEntity("B");
        const EntityID c = f.commands.CreateEntity("C");
        const EntityID d = f.commands.CreateEntity("D");
        f.stack.Clear();
        const std::string start = f.Text();

        CHECK(f.commands.DeleteSubtrees({d, b, c}) == 3);
        f.commands.Undo();
        CHECK(f.Text() == start);
    }

    TEST_CASE("A selected parent and its selected child are deleted once (the parent's subtree)") {
        Fixture f;
        const EntityID parent     = f.commands.CreateEntity("Parent");
        const EntityID child      = f.commands.CreateEntity("Child", parent);
        const EntityID grandchild = f.commands.CreateEntity("Grandchild", child);
        f.commands.CreateEntity("Other");
        f.stack.Clear();
        const std::string start = f.Text();

        CHECK(f.commands.DeleteSubtrees({grandchild, parent, child}) == 3);
        CHECK(f.Names(INVALID_ENTITY) == std::vector<std::string>{"Other"});
        CHECK(f.stack.UndoLabel() == "Delete \"Parent\""); // one entity left after top-most: the single label
        f.commands.Undo();
        CHECK(f.Text() == start);
    }

    TEST_CASE("Undo / redo of a multi-delete keep the UUIDs") {
        Fixture f;
        const EntityID a = f.commands.CreateEntity("A");
        const EntityID b = f.commands.CreateEntity("B");
        const EntityUUID aUUID = f.scene.GetEntityUUID(a);
        const EntityUUID bUUID = f.scene.GetEntityUUID(b);

        f.commands.DeleteSubtrees({a, b});
        CHECK(f.scene.FindEntityByUUID(aUUID) == INVALID_ENTITY);
        f.commands.Undo();
        CHECK(f.scene.FindEntityByUUID(aUUID) != INVALID_ENTITY);
        CHECK(f.scene.FindEntityByUUID(bUUID) != INVALID_ENTITY);
        f.commands.Redo();
        f.commands.Undo();
        CHECK(f.scene.FindEntityByUUID(aUUID) != INVALID_ENTITY);
        CHECK(f.scene.FindEntityByUUID(bUUID) != INVALID_ENTITY);
    }

    TEST_CASE("Duplicating two entities: one step, copies after the originals, undo and redo exact") {
        Fixture f;
        const EntityID a = f.commands.CreateEntity("A");
        f.commands.CreateEntity("A1", a);
        const EntityID b = f.commands.CreateEntity("B");
        f.stack.Clear();
        const std::string start = f.Text();

        const std::vector<EntityID> copies = f.commands.DuplicateAll({a, b});
        REQUIRE(copies.size() == 2);
        CHECK(f.Name(copies[0]) == "A");
        CHECK(f.Name(copies[1]) == "B");
        CHECK(f.Names(copies[0]) == std::vector<std::string>{"A1"}); // children come along
        CHECK(f.scene.GetEntityUUID(copies[0]) != f.scene.GetEntityUUID(a));
        CHECK(f.stack.UndoCount() == 1);
        CHECK(f.stack.UndoLabel() == "Duplicate 2 entities");
        const EntityUUID copyUUID = f.scene.GetEntityUUID(copies[1]);
        const std::string duplicated = f.Text();

        f.commands.Undo();
        CHECK(f.Text() == start);
        f.commands.Redo();
        CHECK(f.Text() == duplicated);
        CHECK(f.scene.FindEntityByUUID(copyUUID) != INVALID_ENTITY); // redo brings back the same copy
    }

    TEST_CASE("Duplicating a camera together with its target: the new camera follows the new target") {
        Fixture        f;
        const EntityID camera = f.commands.CreateEntity("Camera");
        const EntityID player = f.commands.CreateEntity("Player");
        f.scene.Add<ThirdPersonCameraDesc>(camera)->target = f.scene.GetEntityUUID(player);
        f.stack.Clear();
        const std::string start = f.Text();

        // Both orders: the target is copied after the camera, or before it
        for (const std::vector<EntityID>& selected : {std::vector{camera, player}, std::vector{player, camera}}) {
            const std::vector<EntityID> copies = f.commands.DuplicateAll(selected);
            REQUIRE(copies.size() == 2);
            const EntityID newCamera = selected[0] == camera ? copies[0] : copies[1];
            const EntityID newPlayer = selected[0] == camera ? copies[1] : copies[0];
            CHECK(f.scene.Get<ThirdPersonCameraDesc>(newCamera)->target == f.scene.GetEntityUUID(newPlayer));
            CHECK(f.scene.Get<ThirdPersonCameraDesc>(camera)->target == f.scene.GetEntityUUID(player));

            const std::string duplicated = f.Text();
            f.commands.Undo();
            CHECK(f.Text() == start);
            f.commands.Redo();
            CHECK(f.Text() == duplicated); // redo keeps the new references
            f.commands.Undo();
        }

        // Only the camera: it keeps following the original
        const std::vector<EntityID> alone = f.commands.DuplicateAll({camera});
        REQUIRE(alone.size() == 1);
        CHECK(f.scene.Get<ThirdPersonCameraDesc>(alone[0])->target == f.scene.GetEntityUUID(player));
    }

    TEST_CASE("Duplicating a selected parent and child copies the subtree once") {
        Fixture f;
        const EntityID parent = f.commands.CreateEntity("Parent");
        const EntityID child  = f.commands.CreateEntity("Child", parent);
        f.stack.Clear();

        const std::vector<EntityID> copies = f.commands.DuplicateAll({child, parent});
        REQUIRE(copies.size() == 1);
        CHECK(f.Names(INVALID_ENTITY) == std::vector<std::string>{"Parent", "Parent"});
        CHECK(f.Names(parent) == std::vector<std::string>{"Child"}); // the original's child isn't copied in place
    }
}

TEST_SUITE("Multi-select commands - reparent") {

    TEST_CASE("Reparenting keeps world positions, undo restores parents, order and locals exactly") {
        Fixture f;
        const EntityID a      = f.commands.CreateEntity("A");
        const EntityID b      = f.commands.CreateEntity("B");
        const EntityID target = f.commands.CreateEntity("Target");
        f.commands.CreateEntity("C");
        f.scene.SetLocalPosition(a, {1.f, 2.f, 3.f});
        f.scene.SetLocalPosition(b, {-4.f, 0.f, 5.f});
        f.scene.SetLocalPosition(target, {10.f, 0.f, 0.f});
        f.scene.SetLocalRotation(target, {0.f, 90.f, 0.f});
        f.scene.SetLocalScale(target, {2.f, 2.f, 2.f});
        f.stack.Clear();

        const vec3 aWorld = f.WorldPosition(a);
        const vec3 bWorld = f.WorldPosition(b);
        const std::string start = f.Text();

        CHECK(f.commands.Reparent({a, b}, target) == 2);
        CHECK(f.scene.GetParent(a) == target);
        CHECK(f.scene.GetParent(b) == target);
        CHECK(f.Names(target) == std::vector<std::string>{"A", "B"});
        CHECK(f.Names(INVALID_ENTITY) == std::vector<std::string>{"Target", "C"});
        CHECK(Near(f.WorldPosition(a), aWorld));
        CHECK(Near(f.WorldPosition(b), bWorld));
        CHECK(f.stack.UndoCount() == 1);
        CHECK(f.stack.UndoLabel() == "Move 2 entities under \"Target\"");
        const std::string moved = f.Text();

        f.commands.Undo();
        CHECK(f.Text() == start);
        CHECK(f.Names(INVALID_ENTITY) == std::vector<std::string>{"A", "B", "Target", "C"});
        f.commands.Redo();
        CHECK(f.Text() == moved);
    }

    TEST_CASE("Back to the top level: empty space makes roots, world positions kept") {
        Fixture f;
        const EntityID parent = f.commands.CreateEntity("Parent");
        const EntityID child  = f.commands.CreateEntity("Child", parent);
        f.scene.SetLocalPosition(parent, {3.f, 0.f, 0.f});
        f.scene.SetLocalPosition(child, {0.f, 1.f, 0.f});
        f.stack.Clear();
        const vec3 world = f.WorldPosition(child);
        const std::string start = f.Text();

        CHECK(f.commands.Reparent({child}, INVALID_ENTITY) == 1);
        CHECK(f.scene.GetParent(child) == INVALID_ENTITY);
        CHECK(f.Names(INVALID_ENTITY) == std::vector<std::string>{"Parent", "Child"});
        CHECK(Near(f.WorldPosition(child), world));
        CHECK(f.stack.UndoLabel() == "Move \"Child\" to the top level");

        f.commands.Undo();
        CHECK(f.Text() == start);
    }

    TEST_CASE("A drop into its own subtree, onto itself or onto its current parent does nothing") {
        Fixture f;
        const EntityID parent     = f.commands.CreateEntity("Parent");
        const EntityID child      = f.commands.CreateEntity("Child", parent);
        const EntityID grandchild = f.commands.CreateEntity("Grandchild", child);
        f.stack.Clear();
        const std::string start = f.Text();

        CHECK(f.commands.Reparent({parent}, grandchild) == 0);
        CHECK(f.commands.Reparent({parent}, parent) == 0);
        CHECK(f.commands.Reparent({child}, parent) == 0);
        CHECK(f.stack.UndoCount() == 0);
        CHECK(f.Text() == start);
    }

    TEST_CASE("A selected parent and child move together: only the parent is reparented") {
        Fixture f;
        const EntityID parent = f.commands.CreateEntity("Parent");
        const EntityID child  = f.commands.CreateEntity("Child", parent);
        const EntityID target = f.commands.CreateEntity("Target");
        f.stack.Clear();

        CHECK(f.commands.Reparent({child, parent}, target) == 1);
        CHECK(f.scene.GetParent(parent) == target);
        CHECK(f.scene.GetParent(child) == parent); // still under its parent
    }

    TEST_CASE("Entities from different parents come back to their own places on undo") {
        Fixture f;
        const EntityID p1 = f.commands.CreateEntity("P1");
        const EntityID p2 = f.commands.CreateEntity("P2");
        f.commands.CreateEntity("X", p1);
        const EntityID y = f.commands.CreateEntity("Y", p1);
        f.commands.CreateEntity("Z", p1);
        const EntityID w = f.commands.CreateEntity("W", p2);
        f.commands.CreateEntity("V", p2);
        const EntityID target = f.commands.CreateEntity("Target");
        f.stack.Clear();
        const std::string start = f.Text();

        CHECK(f.commands.Reparent({w, y}, target) == 2);
        CHECK(f.Names(target) == std::vector<std::string>{"W", "Y"});
        CHECK(f.Names(p1) == std::vector<std::string>{"X", "Z"});
        CHECK(f.Names(p2) == std::vector<std::string>{"V"});

        f.commands.Undo();
        CHECK(f.Text() == start);
        CHECK(f.Names(p1) == std::vector<std::string>{"X", "Y", "Z"});
        CHECK(f.Names(p2) == std::vector<std::string>{"W", "V"});
    }

    TEST_CASE("Mixed: delete, duplicate and reparent, undo all is the start, redo all the end") {
        Fixture f;
        f.scene.CreateEntity("Seed");
        const std::string start = f.Text();

        const EntityID a = f.commands.CreateEntity("A");
        const EntityID b = f.commands.CreateEntity("B");
        const EntityID c = f.commands.CreateEntity("C");
        f.scene.SetLocalPosition(b, {2.f, 0.f, 0.f});
        const std::vector<EntityID> copies = f.commands.DuplicateAll({a, b});
        REQUIRE(copies.size() == 2);
        f.commands.Reparent(copies, c);
        f.commands.DeleteSubtrees({a, b});
        const std::string end = f.Text();

        while (f.stack.CanUndo()) REQUIRE(f.commands.Undo().status == UndoStack::Status::Done);
        CHECK(f.Text() == start);
        while (f.stack.CanRedo()) REQUIRE(f.commands.Redo().status == UndoStack::Status::Done);
        CHECK(f.Text() == end);
    }
}