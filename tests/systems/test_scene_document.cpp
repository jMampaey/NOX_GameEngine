#include <doctest/doctest.h>
#include "scene_document.hpp"
#include "scene_manager.hpp"

#include "support/cooked_files.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

// ── SceneDocument tests (Phase 14, Step 4) ─────────────────────────────────
// New / Open / Save / Save As, the current path, and both kinds of unsaved-
// change tracking. Real scene and registries, files in a scratch folder.

namespace {

struct Doc {
    TestFiles::ScratchDir dir{"scene_document"};
    SceneManager          scene;
    MaterialRegistry      materials;
    MeshRegistry          meshes;
    TextureRegistry       textures;
    SceneDocument         document;
    int                   replaced = 0;
    bool                  editing  = true;

    Doc() {
        document.Init(&scene, &materials, &meshes, &textures);
        document.onSceneReplaced = [this] { ++replaced; };
        document.isEditing       = [this] { return editing; };
    }

    std::string Path(const char* name) const { return dir.root + "/" + name; }

    // A small scene with a material, saved to `name`
    std::string SaveSample(const char* name) {
        const EntityID box = scene.CreateEntity("Box");
        scene.SetLocalPosition(box, {1.f, 2.f, 3.f});
        scene.SetMaterial(box, AssetID::Generate()); // a material asset (only its ID is saved)
        REQUIRE(document.SaveAs(Path(name).c_str()).ok);
        return Path(name);
    }
};

} // namespace

TEST_SUITE("SceneDocument") {

    TEST_CASE("A fresh document is Untitled, has no path and nothing unsaved") {
        Doc d;
        CHECK(d.document.DisplayName() == "Untitled");
        CHECK_FALSE(d.document.HasPath());
        CHECK_FALSE(d.document.IsMarkedDirty());
        CHECK_FALSE(d.document.HasUnsavedChanges());
    }

    TEST_CASE("Save As writes the file and makes it the current one") {
        Doc d;
        const std::string path = d.SaveSample("level.noxscene");
        CHECK(std::filesystem::exists(path));
        CHECK(d.document.Path() == path);
        CHECK(d.document.DisplayName() == "level");
        CHECK_FALSE(d.document.HasUnsavedChanges());
    }

    TEST_CASE("Save without a file fails and asks for Save As") {
        Doc d;
        const SceneResult result = d.document.Save();
        CHECK_FALSE(result.ok);
        CHECK(std::string(result.message).find("Save As") != std::string::npos);
    }

    TEST_CASE("Open replaces the scene, sets the path and notifies the editor") {
        Doc d;
        const std::string path = d.SaveSample("level.noxscene");
        d.document.New();
        REQUIRE(d.scene.GetAllEntities(nullptr, 0) == 0);

        REQUIRE(d.document.Open(path.c_str()).ok);
        CHECK(d.scene.FindEntityByName("Box") != INVALID_ENTITY);
        CHECK(d.materials.Count() == 1);
        CHECK(d.document.Path() == path);
        CHECK(d.replaced == 2); // New + Open
        CHECK_FALSE(d.document.HasUnsavedChanges());
    }

    TEST_CASE("A failed Open leaves the scene, path and dirty state alone") {
        Doc d;
        const std::string path = d.SaveSample("level.noxscene");
        d.scene.CreateEntity("Unsaved");
        d.document.MarkDirty();

        CHECK_FALSE(d.document.Open(d.Path("missing.noxscene").c_str()).ok);
        CHECK(d.scene.FindEntityByName("Unsaved") != INVALID_ENTITY);
        CHECK(d.document.Path() == path);
        CHECK(d.document.IsMarkedDirty());
        CHECK(d.replaced == 0);
    }

    TEST_CASE("New clears the scene and materials and forgets the file") {
        Doc d;
        d.SaveSample("level.noxscene");
        d.document.New();
        CHECK(d.scene.GetAllEntities(nullptr, 0) == 0);
        CHECK(d.materials.Count() == 0);
        CHECK_FALSE(d.document.HasPath());
        CHECK(d.document.DisplayName() == "Untitled");
        CHECK(d.replaced == 1);
    }

    TEST_CASE("MarkDirty drives the flag, Save clears it") {
        Doc d;
        d.SaveSample("level.noxscene");
        d.scene.SetLocalPosition(d.scene.FindEntityByName("Box"), {9.f, 9.f, 9.f});
        d.document.MarkDirty();
        CHECK(d.document.IsMarkedDirty());
        CHECK(d.document.HasUnsavedChanges());

        REQUIRE(d.document.Save().ok);
        CHECK_FALSE(d.document.IsMarkedDirty());
        CHECK_FALSE(d.document.HasUnsavedChanges());
    }

    TEST_CASE("An edit nobody marked is still found by the exact check") {
        Doc d;
        d.SaveSample("level.noxscene");
        d.scene.CreateEntity("Forgotten"); // no MarkDirty call
        CHECK_FALSE(d.document.IsMarkedDirty());
        CHECK(d.document.HasUnsavedChanges());
    }

    TEST_CASE("An unmarked edit that was undone again leaves nothing unsaved") {
        Doc d;
        d.SaveSample("level.noxscene");
        const EntityID box = d.scene.FindEntityByName("Box");
        d.scene.SetLocalPosition(box, {5.f, 5.f, 5.f});
        d.scene.SetLocalPosition(box, {1.f, 2.f, 3.f}); // back to the saved value
        CHECK_FALSE(d.document.HasUnsavedChanges());
    }

    TEST_CASE("A load-time change keeps a clean document clean") {
        // The editor's startup: game.dll's components are resolved after the
        // scene was opened, which can change how it serializes
        Doc d;
        d.SaveSample("level.noxscene");
        d.document.ApplyLoadChange([&] { d.scene.CreateEntity("Resolved later"); });
        CHECK_FALSE(d.document.IsMarkedDirty());
        CHECK_FALSE(d.document.HasUnsavedChanges());
    }

    TEST_CASE("A load-time change keeps real unsaved edits unsaved") {
        Doc d;
        d.SaveSample("level.noxscene");
        d.scene.SetLocalPosition(d.scene.FindEntityByName("Box"), {9.f, 9.f, 9.f}); // an edit nobody marked
        d.document.ApplyLoadChange([&] { d.scene.CreateEntity("Resolved later"); });
        CHECK(d.document.HasUnsavedChanges());
    }

    TEST_CASE("Edits while playing don't mark the document dirty") {
        Doc d;
        d.SaveSample("level.noxscene");
        d.editing = false; // playing
        d.document.MarkDirty();
        CHECK_FALSE(d.document.IsMarkedDirty());

        d.editing = true;
        d.document.MarkDirty();
        CHECK(d.document.IsMarkedDirty());
    }

    TEST_CASE("Save As to a folder that doesn't exist fails and keeps the old path") {
        Doc d;
        const std::string path = d.SaveSample("level.noxscene");
        CHECK_FALSE(d.document.SaveAs(d.Path("no_such_folder/other.noxscene").c_str()).ok);
        CHECK(d.document.Path() == path);
    }

    TEST_CASE("SetPath follows a moved file and keeps the unsaved state") {
        Doc d;
        d.document.SetPath(d.Path("ignored.noxscene")); // no file yet: ignored
        CHECK_FALSE(d.document.HasPath());

        d.SaveSample("level.noxscene");
        d.scene.CreateEntity("Unsaved");
        d.document.MarkDirty();

        d.document.SetPath(d.Path("renamed.noxscene"));
        CHECK(d.document.Path() == d.Path("renamed.noxscene"));
        CHECK(d.document.DisplayName() == "renamed");
        CHECK(d.document.IsMarkedDirty());
        CHECK(d.document.HasUnsavedChanges());
    }

    TEST_CASE("A scene with an old-style materials table opens, but can't be saved until migrated") {
        Doc d;
        // Version 2: a materials table, nox.Material holding an index into it
        const std::string v2 = R"({
  "format": "noxscene", "version": 2,
  "materials": [ { "name": "Checker", "tint": "FF0000FF" } ],
  "entities": [
    { "name": "Box", "parent": -1, "order": 0,
      "components": { "nox.Transform": {}, "nox.Material": { "handle": 0, "tintOverride": "FFFFFFFF" } } }
  ]
})";
        const std::string path = d.Path("old.noxscene");
        {
            std::ofstream out(path, std::ios::binary);
            REQUIRE(out.good());
            out << v2;
        }

        REQUIRE(d.document.Open(path.c_str()).ok);
        CHECK(d.document.HasLegacyMaterials());
        REQUIRE(d.document.LegacyMaterials().materials.size() == 1);
        CHECK(d.document.LegacyMaterials().materials[0].name == "Checker");
        REQUIRE(d.document.LegacyMaterials().references.size() == 1);
        CHECK(d.document.LegacyMaterials().references[0].entity == d.scene.FindEntityByName("Box"));

        // Saving would drop the table: refused, and the file is untouched
        CHECK_FALSE(d.document.Save().ok);
        CHECK_FALSE(d.document.SaveAs(d.Path("other.noxscene").c_str()).ok);
        CHECK_FALSE(std::filesystem::exists(d.Path("other.noxscene")));
        CHECK(d.document.Path() == path);

        // Migrated (EditorUI::MigrateLegacyMaterials): saving works again, and
        // the scene shows as changed — the file still has the old table
        d.document.ClearLegacyMaterials();
        CHECK_FALSE(d.document.HasLegacyMaterials());
        CHECK(d.document.HasUnsavedChanges());
        REQUIRE(d.document.Save().ok);
        CHECK_FALSE(d.document.HasUnsavedChanges());

        d.document.New(); // a new scene has no table
        CHECK_FALSE(d.document.HasLegacyMaterials());
        CHECK(d.document.SaveAs(d.Path("new.noxscene").c_str()).ok);
    }
}