#include <doctest/doctest.h>
#include "content_browser_model.hpp"
#include "scene_manager.hpp"
#include "support/cooked_files.hpp"
#include "material_fields.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// ── ContentBrowserModel (Phase 18, Step 2) ─────────────────────────────────
// The database is filled through AssetDatabase::Apply (no disk, no watcher);
// scenes and folders come from a hand-written SourceTreeListing. Only
// ListSourceTree touches a scratch directory.

namespace fs = std::filesystem;

namespace content_browser_test {

    AssetID MakeId(const uint64_t n) {
        AssetID id;
        id.hi = 0x1000 + n;
        id.lo = n;
        return id;
    }

    void AddAsset(AssetDatabase& db, const uint64_t n, const AssetType type, const char* path) {
        AssetAddedEvent event;
        event.id   = MakeId(n);
        event.type = type;
        std::snprintf(event.sourcePath, sizeof(event.sourcePath), "%s", path);
        db.Apply(event);
    }

    // game/assets as a typical project:
    //   meshes/crate.obj, meshes/barrel.obj, meshes/props/Lamp.obj
    //   textures/wood.png, textures/crate.png
    //   scenes/default.noxscene, scenes/arena.noxscene
    //   empty/            (only in the listing)
    struct Project {
        AssetDatabase       db;
        SourceTreeListing   listing;
        ContentBrowserModel model;

        Project() {
            AddAsset(db, 1, AssetType::Mesh, "meshes/crate.obj");
            AddAsset(db, 2, AssetType::Mesh, "meshes/barrel.obj");
            AddAsset(db, 3, AssetType::Mesh, "meshes/props/Lamp.obj");
            AddAsset(db, 4, AssetType::Texture, "textures/wood.png");
            AddAsset(db, 5, AssetType::Texture, "textures/crate.png");
            listing.folders = {"meshes", "meshes/props", "textures", "scenes", "empty"};
            listing.scenes  = {"scenes/default.noxscene", "scenes/arena.noxscene"};
            model.Rebuild(db, listing);
        }

        [[nodiscard]] std::vector<std::string> Names() const {
            std::vector<std::string> names;
            for (const BrowserItem& item : model.Items()) names.push_back(item.name);
            return names;
        }
    };

    // A game component with an AssetID field, defined by hand (not
    // NOX_COMPONENT) so it stays out of engine.tests' component list
    struct Decal {
        AssetID texture = INVALID_ASSET;
        AssetID overlay = INVALID_ASSET;
    };
    constexpr const char* NoxComponentName(const Decal*) { return "test.BrowserDecal"; }
    inline void NoxDescribeFields(const Decal*, ComponentFieldList<Decal>& f) {
        f.Add("texture", &Decal::texture);
        f.Add("overlay", &Decal::overlay);
    }

} // namespace content_browser_test

using namespace content_browser_test;

TEST_SUITE("ContentBrowserModel") {

    TEST_CASE("The folder tree has the root first and children sorted by name") {
        Project p;
        const auto& folders = p.model.Folders();
        REQUIRE(folders.size() == 6);
        CHECK(folders[0].path.empty());
        CHECK(folders[0].name == "assets");

        std::vector<std::string> top;
        for (const uint32_t child : folders[0].children) top.push_back(folders[child].name);
        CHECK(top == std::vector<std::string>{"empty", "meshes", "scenes", "textures"});

        const int32_t props = p.model.FindFolder("meshes/props");
        REQUIRE(props > 0);
        CHECK(folders[static_cast<size_t>(props)].parent == p.model.FindFolder("meshes"));
        CHECK(p.model.FindFolder("MESHES/Props") == props); // case-insensitive, like Windows
        CHECK(p.model.FindFolder("nope") == -1);
    }

    TEST_CASE("A folder only known through an asset path still appears") {
        AssetDatabase db;
        AddAsset(db, 1, AssetType::Mesh, "a/b/c/deep.obj");
        ContentBrowserModel model;
        model.Rebuild(db, {}); // the listing missed it (a race with the watcher)
        CHECK(model.FindFolder("a") > 0);
        CHECK(model.FindFolder("a/b") > 0);
        CHECK(model.FindFolder("a/b/c") > 0);
    }

    TEST_CASE("The root shows its folders, sorted, and no files from below") {
        Project p;
        CHECK(p.Names() == std::vector<std::string>{"empty", "meshes", "scenes", "textures"});
        for (const BrowserItem& item : p.model.Items()) CHECK(item.kind == BrowserItemKind::Folder);
    }

    TEST_CASE("A folder shows folders first, then files by name, case-insensitive") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("meshes"));
        CHECK(p.Names() == std::vector<std::string>{"props", "barrel", "crate"});

        const BrowserItem& crate = p.model.Items()[2];
        CHECK(crate.kind == BrowserItemKind::Mesh);
        CHECK(crate.path == "meshes/crate.obj");
        CHECK(crate.fileName == "crate.obj");
        CHECK(crate.id == MakeId(1));
    }

    TEST_CASE("Scenes are tiles with no asset ID") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("scenes"));
        REQUIRE(p.model.Items().size() == 2);
        CHECK(p.model.Items()[0].name == "arena");
        CHECK(p.model.Items()[0].kind == BrowserItemKind::Scene);
        CHECK_FALSE(p.model.Items()[0].id.IsValid());
    }

    TEST_CASE("Navigation: unknown folders are refused, GoUp lands on the folder it left") {
        Project p;
        CHECK_FALSE(p.model.SetCurrentFolder("missing"));
        CHECK(p.model.CurrentFolder().empty());

        REQUIRE(p.model.SetCurrentFolder("Meshes/PROPS"));
        CHECK(p.model.CurrentFolder() == "meshes/props"); // the stored spelling

        CHECK(p.model.GoUp());
        CHECK(p.model.CurrentFolder() == "meshes");
        REQUIRE(p.model.SelectedCount() == 1);
        CHECK(p.model.SelectedPaths()[0] == "meshes/props");

        CHECK(p.model.GoUp());
        CHECK_FALSE(p.model.GoUp()); // at the root
    }

    TEST_CASE("The breadcrumb runs from the root to the current folder") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("meshes/props"));
        const auto crumbs = p.model.Breadcrumb();
        REQUIRE(crumbs.size() == 3);
        CHECK(crumbs[0].name == "assets");
        CHECK(crumbs[0].path.empty());
        CHECK(crumbs[1].name == "meshes");
        CHECK(crumbs[2].name == "props");
        CHECK(crumbs[2].path == "meshes/props");
    }

    TEST_CASE("Search covers the current folder and below, case-insensitive") {
        Project p;
        p.model.SetSearch("CRATE");
        REQUIRE(p.model.Items().size() == 2); // the mesh and the texture
        CHECK(p.model.Items()[0].kind == BrowserItemKind::Mesh);
        CHECK(p.model.Items()[1].kind == BrowserItemKind::Texture);

        p.model.SetSearch("lamp");
        REQUIRE(p.model.Items().size() == 1);
        CHECK(p.model.Items()[0].path == "meshes/props/Lamp.obj");

        REQUIRE(p.model.SetCurrentFolder("textures")); // entering clears the search
        CHECK(p.model.Search().empty());
        p.model.SetSearch("lamp");
        CHECK(p.model.Items().empty()); // not under textures/

        p.model.SetSearch("");
        CHECK(p.model.Items().size() == 2);
    }

    TEST_CASE("Search also matches folders, but never the current folder itself") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("meshes"));
        p.model.SetSearch("mesh");
        CHECK(p.model.Items().empty());
        p.model.SetSearch("prop");
        REQUIRE(p.model.Items().size() == 1);
        CHECK(p.model.Items()[0].kind == BrowserItemKind::Folder);
    }

    TEST_CASE("Click selects one, Ctrl toggles, Shift selects a range") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("meshes")); // props, barrel, crate

        p.model.Click(1);
        CHECK(p.model.SelectedPaths() == std::vector<std::string>{"meshes/barrel.obj"});

        p.model.Click(2, {true, false}); // Ctrl adds
        CHECK(p.model.SelectedCount() == 2);
        p.model.Click(1, {true, false}); // Ctrl removes
        CHECK(p.model.SelectedPaths() == std::vector<std::string>{"meshes/crate.obj"});

        // Ctrl+click moves the anchor too (Explorer does the same), so set it
        // on crate with a plain click before the range
        p.model.Click(2);
        p.model.Click(0, {false, true}); // Shift: crate (anchor) back to props
        CHECK(p.model.SelectedPaths() ==
              std::vector<std::string>{"meshes/props", "meshes/barrel.obj", "meshes/crate.obj"});

        p.model.Click(1, {false, true}); // Shift again from the same anchor: shrinks
        CHECK(p.model.SelectedPaths() == std::vector<std::string>{"meshes/barrel.obj", "meshes/crate.obj"});

        p.model.Click(99); // empty space
        CHECK(p.model.SelectedCount() == 0);
    }

    TEST_CASE("Shift without an anchor acts as a plain click, Ctrl+Shift adds the range") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("meshes"));
        p.model.Click(2, {false, true});
        CHECK(p.model.SelectedPaths() == std::vector<std::string>{"meshes/crate.obj"});

        p.model.Click(0);
        p.model.Click(2, {true, false});            // props + crate, anchor = crate
        p.model.Click(1, {true, true});             // add barrel..crate
        CHECK(p.model.SelectedCount() == 3);
    }

    TEST_CASE("SelectAll and the selection order follow the grid") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("meshes"));
        p.model.Click(2);
        p.model.Click(0, {true, false});
        CHECK(p.model.SelectedPaths() == std::vector<std::string>{"meshes/props", "meshes/crate.obj"});
        p.model.SelectAll();
        CHECK(p.model.SelectedCount() == 3);
        CHECK(p.model.IsSelected(1));
        CHECK_FALSE(p.model.IsSelected(7));
    }

    TEST_CASE("Rebuild keeps the selection and folder that survive, drops the rest") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("meshes/props"));
        p.model.Click(0);

        // The props folder is deleted: back to meshes, selection gone
        AssetRemovedEvent removed;
        removed.id = MakeId(3);
        p.db.Apply(removed);
        p.listing.folders = {"meshes", "textures", "scenes", "empty"};
        p.model.Rebuild(p.db, p.listing);
        CHECK(p.model.CurrentFolder() == "meshes");
        CHECK(p.model.SelectedCount() == 0);

        // A rename elsewhere keeps the selected tile selected
        p.model.Click(1); // crate (props is gone: barrel, crate)
        REQUIRE(p.model.SelectedPaths() == std::vector<std::string>{"meshes/crate.obj"});
        AssetMovedEvent moved;
        moved.id = MakeId(2);
        std::snprintf(moved.newSourcePath, sizeof(moved.newSourcePath), "%s", "meshes/zebra.obj");
        p.db.Apply(moved);
        p.model.Rebuild(p.db, p.listing);
        CHECK(p.model.SelectedPaths() == std::vector<std::string>{"meshes/crate.obj"});
        CHECK(p.Names() == std::vector<std::string>{"crate", "zebra"});
    }

    TEST_CASE("AssetsUnder and ScenesUnder collect files and whole folders, each once") {
        Project p;
        const auto assets = p.model.AssetsUnder({"meshes", "meshes/crate.obj", "textures/wood.png"});
        CHECK(assets.size() == 4); // crate, barrel, Lamp, wood
        CHECK(p.model.AssetsUnder({"mesh"}).empty()); // a prefix, not a folder
        CHECK(p.model.AssetsUnder({""}).size() == 5);

        CHECK(p.model.ScenesUnder({"scenes"}).size() == 2);
        CHECK(p.model.ScenesUnder({"scenes/arena.noxscene"}).size() == 1);
        CHECK(p.model.ScenesUnder({"meshes"}).empty());
    }

    TEST_CASE("ListSourceTree finds folders and scenes, nothing else") {
        const fs::path root = "browser_listing";
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root / "scenes" / "levels", error);
        fs::create_directories(root / "empty", error);
        auto touch = [](const fs::path& path) {
            std::ofstream file(path, std::ios::binary);
            REQUIRE(file.good());
        };
        touch(root / "scenes" / "levels" / "one.noxscene");
        touch(root / "crate.obj");
        touch(root / "crate.obj.meta");

        SourceTreeListing listing = ListSourceTree(root.string());
        std::sort(listing.folders.begin(), listing.folders.end());
        CHECK(listing.folders == std::vector<std::string>{"empty", "scenes", "scenes/levels"});
        CHECK(listing.scenes == std::vector<std::string>{"scenes/levels/one.noxscene"});

        CHECK(ListSourceTree("does_not_exist").folders.empty());
        fs::remove_all(root, error);
    }

    TEST_CASE("UniquePath picks the first free name, case-insensitively") {
        Project p;
        CHECK(p.model.UniquePath("", "New Folder", "") == "New Folder");
        CHECK(p.model.UniquePath("", "Meshes", "") == "Meshes (1)"); // "meshes" exists
        CHECK(p.model.UniquePath("scenes", "Arena", ".noxscene") == "scenes/Arena (1).noxscene");
        CHECK(p.model.UniquePath("scenes", "New Scene", ".noxscene") == "scenes/New Scene.noxscene");

        // Materials share the rule (Phase 19: New > Material)
        AddAsset(p.db, 30, AssetType::Material, "materials/New Material.noxmat");
        p.listing.folders.push_back("materials");
        p.model.Rebuild(p.db, p.listing);
        CHECK(p.model.UniquePath("materials", "New Material", ".noxmat") == "materials/New Material (1).noxmat");
        CHECK(p.model.UniquePath("materials", "new material", ".noxmat") == "materials/new material (1).noxmat");
        CHECK(p.model.UniquePath("", "New Material", ".noxmat") == "New Material.noxmat");
    }

    TEST_CASE("Renaming a material tile keeps .noxmat and refuses a taken name") {
        Project p;
        AddAsset(p.db, 30, AssetType::Material, "materials/stone.noxmat");
        AddAsset(p.db, 31, AssetType::Material, "materials/brick.noxmat");
        p.listing.folders.push_back("materials");
        p.model.Rebuild(p.db, p.listing);
        REQUIRE(p.model.SetCurrentFolder("materials"));
        REQUIRE(p.model.Items().size() == 2);

        const BrowserItem stone = p.model.Items()[1]; // brick, stone
        REQUIRE(stone.kind == BrowserItemKind::Material);
        REQUIRE(stone.name == "stone");
        std::string target, error;
        CHECK(p.model.RenameTarget(stone, "granite", &target, &error));
        CHECK(target == "materials/granite.noxmat");
        CHECK_FALSE(p.model.RenameTarget(stone, "Brick", &target, &error)); // case-insensitive clash
        CHECK(p.model.RenameTarget(stone, "STONE", &target, &error));       // case-only rename
        CHECK(target == "materials/STONE.noxmat");
    }

    TEST_CASE("RenameTarget keeps the extension and refuses bad or taken names") {
        Project p;
        REQUIRE(p.model.SetCurrentFolder("meshes"));
        const BrowserItem crate = p.model.Items()[2];  // meshes/crate.obj
        const BrowserItem props = p.model.Items()[0];  // meshes/props
        std::string target, error;

        CHECK(p.model.RenameTarget(crate, "  box ", &target, &error));
        CHECK(target == "meshes/box.obj");
        CHECK(p.model.RenameTarget(crate, "Crate", &target, &error)); // case-only
        CHECK(target == "meshes/Crate.obj");
        CHECK(p.model.RenameTarget(crate, "crate", &target, &error)); // unchanged
        CHECK(target == crate.path);
        CHECK(p.model.RenameTarget(props, "furniture", &target, &error));
        CHECK(target == "meshes/furniture");

        CHECK_FALSE(p.model.RenameTarget(crate, "barrel", &target, &error)); // taken
        CHECK_FALSE(p.model.RenameTarget(crate, "BARREL", &target, &error)); // taken, other case
        CHECK_FALSE(p.model.RenameTarget(crate, "", &target, &error));
        CHECK_FALSE(p.model.RenameTarget(crate, "   ", &target, &error));
        CHECK_FALSE(p.model.RenameTarget(crate, "a/b", &target, &error));
        CHECK_FALSE(p.model.RenameTarget(crate, "what?", &target, &error));
        CHECK_FALSE(p.model.RenameTarget(crate, "dots.", &target, &error));
        CHECK_FALSE(p.model.RenameTarget(props, "..", &target, &error));
        CHECK_FALSE(error.empty());

        // A texture with the same stem in another folder doesn't clash
        CHECK(p.model.RenameTarget(crate, "wood", &target, &error));
    }
}

TEST_SUITE("Content Browser paths") {

    TEST_CASE("RelativeToRoot accepts paths inside the root, case-insensitively") {
        std::string relative;
        CHECK(RelativeToRoot("game/assets/scenes/default.noxscene", "game/assets", &relative));
        CHECK(relative == "scenes/default.noxscene");
        CHECK(RelativeToRoot("game/assets/./scenes/../a.noxscene", "game/assets/", &relative));
        CHECK(relative == "a.noxscene");
        CHECK(RelativeToRoot(fs::absolute("Game/Assets/x.noxscene").string(), "game/assets", &relative));
        CHECK(relative == "x.noxscene");

        CHECK_FALSE(RelativeToRoot("game/assets", "game/assets", &relative));
        CHECK_FALSE(RelativeToRoot("game/assetsX/a.noxscene", "game/assets", &relative));
        CHECK_FALSE(RelativeToRoot("other/a.noxscene", "game/assets", &relative));
    }

    TEST_CASE("RemapMovedPath follows a moved file or a moved folder") {
        std::string result;
        CHECK(RemapMovedPath("scenes/a.noxscene", "scenes/a.noxscene", "scenes/b.noxscene", &result));
        CHECK(result == "scenes/b.noxscene");
        CHECK(RemapMovedPath("scenes/levels/a.noxscene", "scenes", "maps", &result));
        CHECK(result == "maps/levels/a.noxscene");
        CHECK(RemapMovedPath("Scenes/a.noxscene", "scenes", "maps", &result));
        CHECK(result == "maps/a.noxscene");

        CHECK_FALSE(RemapMovedPath("scenes2/a.noxscene", "scenes", "maps", &result));
        CHECK_FALSE(RemapMovedPath("scenes/a.noxscene", "scenes/b.noxscene", "x.noxscene", &result));
        CHECK_FALSE(RemapMovedPath("scenes/a.noxscene", "", "x", &result));
    }
}

TEST_SUITE("CountEntityReferences") {

    TEST_CASE("Counts entities through meshes, materials and game AssetID fields, once per entity") {
        TestFiles::ScratchDir cooked("count_references");
        SceneManager          scene;
        ComponentRegistry     registry;
        MaterialRegistry      materials;
        materials.Init(cooked.root.c_str());
        scene.Init();
        scene.RegisterComponents(registry);
        ValidationError      error;
        const ComponentInfo* decal = BuildComponentInfo<Decal>(error);
        REQUIRE(decal != nullptr);
        REQUIRE(registry.Register(decal, ComponentOwner::Game) == RegisterResult::Ok);
        scene.SetComponentRegistry(&registry);

        const AssetID crate  = MakeId(1);
        const AssetID wood   = MakeId(4);
        const AssetID other  = MakeId(9);
        const AssetID planks = MakeId(20); // a material using the wood texture
        REQUIRE(TestFiles::WriteCookedMaterial(cooked.root, planks, wood));
        REQUIRE(materials.Load(planks));

        const EntityID a = scene.CreateEntity("A"); // mesh crate
        scene.SetMesh(a, crate);

        const EntityID b = scene.CreateEntity("B"); // mesh crate + material with wood
        scene.SetMesh(b, crate);
        scene.SetMaterial(b, planks);

        const EntityID c = scene.CreateEntity("C"); // decal: wood in BOTH fields → counts once
        auto* d = static_cast<Decal*>(scene.AddComponent(c, *decal));
        REQUIRE(d != nullptr);
        d->texture = wood;
        d->overlay = wood;

        scene.CreateEntity("Empty");

        const auto counts = CountEntityReferences(&scene, &materials, {crate, wood, other, planks});
        CHECK(counts == std::vector<uint32_t>{2, 2, 0, 1}); // the material asset itself counts too

        // Without a material registry, textures through materials aren't seen
        CHECK(CountEntityReferences(&scene, nullptr, {wood}) == std::vector<uint32_t>{1});
        CHECK(CountEntityReferences(nullptr, &materials, {crate}) == std::vector<uint32_t>{0});
    }

    TEST_CASE("Counts a texture in any of a material's five slots, once per entity") {
        TestFiles::ScratchDir cooked("count_references_slots");
        SceneManager          scene;
        ComponentRegistry     registry;
        MaterialRegistry      materials;
        materials.Init(cooked.root.c_str());
        scene.Init();
        scene.RegisterComponents(registry);
        scene.SetComponentRegistry(&registry);

        // One texture and one material per slot, the texture only in that slot
        for (uint32_t s = 0; s < MaterialFields::kTextureSlotCount; ++s) {
            CAPTURE(MaterialFields::kTextureSlots[s].label);
            const AssetID texture  = MakeId(100 + s);
            const AssetID material = MakeId(200 + s);
            MaterialData  data;
            MaterialFields::Texture(data, s) = texture;
            REQUIRE(TestFiles::WriteCookedMaterial(cooked.root, material, data));
            REQUIRE(materials.Load(material));

            const EntityID e = scene.CreateEntity("Slot");
            scene.SetMaterial(e, material);
            CHECK(CountEntityReferences(&scene, &materials, {texture}) == std::vector<uint32_t>{1});
        }

        // An ORM texture in both Metallic / Roughness and Occlusion: one entity, one reference
        const AssetID orm    = MakeId(300);
        const AssetID packed = MakeId(301);
        MaterialData  data;
        data.metallicRoughnessTexture = orm;
        data.occlusionTexture         = orm;
        REQUIRE(TestFiles::WriteCookedMaterial(cooked.root, packed, data));
        REQUIRE(materials.Load(packed));
        scene.SetMaterial(scene.CreateEntity("ORM"), packed);
        CHECK(CountEntityReferences(&scene, &materials, {orm}) == std::vector<uint32_t>{1});

        materials.Shutdown();
    }
}