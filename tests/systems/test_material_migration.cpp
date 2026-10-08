#include <doctest/doctest.h>
#include "material_migration.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"
#include "reflection.hpp"
#include "component_registry.hpp"

#include <cctype>
#include <cstring>
#include <string>
#include <vector>

// ── Material migration (Phase 19, Step 4) ──────────────────────────────────
// Planning is pure (a fixed UUID sequence, an isTaken callback); applying
// runs against a real scene loaded from a v2 file, so the references are the
// serializer's own.

namespace material_migration_test {

    // A deterministic UUID source: 1, 2, 3, ...
    struct Ids {
        uint64_t next = 1;
        AssetID  operator()() { return AssetID{0x4D49470000000000ull + next, next++}; }
    };

    AssetID Id(const uint64_t n) { return AssetID{0x4D49470000000000ull + n, n}; }

    const AssetID k_checkerTex = {0x5db91123181f43baull, 0xb75a792fa740a1b3ull};

    SceneSerializer::LegacyMaterials Table(std::initializer_list<SceneSerializer::LegacyMaterials::Material> entries) {
        SceneSerializer::LegacyMaterials legacy;
        legacy.materials = entries;
        return legacy;
    }

    bool NeverTaken(const std::string&) { return false; }

    // A game component with a material field, described by hand
    struct Paint {
        AssetID  material = INVALID_ASSET;
        uint32_t tint     = 0xFFFFFFFF;
    };
    constexpr const char* NoxComponentName(const Paint*) { return "test.MigrationPaint"; }
    inline void NoxDescribeFields(const Paint*, ComponentFieldList<Paint>& f) {
        f.Add("material", &Paint::material);
        f.Add("tint", &Paint::tint);
    }
    NOX_META(Paint) {
        r.Meta(&Paint::material).Asset(AssetType::Material);
        r.Meta(&Paint::tint).Color();
    }

} // namespace material_migration_test

using namespace material_migration_test;

TEST_SUITE("MaterialMigration - plan") {

    TEST_CASE("Every distinct entry becomes a new asset named after the old material") {
        const auto legacy = Table({{"checker", k_checkerTex, 0xFFFFFFFF}, {"red", INVALID_ASSET, 0xFF0000FF}});
        Ids        ids;
        const auto plan = PlanMaterialMigration(legacy, {}, "materials", &NeverTaken, std::ref(ids));

        REQUIRE(plan.create.size() == 2);
        CHECK(plan.create[0].path == "materials/checker.noxmat");
        CHECK(plan.create[0].data.texture == k_checkerTex);
        CHECK(plan.create[1].path == "materials/red.noxmat");
        CHECK(plan.create[1].data.tint == 0xFF0000FFu);
        CHECK(plan.assetForEntry == std::vector<AssetID>{Id(1), Id(2)});
        CHECK(plan.reused == 0);
    }

    TEST_CASE("Entries with the same texture and tint become one asset, whatever their names") {
        const auto legacy = Table({{"stone", INVALID_ASSET, 0xFF808080},
                                   {"Stone copy", INVALID_ASSET, 0xFF808080},
                                   {"other", INVALID_ASSET, 0xFF000000}});
        Ids        ids;
        const auto plan = PlanMaterialMigration(legacy, {}, "materials", &NeverTaken, std::ref(ids));

        CHECK(plan.create.size() == 2);
        CHECK(plan.assetForEntry == std::vector<AssetID>{Id(1), Id(1), Id(2)});
    }

    TEST_CASE("An identical existing material asset is reused instead of creating a copy") {
        const auto legacy = Table({{"checker", k_checkerTex, 0xFFFFFFFF}, {"new", INVALID_ASSET, 0xFF00FF00}});
        MaterialSource checkerData;
        checkerData.texture = k_checkerTex;
        const std::vector<ExistingMaterial> existing = {{Id(99), "materials/Checker.noxmat", checkerData}};
        Ids        ids;
        const auto plan = PlanMaterialMigration(legacy, existing, "materials", &NeverTaken, std::ref(ids));

        CHECK(plan.reused == 1);
        REQUIRE(plan.create.size() == 1);
        CHECK(plan.create[0].path == "materials/new.noxmat");
        CHECK(plan.assetForEntry == std::vector<AssetID>{Id(99), Id(1)});
    }

    TEST_CASE("Names avoid existing files and each other, case-insensitively") {
        // "Grid.noxmat" is taken on disk; two different materials are both
        // called "grid". isTaken is case-insensitive, like the file system.
        const auto legacy = Table({{"Grid", INVALID_ASSET, 0xFF111111}, {"grid", INVALID_ASSET, 0xFF222222}});
        const auto takenOnDisk = [](std::string path) {
            for (char& c : path) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return path == "materials/grid.noxmat";
        };
        Ids        ids;
        const auto plan = PlanMaterialMigration(legacy, {}, "materials", takenOnDisk, std::ref(ids));

        REQUIRE(plan.create.size() == 2);
        CHECK(plan.create[0].path == "materials/Grid (1).noxmat");
        CHECK(plan.create[1].path == "materials/grid (2).noxmat"); // "grid (1)" is the first one's, any case
    }

    TEST_CASE("MaterialFileStem makes any old name a usable file name") {
        CHECK(MaterialFileStem("checker") == "checker");
        CHECK(MaterialFileStem("a/b:c*?") == "a_b_c__");
        CHECK(MaterialFileStem("  spaced.  ") == "spaced");
        CHECK(MaterialFileStem("") == "Material");
        CHECK(MaterialFileStem(" .. ") == "Material");
    }

    TEST_CASE("An empty table plans nothing") {
        const auto plan = PlanMaterialMigration({}, {}, "materials", &NeverTaken);
        CHECK(plan.create.empty());
        CHECK(plan.assetForEntry.empty());
    }
}

TEST_SUITE("MaterialMigration - apply") {

    TEST_CASE("Every reference of a loaded v2 scene gets its asset, tints untouched") {
        SceneManager      scene;
        ComponentRegistry registry;
        scene.Init();
        scene.RegisterComponents(registry);
        ValidationError      error;
        const ComponentInfo* paint = BuildComponentInfo<Paint>(error);
        REQUIRE(paint != nullptr);
        REQUIRE(registry.Register(paint, ComponentOwner::Game) == RegisterResult::Ok);
        scene.SetComponentRegistry(&registry);

        const std::string v2 = R"({
          "format": "noxscene", "version": 2,
          "materials": [ { "name": "stone", "tint": "FF808080" }, { "name": "stone 2", "tint": "FF808080" },
                         { "name": "red", "tint": "FF0000FF" } ],
          "entities": [
            { "name": "A", "parent": -1, "order": 0, "components": {
                "nox.Transform": {}, "nox.Material": { "handle": 0, "tintOverride": "80FFFFFF" } } },
            { "name": "B", "parent": -1, "order": 1, "components": {
                "nox.Transform": {}, "nox.Material": { "handle": 1 },
                "test.MigrationPaint": { "material": 2, "tint": "FF00FF00" } } } ] })";
        SceneSerializer::LegacyMaterials legacy;
        REQUIRE(SceneSerializer::LoadFromString(v2.data(), v2.size(), &scene, &legacy).ok);
        REQUIRE(legacy.references.size() == 3);

        Ids        ids;
        const auto plan = PlanMaterialMigration(legacy, {}, "materials", &NeverTaken, std::ref(ids));
        CHECK(plan.create.size() == 2); // the two stones are one material
        CHECK(ApplyMaterialMigration(&scene, legacy, plan) == 3);

        const EntityID a = scene.FindEntityByName("A");
        const EntityID b = scene.FindEntityByName("B");
        AssetID        material;
        uint32_t       tint = 0;
        scene.GetMaterial(a, &material, &tint);
        CHECK(material == Id(1));
        CHECK(tint == 0x80FFFFFFu);
        scene.GetMaterial(b, &material, nullptr);
        CHECK(material == Id(1)); // "stone 2" → the same asset
        const auto* bPaint = static_cast<const Paint*>(scene.GetComponentData(b, paint->id, paint->size));
        REQUIRE(bPaint != nullptr);
        CHECK(bPaint->material == Id(2));
        CHECK(bPaint->tint == 0xFF00FF00u);

        // ...and the scene now saves in the current format (v4 since Phase 20) with those UUIDs
        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &scene).ok);
        CHECK(text.find(R"("version": 4)") != std::string::npos);
        char uuid[AssetID::kStringSize];
        Id(2).ToString(uuid, sizeof(uuid));
        CHECK(text.find(uuid) != std::string::npos);
    }

    TEST_CASE("References whose entity or component is gone are skipped") {
        SceneManager scene;
        scene.Init();
        const std::string v2 = R"({ "format": "noxscene", "version": 2,
          "materials": [ { "name": "m" } ],
          "entities": [ { "name": "A", "parent": -1, "components": {
              "nox.Transform": {}, "nox.Material": { "handle": 0 } } } ] })";
        SceneSerializer::LegacyMaterials legacy;
        REQUIRE(SceneSerializer::LoadFromString(v2.data(), v2.size(), &scene, &legacy).ok);

        Ids        ids;
        const auto plan = PlanMaterialMigration(legacy, {}, "materials", &NeverTaken, std::ref(ids));

        auto broken = legacy;
        broken.references.push_back({999u, "nox.Material", legacy.references[0].fieldOffset, 0}); // no entity
        broken.references.push_back({legacy.references[0].entity, "nox.Material", 999, 0});        // no field
        broken.references.push_back({legacy.references[0].entity, "nox.Mesh", 0, 0});              // not on it
        CHECK(ApplyMaterialMigration(&scene, broken, plan) == 1); // only the real one
        CHECK(ApplyMaterialMigration(nullptr, broken, plan) == 0);
    }
}