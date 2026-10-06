#include <doctest/doctest.h>
#include "material_editor.hpp"
#include "editor_commands.hpp"
#include "scene_manager.hpp"
#include "asset_reloader.hpp"
#include "cooker.hpp"
#include "file_utils.hpp"

#include "support/cooked_files.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// ── MaterialEditor (Phase 19, Step 5) ──────────────────────────────────────
// The real watcher, asset database, material registry and reloader on a
// scratch tree; "a frame" is one watcher poll + event delivery + the
// registry's FlushPending, in the order the editor runs them. The one thing
// replaced is the clock: file times are set by hand, because a write and a
// cook inside the same file-system tick look unchanged to the scanner.

namespace fs = std::filesystem;

namespace material_editor_test {

    constexpr uint32_t k_stoneTint = 0xFF808080;
    constexpr uint32_t k_brickTint = 0xFF2040C0;

    const AssetID k_textureA = {0x5db91123181f43baull, 0xb75a792fa740a1b3ull};

    bool DeletePermanently(const std::vector<fs::path>& paths, std::string* error) {
        for (const fs::path& path : paths) {
            std::error_code ec;
            fs::remove_all(path, ec);
            if (ec) {
                *error = ec.message();
                return false;
            }
        }
        return true;
    }

    void WriteText(const fs::path& path, const std::string& text) {
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        std::ofstream file(path, std::ios::binary);
        file << text;
    }

    struct Fixture {
        TestFiles::ScratchDir dir{"material_editor"};
        EventBus              bus;
        AssetDatabase         database;
        AssetWatcher          watcher;
        MaterialRegistry      materials;
        TextureRegistry       textures;
        AssetReloader         reloader;
        MaterialEditor        editor;

        bool                     editing = true;
        std::vector<std::string> warnings;
        AssetID                  stone, brick;

        fs::path Src(const char* relative) const { return fs::path(dir.root) / "src" / relative; }
        std::string SrcRoot() const { return (fs::path(dir.root) / "src").generic_string(); }
        std::string Cooked() const { return (fs::path(dir.root) / "cooked").generic_string(); }

        Fixture() {
            MaterialSource stoneData;
            stoneData.tint = k_stoneTint;
            MaterialSource brickData;
            brickData.tint = k_brickTint;
            WriteText(Src("materials/stone.noxmat"), WriteMaterialSource(stoneData));
            WriteText(Src("materials/brick.noxmat"), WriteMaterialSource(brickData));

            database.Subscribe(&bus);
            watcher.SetDeleteFunction(&DeletePermanently);
            REQUIRE(watcher.Init(SrcRoot().c_str(), Cooked().c_str(), AssetTable{}, 500, false));
            watcher.FlushEvents(&bus); // ADDED: the database learns both materials

            for (const char* name : {"stone", "brick"}) {
                const std::string path = std::string("materials/") + name + ".noxmat";
                database.ForEach(AssetType::Material, [&](const AssetRecord& r) {
                    if (r.sourcePath == path) (name[0] == 's' ? stone : brick) = r.id;
                });
            }
            REQUIRE(stone.IsValid());
            REQUIRE(brick.IsValid());

            materials.Init(Cooked().c_str());
            textures.Init(Cooked().c_str());
            REQUIRE(materials.Load(stone));
            REQUIRE(materials.Load(brick));

            reloader.Init(&bus, nullptr, nullptr, &materials);
            reloader.SetMaterialHold([this](const AssetID& id) { return editor.IsDirty(id); });

            editor.isEditing = [this] { return editing; };
            editor.onWarning = [this](const char*, const std::string& message) { warnings.push_back(message); };
            editor.Init(&materials, &watcher, &database, &bus, SrcRoot());
        }

        ~Fixture() {
            editor.Shutdown();
            reloader.Shutdown();
            database.Unsubscribe();
            materials.Shutdown();
        }

        // A cooked file's time is set back, so anything written after it is
        // newer to the scanner — whatever the file system's tick is
        void AgeCooked() const {
            for (const AssetID& id : {stone, brick}) {
                char path[512];
                REQUIRE(MakeCookedPath(path, sizeof(path), Cooked().c_str(), id, AssetType::Material));
                std::error_code ec;
                fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(1), ec);
            }
        }

        // One editor frame: the watcher's poll, event delivery, registry reloads
        void Frame() {
            watcher.ScanOnce();
            watcher.FlushEvents(&bus);
            materials.FlushPending(&textures);
        }

        MaterialSource OnDisk(const char* relative) const {
            std::string    text;
            MaterialSource material;
            REQUIRE(ReadWholeFile(Src(relative).string().c_str(), &text, 4096));
            std::string error;
            REQUIRE_MESSAGE(ParseMaterialSource(text, &material, &error), error);
            return material;
        }

        // An outside edit of a source file (a text editor, git)
        void EditOutside(const char* relative, const uint32_t tint) {
            MaterialSource data;
            data.tint = tint;
            WriteText(Src(relative), WriteMaterialSource(data));
            std::error_code ec;
            fs::last_write_time(Src(relative), fs::file_time_type::clock::now() + std::chrono::hours(1), ec);
        }

        uint32_t Tint(const AssetID& id) const { return materials.Get(id)->tint; }
    };

} // namespace material_editor_test

using namespace material_editor_test;

TEST_SUITE("MaterialEditor") {

    TEST_CASE("An edit applies live and marks the material dirty, without touching the disk") {
        Fixture fx;
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));

        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        CHECK(fx.Tint(fx.stone) == 0xFF0000FFu);
        CHECK(fx.materials.Resolve(fx.stone, &fx.textures).tint == 0xFF0000FFu); // every entity sees it
        CHECK(fx.editor.IsDirty(fx.stone));
        CHECK_FALSE(fx.editor.IsDirty(fx.brick));
        CHECK(fx.editor.DirtyCount() == 1);
        CHECK(fx.editor.Dirty() == std::vector<AssetID>{fx.stone});

        CHECK(fx.OnDisk("materials/stone.noxmat").tint == k_stoneTint); // nothing written
        CHECK(fx.editor.WritesInFlight() == 0);
    }

    TEST_CASE("A texture edit requests the texture at the next flush") {
        Fixture fx;
        REQUIRE(fx.editor.SetTexture(fx.stone, k_textureA));
        CHECK(fx.materials.Get(fx.stone)->texture == k_textureA);
        CHECK(fx.textures.Count() == 0);
        fx.materials.FlushPending(&fx.textures);
        CHECK(fx.textures.Count() == 1);
    }

    TEST_CASE("Editing back to the original value is clean again") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        REQUIRE(fx.editor.SetTint(fx.stone, k_stoneTint));
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK(fx.editor.DirtyCount() == 0);

        // ...and an edit that changes nothing doesn't start tracking
        REQUIRE(fx.editor.SetTint(fx.brick, k_brickTint));
        CHECK(fx.editor.DirtyCount() == 0);
    }

    TEST_CASE("Save writes the file; the success event cleans it and the saved data stays live") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        REQUIRE(fx.editor.Save(fx.stone));
        CHECK(fx.editor.IsSaving(fx.stone));
        CHECK(fx.editor.IsDirty(fx.stone)); // dirty until the write is confirmed
        CHECK(fx.editor.WritesInFlight() == 1);
        CHECK(fx.OnDisk("materials/stone.noxmat").tint == k_stoneTint); // not yet

        fx.AgeCooked();
        fx.Frame();

        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK_FALSE(fx.editor.IsSaving(fx.stone));
        CHECK(fx.editor.WritesInFlight() == 0);
        CHECK(fx.OnDisk("materials/stone.noxmat").tint == 0xFF0000FFu);
        CHECK(fx.Tint(fx.stone) == 0xFF0000FFu); // and the re-cook reloaded the same data
        CHECK(fx.warnings.empty());               // our own save is not an outside change
    }

    TEST_CASE("A write that fails keeps the material dirty, and Save can be retried") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));

        // Moved first, then saved to the path the database still has: the
        // watcher carries them out in that order, so the write finds no file
        fx.watcher.RequestMove("materials/stone.noxmat", "materials/granite.noxmat");
        REQUIRE(fx.editor.Save(fx.stone));
        fx.AgeCooked();
        fx.Frame();

        CHECK(fx.editor.IsDirty(fx.stone)); // not saved
        CHECK_FALSE(fx.editor.IsSaving(fx.stone));
        CHECK(fx.Tint(fx.stone) == 0xFF0000FFu); // the edit is still live
        CHECK(fx.OnDisk("materials/granite.noxmat").tint == k_stoneTint);

        // The move was seen meanwhile (MOVED), so the retry goes to the new path
        REQUIRE(fx.editor.Save(fx.stone));
        fx.AgeCooked();
        fx.Frame();
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK(fx.OnDisk("materials/granite.noxmat").tint == 0xFF0000FFu);
    }

    TEST_CASE("A failure event leaves the baseline alone") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        REQUIRE(fx.editor.Save(fx.stone));

        AssetFileOpEvent failed;
        failed.op        = AssetFileOp::WriteMaterial;
        failed.succeeded = false;
        std::snprintf(failed.path, sizeof(failed.path), "materials/stone.noxmat");
        fx.bus.Publish(EVENT_ASSET_FILE_OP, &failed);

        CHECK(fx.editor.IsDirty(fx.stone));
        CHECK_FALSE(fx.editor.IsSaving(fx.stone));
        CHECK(fx.editor.Save(fx.stone)); // nothing in flight any more: it goes again
    }

    TEST_CASE("Edits after Save stay dirty and are not overwritten by the reload of the saved file") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF)); // A
        REQUIRE(fx.editor.Save(fx.stone));
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF00FF00)); // B, before the write is confirmed

        fx.AgeCooked();
        fx.Frame();

        CHECK(fx.OnDisk("materials/stone.noxmat").tint == 0xFF0000FFu); // A is what was written
        CHECK(fx.editor.IsDirty(fx.stone));                              // B is not saved
        CHECK(fx.Tint(fx.stone) == 0xFF00FF00u);                         // and the re-cook didn't take it away
        CHECK(fx.warnings.empty());

        REQUIRE(fx.editor.Save(fx.stone));
        fx.AgeCooked();
        fx.Frame();
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK(fx.OnDisk("materials/stone.noxmat").tint == 0xFF00FF00u);
        CHECK(fx.Tint(fx.stone) == 0xFF00FF00u);
    }

    TEST_CASE("Two saves before a poll are carried out in order") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        REQUIRE(fx.editor.Save(fx.stone));
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF00FF00));
        REQUIRE(fx.editor.Save(fx.stone));
        CHECK_FALSE(fx.editor.Save(fx.stone)); // nothing newer than what is on its way
        CHECK(fx.editor.WritesInFlight() == 2);

        fx.AgeCooked();
        fx.Frame();
        CHECK(fx.OnDisk("materials/stone.noxmat").tint == 0xFF00FF00u);
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK(fx.editor.WritesInFlight() == 0);
    }

    TEST_CASE("SaveAll queues every dirty material and nothing else") {
        Fixture fx;
        CHECK(fx.editor.SaveAll() == 0);
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        REQUIRE(fx.editor.SetTint(fx.brick, 0xFF00FF00));
        CHECK(fx.editor.SaveAll() == 2);
        CHECK(fx.editor.SaveAll() == 0); // both already on their way

        fx.AgeCooked();
        fx.Frame();
        CHECK(fx.editor.DirtyCount() == 0);
        CHECK(fx.OnDisk("materials/stone.noxmat").tint == 0xFF0000FFu);
        CHECK(fx.OnDisk("materials/brick.noxmat").tint == 0xFF00FF00u);
    }

    TEST_CASE("Revert goes back to what is on disk; RevertAll is Don't Save") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        REQUIRE(fx.editor.SetTexture(fx.brick, k_textureA));

        fx.editor.Revert(fx.stone);
        CHECK(fx.Tint(fx.stone) == k_stoneTint);
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK(fx.editor.IsDirty(fx.brick));

        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF123456));
        fx.editor.RevertAll();
        CHECK(fx.editor.DirtyCount() == 0);
        CHECK(fx.Tint(fx.stone) == k_stoneTint);
        CHECK_FALSE(fx.materials.Get(fx.brick)->texture.IsValid());
        CHECK(fx.OnDisk("materials/stone.noxmat").tint == k_stoneTint); // the disk never changed
    }

    TEST_CASE("An outside change to a dirty material keeps the edit and warns once; Revert takes the disk version") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));

        fx.EditOutside("materials/stone.noxmat", 0xFFABCDEF);
        fx.Frame();
        CHECK(fx.warnings.size() == 1);
        CHECK(fx.editor.HasDiskChange(fx.stone));
        CHECK(fx.Tint(fx.stone) == 0xFF0000FFu); // the in-memory edit wins

        fx.EditOutside("materials/stone.noxmat", 0xFF999999); // changed again: no second warning
        fx.Frame();
        CHECK(fx.warnings.size() == 1);

        fx.editor.Revert(fx.stone);
        fx.Frame(); // the reload
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK_FALSE(fx.editor.HasDiskChange(fx.stone));
        CHECK(fx.Tint(fx.stone) == 0xFF999999u); // the disk version
    }

    TEST_CASE("Save after an outside change overwrites the file") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        fx.EditOutside("materials/stone.noxmat", 0xFFABCDEF);
        fx.Frame();
        REQUIRE(fx.editor.HasDiskChange(fx.stone));

        REQUIRE(fx.editor.Save(fx.stone));
        fx.AgeCooked();
        fx.Frame();
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK_FALSE(fx.editor.HasDiskChange(fx.stone));
        CHECK(fx.OnDisk("materials/stone.noxmat").tint == 0xFF0000FFu);
        CHECK(fx.Tint(fx.stone) == 0xFF0000FFu);
    }

    TEST_CASE("Editing back to the original after an outside change shows the disk version") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        fx.EditOutside("materials/stone.noxmat", 0xFFABCDEF);
        fx.Frame();
        REQUIRE(fx.editor.HasDiskChange(fx.stone));

        REQUIRE(fx.editor.SetTint(fx.stone, k_stoneTint)); // equal to the old baseline: clean...
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        fx.Frame();                                        // ...so the changed file is taken
        CHECK(fx.Tint(fx.stone) == 0xFFABCDEFu);
    }

    TEST_CASE("A clean material hot-reloads on an outside change, as before") {
        Fixture fx;
        fx.EditOutside("materials/brick.noxmat", 0xFF010203);
        fx.Frame();
        CHECK(fx.Tint(fx.brick) == 0xFF010203u);
        CHECK(fx.warnings.empty());
    }

    TEST_CASE("Read-only while playing: no edits, no saves, edits made before keep") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));

        fx.editing = false;
        CHECK_FALSE(fx.editor.IsEditable());
        CHECK_FALSE(fx.editor.SetTint(fx.brick, 0xFF00FF00));
        CHECK_FALSE(fx.editor.SetTexture(fx.stone, k_textureA));
        CHECK_FALSE(fx.editor.Save(fx.stone));
        CHECK(fx.Tint(fx.brick) == k_brickTint);
        CHECK(fx.Tint(fx.stone) == 0xFF0000FFu);

        fx.editing = true; // Stop
        CHECK(fx.editor.IsDirty(fx.stone));
        CHECK(fx.editor.Save(fx.stone));
    }

    TEST_CASE("Deleting a dirty material drops its unsaved edit") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        fx.watcher.RequestDelete({"materials/stone.noxmat"});
        fx.Frame();
        CHECK(fx.editor.DirtyCount() == 0);
        CHECK_FALSE(fx.editor.Save(fx.stone));
    }

    TEST_CASE("A moved dirty material keeps its edit and saves to its new path") {
        Fixture fx;
        REQUIRE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        fx.watcher.RequestMove("materials/stone.noxmat", "materials/granite.noxmat");
        fx.Frame();

        CHECK(fx.editor.IsDirty(fx.stone));
        CHECK(fx.Tint(fx.stone) == 0xFF0000FFu);
        REQUIRE(fx.editor.Save(fx.stone));
        fx.AgeCooked();
        fx.Frame();
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));
        CHECK(fx.OnDisk("materials/granite.noxmat").tint == 0xFF0000FFu);
    }

    TEST_CASE("What can't be edited is refused: unknown, unloaded, or about to be reloaded") {
        Fixture fx;
        CHECK_FALSE(fx.editor.SetTint(AssetID::Generate(), 0xFF0000FF)); // not a material

        fx.materials.MarkStale(fx.stone); // a reload is scheduled: the edit would be replaced
        CHECK_FALSE(fx.editor.CanEdit(fx.stone));
        CHECK_FALSE(fx.editor.SetTint(fx.stone, 0xFF0000FF));
        fx.materials.FlushPending(&fx.textures);
        CHECK(fx.editor.CanEdit(fx.stone));
        CHECK(fx.editor.SetTint(fx.stone, 0xFF0000FF));

        fx.editor.RevertAll();
        fx.materials.Unload(fx.stone); // not loaded
        CHECK_FALSE(fx.editor.CanEdit(fx.stone));
        CHECK_FALSE(fx.editor.SetTint(fx.stone, 0xFF0000FF));

        CHECK_FALSE(fx.editor.Save(fx.brick)); // clean: nothing to save
    }

    TEST_CASE("Nothing works before Init") {
        MaterialEditor editor;
        CHECK_FALSE(editor.IsEditable());
        CHECK_FALSE(editor.SetTint(AssetID::Generate(), 1));
        CHECK_FALSE(editor.Save(AssetID::Generate()));
        CHECK(editor.DirtyCount() == 0);
        editor.RevertAll(); // no crash
    }
}

// ── Undo of material edits (Phase 20, Step 5) ──────────────────────────────
// EditorCommands::EditMaterial on the same fixture: the material's dirty
// state must follow undo / redo, and the scene must never be marked dirty.

namespace material_editor_test {

    struct UndoFixture : Fixture {
        UndoStack      stack;
        EditorCommands commands;
        int            sceneChanges = 0;

        UndoFixture() {
            commands.SetUndoStack(&stack);
            commands.SetMaterialEditor(&editor, &materials);
            commands.onChanged = [this] { ++sceneChanges; };
        }

        bool Tint(const AssetID& id, const uint32_t tint, const char* name = "stone") {
            MaterialData data = *materials.Get(id);
            data.tint         = tint;
            return commands.EditMaterial(id, data, name);
        }
        uint32_t TintOf(const AssetID& id) const { return Fixture::Tint(id); }
    };

} // namespace material_editor_test

TEST_SUITE("MaterialEditor - undo") {

    TEST_CASE("An edit is one step; undoing back to the disk value makes the material clean again") {
        UndoFixture fx;
        REQUIRE(fx.Tint(fx.stone, 0xFF0000FF));
        CHECK(fx.editor.IsDirty(fx.stone));
        CHECK(fx.stack.UndoLabel() == "Edit material \"stone\"");

        CHECK(fx.commands.Undo().status == UndoStack::Status::Done);
        CHECK(fx.TintOf(fx.stone) == k_stoneTint);
        CHECK_FALSE(fx.editor.IsDirty(fx.stone));

        CHECK(fx.commands.Redo().status == UndoStack::Status::Done);
        CHECK(fx.TintOf(fx.stone) == 0xFF0000FFu);
        CHECK(fx.editor.IsDirty(fx.stone));

        CHECK(fx.sceneChanges == 0); // a material is not the scene
    }

    TEST_CASE("A tint drag is one step back to the value before the drag") {
        UndoFixture fx;
        fx.commands.BeginMerge(7);
        for (uint32_t i = 1; i <= 20; ++i) REQUIRE(fx.Tint(fx.stone, 0xFF000000u + i));
        fx.commands.EndMerge();
        CHECK(fx.stack.UndoCount() == 1);
        fx.commands.Undo();
        CHECK(fx.TintOf(fx.stone) == k_stoneTint);
    }

    TEST_CASE("Undoing an edit that was saved makes the material dirty again") {
        UndoFixture fx;
        REQUIRE(fx.Tint(fx.stone, 0xFF0000FF));
        REQUIRE(fx.editor.Save(fx.stone));
        fx.AgeCooked();
        fx.Frame();
        REQUIRE_FALSE(fx.editor.IsDirty(fx.stone));

        fx.commands.Undo();
        CHECK(fx.TintOf(fx.stone) == k_stoneTint);
        CHECK(fx.editor.IsDirty(fx.stone)); // differs from the saved file now
    }

    TEST_CASE("An unchanged value or a material that can't be edited records nothing") {
        UndoFixture fx;
        CHECK_FALSE(fx.Tint(fx.stone, k_stoneTint));
        fx.editing = false; // Play
        CHECK_FALSE(fx.Tint(fx.stone, 0xFF0000FF));
        CHECK(fx.stack.UndoCount() == 0);
    }

    TEST_CASE("A deleted material's step fails cleanly and is dropped") {
        UndoFixture fx;
        REQUIRE(fx.Tint(fx.stone, 0xFF0000FF));
        REQUIRE(fx.Tint(fx.brick, 0xFF00FF00, "brick"));
        fx.watcher.RequestDelete({"materials/brick.noxmat"});
        fx.Frame();

        const UndoStack::Result result = fx.commands.Undo();
        CHECK(result.status == UndoStack::Status::Failed);
        CHECK(result.label == "Edit material \"brick\"");
        CHECK(fx.commands.Undo().status == UndoStack::Status::Done); // stone's step still works
        CHECK(fx.TintOf(fx.stone) == k_stoneTint);
    }

    TEST_CASE("Scene and material steps share one history") {
        UndoFixture fx;
        SceneManager scene;
        fx.commands.SetScene(&scene);
        const EntityID box = fx.commands.CreateEntity("Box");
        REQUIRE(box != INVALID_ENTITY);
        REQUIRE(fx.Tint(fx.stone, 0xFF0000FF));
        CHECK(fx.sceneChanges == 1); // only the create

        fx.commands.Undo(); // the material
        CHECK(fx.TintOf(fx.stone) == k_stoneTint);
        CHECK(scene.GetAllEntities(nullptr, 0) == 1);
        fx.commands.Undo(); // the create
        CHECK(scene.GetAllEntities(nullptr, 0) == 0);
        CHECK(fx.sceneChanges == 2);
    }
}