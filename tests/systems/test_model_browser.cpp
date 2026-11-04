#include <doctest/doctest.h>
#include "asset_database.hpp"
#include "asset_drag_drop.hpp"
#include "content_browser_model.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// ── Models in the Content Browser (glTF import, step 6a) ───────────────────
// E1: a model is one tile, its sub-assets follow it when it is expanded and
// are found by a search. E2: dragging a model places its meshes. E3:
// sub-assets can't be renamed. E6: sub-asset names and labels.

namespace {
    AssetID Id(const uint32_t n) {
        char text[40];
        std::snprintf(text, sizeof(text), "00000000-0000-4000-8000-%012u", n);
        AssetID id;
        REQUIRE(AssetID::FromString(text, &id));
        return id;
    }

    void Add(AssetDatabase& db, const uint32_t n, const AssetType type, const char* path) {
        AssetAddedEvent event;
        event.id   = Id(n);
        event.type = type;
        std::snprintf(event.sourcePath, sizeof(event.sourcePath), "%s", path);
        db.Apply(event);
    }

    // props/ holds crate.glb (two meshes, a material, a texture), lamp.glb
    // (one mesh) and barrel.obj
    struct Project {
        AssetDatabase       db;
        SourceTreeListing   listing;
        ContentBrowserModel model;

        Project() {
            Add(db, 1, AssetType::Model, "props/crate.glb");
            Add(db, 2, AssetType::Mesh, "props/crate.glb|mesh:Lid");
            Add(db, 3, AssetType::Mesh, "props/crate.glb|mesh:Body");
            Add(db, 4, AssetType::Material, "props/crate.glb|material:Wood");
            Add(db, 5, AssetType::Texture, "props/crate.glb|texture#0");
            Add(db, 6, AssetType::Model, "props/lamp.glb");
            Add(db, 7, AssetType::Mesh, "props/lamp.glb|mesh#0");
            Add(db, 8, AssetType::Mesh, "props/barrel.obj");
            listing.folders = {"props"};
            model.Rebuild(db, listing);
            REQUIRE(model.SetCurrentFolder("props"));
        }

        std::vector<std::string> Names() const {
            std::vector<std::string> names;
            for (const BrowserItem& item : model.Items()) names.push_back(item.name);
            return names;
        }
    };

    std::vector<std::string> NamesOf(const std::vector<const BrowserItem*>& items) {
        std::vector<std::string> names;
        for (const BrowserItem* item : items) names.push_back(item->name);
        return names;
    }
}

TEST_SUITE("Content Browser - models") {

    TEST_CASE("A model is one tile and its sub-assets aren't tiles until it is expanded") {
        Project p;
        CHECK(p.Names() == std::vector<std::string>{"barrel", "crate", "lamp"});

        const BrowserItem& crate = p.model.Items()[static_cast<size_t>(p.model.FindItem("props/crate.glb"))];
        CHECK(crate.kind == BrowserItemKind::Model);
        CHECK(crate.id == Id(1));
        CHECK(crate.meshes == 2);
        CHECK_FALSE(crate.IsSubAsset());
        CHECK(p.model.Items()[static_cast<size_t>(p.model.FindItem("props/lamp.glb"))].meshes == 1);
    }

    TEST_CASE("Expanding puts the sub-assets right after the model: meshes, materials, textures") {
        Project p;
        CHECK_FALSE(p.model.SetExpanded("props/barrel.obj", true)); // not a model
        REQUIRE(p.model.SetExpanded("props/crate.glb", true));
        CHECK(p.model.IsExpanded("props/crate.glb"));
        CHECK(p.Names() == std::vector<std::string>{"barrel", "crate", "Body", "Lid", "Wood", "texture 0", "lamp"});

        const BrowserItem& lid = p.model.Items()[static_cast<size_t>(p.model.FindItem("props/crate.glb|mesh:Lid"))];
        CHECK(lid.IsSubAsset());
        CHECK(lid.model == "props/crate.glb");
        CHECK(lid.kind == BrowserItemKind::Mesh);
        CHECK(lid.id == Id(2));

        // Expanded models stay expanded over a rebuild; collapsing drops a
        // selected sub-asset from the selection
        p.model.Rebuild(p.db, p.listing);
        CHECK(p.model.IsExpanded("props/crate.glb"));
        p.model.Select("props/crate.glb|mesh:Lid");
        CHECK(p.model.SelectionHasSubAssets());
        REQUIRE(p.model.ToggleExpanded("props/crate.glb"));
        CHECK_FALSE(p.model.IsExpanded("props/crate.glb"));
        CHECK(p.model.SelectedCount() == 0);
        CHECK(p.Names() == std::vector<std::string>{"barrel", "crate", "lamp"});
    }

    TEST_CASE("A search finds sub-assets, expanded or not") {
        Project p;
        p.model.SetCurrentFolder("");
        p.model.SetSearch("li");
        CHECK(p.Names() == std::vector<std::string>{"Lid"});
        p.model.SetSearch("crate");
        CHECK(p.Names() == std::vector<std::string>{"crate"});
    }

    TEST_CASE("A model's meshes are what dragging it places") {
        Project p;
        CHECK(NamesOf(p.model.MeshesOf("props/crate.glb")) == std::vector<std::string>{"Body", "Lid"});
        CHECK(NamesOf(p.model.MeshesOf("props/lamp.glb")) == std::vector<std::string>{"mesh 0"});
        CHECK(p.model.MeshesOf("props/barrel.obj").empty());
    }

    TEST_CASE("A sub-asset can't be renamed, and deleting a model includes its sub-assets") {
        Project p;
        REQUIRE(p.model.SetExpanded("props/crate.glb", true));
        const BrowserItem lid = p.model.Items()[static_cast<size_t>(p.model.FindItem("props/crate.glb|mesh:Lid"))];
        std::string target, error;
        CHECK_FALSE(p.model.RenameTarget(lid, "Top", &target, &error));
        CHECK(error.find("crate.glb") != std::string::npos);

        const BrowserItem crate = p.model.Items()[static_cast<size_t>(p.model.FindItem("props/crate.glb"))];
        CHECK(p.model.RenameTarget(crate, "box", &target, &error));
        CHECK(target == "props/box.glb");

        CHECK(p.model.AssetsUnder({"props/crate.glb"}).size() == 5); // the model and its four sub-assets
        CHECK(p.model.AssetsUnder({"props/crate"}).empty());         // a prefix isn't a parent
        CHECK(p.model.AssetsUnder({"props"}).size() == 8);
    }

    TEST_CASE("A sub-asset whose key has a '/' stays in its model's folder") {
        Project p;
        Add(p.db, 9, AssetType::Mesh, "props/crate.glb|mesh:Door/Handle");
        p.model.Rebuild(p.db, p.listing);
        CHECK(p.model.FindFolder("props/crate.glb|mesh:Door") < 0);
        REQUIRE(p.model.SetExpanded("props/crate.glb", true));
        CHECK(p.model.FindItem("props/crate.glb|mesh:Door/Handle") >= 0);
    }
}

TEST_SUITE("Content Browser - sub-asset names") {

    TEST_CASE("The name after the model's: the label if there is one, else the key without its kind") {
        AssetRecord record{Id(1), AssetType::Texture, "props/crate.glb|texture#3", ""};
        CHECK(AssetDatabase::SubAssetName(record) == "texture 3");
        CHECK(AssetDatabase::DisplayName(record) == "crate / texture 3");

        record.label = "Wood \xC2\xB7 normal";
        CHECK(AssetDatabase::SubAssetName(record) == "Wood \xC2\xB7 normal");
        CHECK(AssetDatabase::DisplayName(record) == "crate / Wood \xC2\xB7 normal");

        const AssetRecord material{Id(2), AssetType::Material, "props/crate.glb|material:Wood", ""};
        CHECK(AssetDatabase::DisplayName(material) == "crate / Wood");
        const AssetRecord file{Id(3), AssetType::Mesh, "props/barrel.obj", ""};
        CHECK(AssetDatabase::SubAssetName(file).empty());
        CHECK(AssetDatabase::DisplayName(file) == "barrel");
    }
}

TEST_SUITE("Asset drag and drop - models") {

    TEST_CASE("A model with several meshes is the model followed by its meshes, all or nothing") {
        AssetDragPayload payload;
        CHECK_FALSE(AssetDragDrop::AddModel(payload, Id(1), "crate", {}, {})); // no meshes
        REQUIRE(AssetDragDrop::AddModel(payload, Id(1), "crate", {Id(2), Id(3)}, {"Lid", "Body"}));
        REQUIRE(payload.count == 3);
        CHECK(payload.items[0].kind == DraggedKind::Model);
        CHECK(payload.items[1].kind == DraggedKind::ModelMesh);
        CHECK(std::strcmp(payload.items[2].name, "Body") == 0);

        AssetDragPayload full;
        for (uint32_t i = 0; i < kMaxDraggedAssets - 2; ++i) AssetDragDrop::Add(full, DraggedKind::Mesh, Id(10 + i), "m");
        CHECK_FALSE(AssetDragDrop::AddModel(full, Id(1), "crate", {Id(2), Id(3)}, {"a", "b"})); // 2 + 1 don't fit
        CHECK(full.count == kMaxDraggedAssets - 2);
    }

    TEST_CASE("The Scene view takes meshes and models with their meshes, nothing else") {
        AssetDragPayload mixed;
        AssetDragDrop::Add(mixed, DraggedKind::Mesh, Id(8), "barrel");
        AssetDragDrop::AddModel(mixed, Id(1), "crate", {Id(2), Id(3)}, {"Lid", "Body"});
        AssetDragDrop::Add(mixed, DraggedKind::Mesh, Id(7), "lamp");
        CHECK(AssetDragDrop::AcceptsSceneView(mixed));
        CHECK(AssetDragDrop::TopLevelCount(mixed) == 3);

        AssetDragPayload empty; // a model with no meshes
        AssetDragDrop::Add(empty, DraggedKind::Model, Id(1), "crate");
        CHECK_FALSE(AssetDragDrop::AcceptsSceneView(empty));

        AssetDragPayload orphan; // a model's mesh without its model
        AssetDragDrop::Add(orphan, DraggedKind::ModelMesh, Id(2), "Lid");
        CHECK_FALSE(AssetDragDrop::AcceptsSceneView(orphan));

        AssetDragPayload model;
        AssetDragDrop::AddModel(model, Id(1), "crate", {Id(2), Id(3)}, {"Lid", "Body"});
        AssetID out;
        CHECK_FALSE(AssetDragDrop::AcceptsField(model, AssetType::Mesh, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsEntity(model, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsEntityMaterial(model, &out));
    }
}