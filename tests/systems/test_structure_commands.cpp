#include <doctest/doctest.h>
#include "editor_commands.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"

#include <string>
#include <vector>

// ── Structure commands (Phase 20, Step 4) ──────────────────────────────────
// Create, duplicate, delete, rename and the mesh / material drops, on a real
// SceneManager. "Exact" always means the serialized text is identical.

namespace {

const AssetID k_mesh     = {0x50f43bc6afc345a2ull, 0xb14d19633300de37ull};
const AssetID k_mesh2    = {0x0900a0ed57984027ull, 0xb34f94868db7b885ull};
const AssetID k_material = {0x3a7c1e9d4b2f4c81ull, 0x9e05d6a2b7c84f13ull};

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

    std::vector<std::string> RootNames() {
        std::vector<EntityID> roots(scene.GetAllEntities(nullptr, 0));
        if (!roots.empty()) roots.resize(scene.GetRootEntities(roots.data(), static_cast<uint32_t>(roots.size())));
        std::vector<std::string> names;
        for (const EntityID e : roots) names.push_back(Name(e));
        return names;
    }

    void UndoAll() { while (stack.CanUndo()) REQUIRE(commands.Undo().status == UndoStack::Status::Done); }
    void RedoAll() { while (stack.CanRedo()) REQUIRE(commands.Redo().status == UndoStack::Status::Done); }
};

} // namespace

TEST_SUITE("EditorCommands - create, duplicate, delete") {

    TEST_CASE("Create -> undo -> redo brings back the same entity (same UUID), exactly") {
        Fixture f;
        f.scene.CreateEntity("Existing");
        const std::string start = f.Text();

        const EntityID created = f.commands.CreateEntity("New");
        REQUIRE(created != INVALID_ENTITY);
        const EntityUUID uuid = f.scene.GetEntityUUID(created);
        const std::string after = f.Text();
        CHECK(f.stack.UndoLabel() == "Create \"New\"");

        f.commands.Undo();
        CHECK(f.Text() == start);
        CHECK(f.scene.FindEntityByUUID(uuid) == INVALID_ENTITY);
        f.commands.Redo();
        CHECK(f.Text() == after);
        CHECK(f.scene.FindEntityByUUID(uuid) != INVALID_ENTITY);
    }

    TEST_CASE("Delete a middle sibling with children -> undo puts it back in the same place, exactly") {
        Fixture f;
        const EntityID a = f.commands.CreateEntity("A");
        const EntityID b = f.commands.CreateEntity("B");
        f.commands.CreateEntity("C");
        const EntityID b1 = f.commands.CreateEntity("B1", b);
        f.commands.CreateEntity("B2", b);
        f.commands.CreateEntity("B1a", b1);
        f.scene.SetLocalPosition(a, {1.f, 2.f, 3.f}); // something beyond names
        f.stack.Clear();

        const EntityUUID bUUID  = f.scene.GetEntityUUID(b);
        const EntityUUID b1UUID = f.scene.GetEntityUUID(b1);
        const std::string start = f.Text();

        CHECK(f.commands.DeleteSubtree(b) == 4);
        CHECK(f.RootNames() == std::vector<std::string>{"A", "C"});
        CHECK(f.stack.UndoLabel() == "Delete \"B\"");
        const std::string deleted = f.Text();

        f.commands.Undo();
        CHECK(f.Text() == start);
        CHECK(f.RootNames() == std::vector<std::string>{"A", "B", "C"});
        CHECK(f.scene.FindEntityByUUID(bUUID) != INVALID_ENTITY);
        CHECK(f.scene.GetParent(f.scene.FindEntityByUUID(b1UUID)) == f.scene.FindEntityByUUID(bUUID));

        f.commands.Redo();
        CHECK(f.Text() == deleted);
    }

    TEST_CASE("An earlier edit on a deleted entity still undoes once the delete is undone") {
        Fixture f;
        const EntityID box = f.commands.CreateEntity("Box");
        CHECK(f.commands.RenameEntity(box, "Crate"));
        CHECK(f.commands.DeleteSubtree(box) == 1);

        f.commands.Undo(); // the delete
        f.commands.Undo(); // the rename — on the restored entity
        CHECK(f.scene.FindEntityByName("Box") != INVALID_ENTITY);
        CHECK(f.scene.FindEntityByName("Crate") == INVALID_ENTITY);
        f.commands.Undo(); // the create
        CHECK(f.scene.GetAllEntities(nullptr, 0) == 0);

        f.RedoAll();
        CHECK(f.scene.GetAllEntities(nullptr, 0) == 0); // created, renamed, deleted again
    }

    TEST_CASE("Duplicate: the copy is new (new UUIDs), undo removes it, redo brings back the same copy") {
        Fixture f;
        const EntityID original = f.commands.CreateEntity("Original");
        f.commands.CreateEntity("Child", original);
        f.commands.CreateEntity("After");
        f.stack.Clear();
        const std::string start = f.Text();

        const EntityID copy = f.commands.Duplicate(original);
        REQUIRE(copy != INVALID_ENTITY);
        const EntityUUID copyUUID = f.scene.GetEntityUUID(copy);
        CHECK(copyUUID != f.scene.GetEntityUUID(original));
        CHECK(f.stack.UndoLabel() == "Duplicate \"Original\"");
        const std::string duplicated = f.Text();

        f.commands.Undo();
        CHECK(f.Text() == start);
        f.commands.Redo();
        CHECK(f.Text() == duplicated);
        CHECK(f.scene.FindEntityByUUID(copyUUID) != INVALID_ENTITY);
    }

    TEST_CASE("Undoing a parent's delete brings back a child created later, undoing that create then removes it") {
        Fixture f;
        const EntityID parent = f.commands.CreateEntity("P");
        f.commands.CreateEntity("C", parent);
        f.commands.DeleteSubtree(parent);

        f.commands.Undo(); // P and C are back
        CHECK(f.scene.FindEntityByName("C") != INVALID_ENTITY);
        f.commands.Undo(); // the create of C
        CHECK(f.scene.FindEntityByName("C") == INVALID_ENTITY);
        CHECK(f.scene.FindEntityByName("P") != INVALID_ENTITY);
    }

    TEST_CASE("Entities created by someone else (the Scene view's mesh drop) become one step") {
        Fixture f;
        f.commands.CreateEntity("Existing");
        f.stack.Clear();
        const std::string start = f.Text();

        std::vector<EntityID> dropped;
        for (const char* name : {"M1", "M2", "M3"}) {
            const EntityID e = f.scene.CreateEntity(name);
            f.scene.SetSiblingOrder(e, static_cast<uint32_t>(f.RootNames().size()));
            f.scene.SetMesh(e, k_mesh);
            dropped.push_back(e);
        }
        CHECK(f.commands.RecordCreated(dropped, "Drop 3 meshes"));
        const std::string after = f.Text();
        CHECK(f.stack.UndoCount() == 1);

        f.commands.Undo();
        CHECK(f.Text() == start);
        f.commands.Redo();
        CHECK(f.Text() == after);
        CHECK(f.RootNames() == std::vector<std::string>{"Existing", "M1", "M2", "M3"});
    }
}

TEST_SUITE("EditorCommands - rename and drops") {

    TEST_CASE("Rename: undo / redo, an empty or unchanged name records nothing") {
        Fixture f;
        const EntityID e = f.commands.CreateEntity("Old");
        f.stack.Clear();

        CHECK_FALSE(f.commands.RenameEntity(e, "Old"));
        CHECK_FALSE(f.commands.RenameEntity(e, ""));
        CHECK_FALSE(f.commands.RenameEntity(e, nullptr));
        CHECK(f.stack.UndoCount() == 0);

        CHECK(f.commands.RenameEntity(e, "New"));
        CHECK(f.stack.UndoLabel() == "Rename \"Old\" to \"New\"");
        f.commands.Undo();
        CHECK(f.Name(e) == "Old");
        f.commands.Redo();
        CHECK(f.Name(e) == "New");
    }

    TEST_CASE("SetMesh on an entity without nox.Mesh: add + set is one step, undo removes the component") {
        Fixture f;
        const EntityID e = f.commands.CreateEntity("E");
        f.stack.Clear();
        const std::string start = f.Text();

        CHECK(f.commands.SetMesh(e, k_mesh));
        AssetID mesh;
        REQUIRE(f.scene.GetMesh(e, &mesh));
        CHECK(mesh == k_mesh);
        CHECK(f.stack.UndoCount() == 1);
        CHECK(f.stack.UndoLabel() == "Assign mesh to \"E\"");
        const std::string after = f.Text();

        f.commands.Undo();
        CHECK_FALSE(f.scene.GetMesh(e, nullptr));
        CHECK(f.Text() == start);
        f.commands.Redo();
        CHECK(f.Text() == after);

        // Already has one: only the field changes; the same mesh again records nothing
        CHECK(f.commands.SetMesh(e, k_mesh2));
        CHECK_FALSE(f.commands.SetMesh(e, k_mesh2));
        f.commands.Undo();
        REQUIRE(f.scene.GetMesh(e, &mesh));
        CHECK(mesh == k_mesh);
        CHECK_FALSE(f.commands.SetMesh(e, INVALID_ASSET));
    }

    TEST_CASE("AssignMaterial keeps the tint override and undoes exactly") {
        Fixture f;
        const EntityID e = f.commands.CreateEntity("E");
        f.scene.SetMaterial(e, k_mesh2, 0xFF0000FFu); // some other material, red tint
        f.stack.Clear();
        const std::string start = f.Text();

        CHECK(f.commands.AssignMaterial(e, k_material));
        AssetID  material;
        uint32_t tint = 0;
        f.scene.GetMaterial(e, &material, &tint);
        CHECK(material == k_material);
        CHECK(tint == 0xFF0000FFu);

        f.commands.Undo();
        CHECK(f.Text() == start);
    }

    TEST_CASE("Everything mixed: undo all is exactly the start, redo all exactly the end") {
        Fixture f;
        f.scene.CreateEntity("Seed");
        const std::string start = f.Text();

        const EntityID a = f.commands.CreateEntity("A");
        const EntityID b = f.commands.CreateEntity("B", a);
        f.commands.SetMesh(b, k_mesh);
        f.commands.AssignMaterial(b, k_material);
        const EntityID copy = f.commands.Duplicate(a);
        f.commands.RenameEntity(copy, "A copy");
        f.commands.DeleteSubtree(a);
        f.commands.CreateEntity("C", copy);
        const std::string end = f.Text();

        f.UndoAll();
        CHECK(f.Text() == start);
        f.RedoAll();
        CHECK(f.Text() == end);
    }
}