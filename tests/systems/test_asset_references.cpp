#include <doctest/doctest.h>
#include "asset_references.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

// -- Asset references (package only referenced assets) ------------------------
// CollectReferencedSources: which source files the scenes reach through
// materials and models, and which references point at nothing.

namespace fs = std::filesystem;

namespace {
    // UUIDs used below
    constexpr const char* kMesh       = "11111111-1111-4111-8111-111111111111";
    constexpr const char* kMaterial   = "22222222-2222-4222-8222-222222222222";
    constexpr const char* kTexture    = "33333333-3333-4333-8333-333333333333";
    constexpr const char* kUnusedTex  = "44444444-4444-4444-8444-444444444444";
    constexpr const char* kModel      = "55555555-5555-4555-8555-555555555555";
    constexpr const char* kModelMesh  = "66666666-6666-4666-8666-666666666666";
    constexpr const char* kRemapMat   = "77777777-7777-4777-8777-777777777777";
    constexpr const char* kRemapTex   = "88888888-8888-4888-8888-888888888888";
    constexpr const char* kEntityA    = "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
    constexpr const char* kEntityB    = "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
    constexpr const char* kNothing    = "dddddddd-dddd-4ddd-8ddd-dddddddddddd";

    AssetID Id(const char* text) {
        AssetID id;
        REQUIRE(AssetID::FromString(text, &id));
        return id;
    }

    // A fresh folder under %TEMP%, removed afterwards
    struct TempDir {
        fs::path root;
        TempDir() {
            root = fs::temp_directory_path() / ("nox_refs_" + std::to_string(reinterpret_cast<uintptr_t>(this)));
            fs::remove_all(root);
            fs::create_directories(root);
        }
        ~TempDir() {
            std::error_code error;
            fs::remove_all(root, error);
        }
        std::string Write(const std::string& relative, const std::string& text) const {
            const fs::path path = root / relative;
            fs::create_directories(path.parent_path());
            std::ofstream(path, std::ios::binary) << text;
            return path.generic_string();
        }
        std::string Path(const std::string& relative) const { return (root / relative).generic_string(); }
    };

    CookSource Source(const std::string& path, const char* id, const AssetType type) {
        CookSource source;
        source.path      = path;
        source.meta.id   = Id(id);
        source.meta.type = type;
        return source;
    }

    std::string Material(const char* baseColorTexture) {
        return std::string(R"({ "format": "noxmat", "version": 2, "baseColorTexture": ")") + baseColorTexture +
               "\" }\n";
    }

    // A scene with one entity "Wall" that has a mesh and a material
    std::string WallScene(const char* mesh, const char* material) {
        return std::string(R"({ "format": "noxscene", "version": 3, "entities": [ { "uuid": ")") + kEntityA +
               R"(", "name": "Wall", "components": { "nox.Mesh": { "mesh": ")" + mesh +
               R"(" }, "nox.Material": { "material": ")" + material + "\" } } } ] }";
    }

    bool Needs(const AssetReferenceResult& result, const std::vector<CookSource>& sources, const char* id) {
        return std::any_of(result.needed.begin(), result.needed.end(),
                           [&](const size_t i) { return sources[i].meta.id == Id(id); });
    }

    // The basic project: a mesh, a material with one texture, an unused texture
    struct Basic {
        TempDir                 dir;
        std::vector<CookSource> sources;
        Basic() {
            sources.push_back(Source(dir.Path("cube.obj"), kMesh, AssetType::Mesh));
            sources.push_back(Source(dir.Write("wall.noxmat", Material(kTexture)), kMaterial, AssetType::Material));
            sources.push_back(Source(dir.Path("wall.png"), kTexture, AssetType::Texture));
            sources.push_back(Source(dir.Path("unused.png"), kUnusedTex, AssetType::Texture));
        }
    };
}

TEST_SUITE("Package - asset references") {

    TEST_CASE("A scene reaches its mesh, its material and the material's texture - nothing else") {
        Basic p;
        const auto result = CollectReferencedSources(p.sources, {{"arena.noxscene", WallScene(kMesh, kMaterial)}},
                                                     p.dir.root.generic_string());
        CHECK(result.missing.empty());
        CHECK(result.needed.size() == 3);
        CHECK(Needs(result, p.sources, kMesh));
        CHECK(Needs(result, p.sources, kMaterial));
        CHECK(Needs(result, p.sources, kTexture));
        CHECK_FALSE(Needs(result, p.sources, kUnusedTex));

        // Why each one is in: the texture came in through the material
        REQUIRE(result.neededBy.size() == result.needed.size());
        for (size_t i = 0; i < result.needed.size(); ++i)
            if (p.sources[result.needed[i]].meta.id == Id(kTexture)) CHECK(result.neededBy[i] == "wall.noxmat");
    }

    TEST_CASE("No scenes: nothing is needed") {
        Basic p;
        const auto result = CollectReferencedSources(p.sources, {});
        CHECK(result.needed.empty());
        CHECK(result.missing.empty());
    }

    TEST_CASE("A material whose texture was deleted is reported, naming the material") {
        Basic p;
        p.sources.erase(p.sources.begin() + 2); // wall.png is gone
        const auto result = CollectReferencedSources(p.sources, {{"arena.noxscene", WallScene(kMesh, kMaterial)}},
                                                     p.dir.root.generic_string());
        REQUIRE(result.missing.size() == 1);
        CHECK(result.missing[0].find("wall.noxmat") != std::string::npos);
        CHECK(result.missing[0].find(kTexture) != std::string::npos);
        CHECK(Needs(result, p.sources, kMaterial)); // the material itself is still found
    }

    TEST_CASE("A scene reference to a deleted asset names the scene, the entity and the field") {
        Basic p;
        const auto result = CollectReferencedSources(p.sources, {{"arena.noxscene", WallScene(kNothing, kMaterial)}});
        REQUIRE(result.missing.size() == 1);
        const std::string& message = result.missing[0];
        CHECK(message.find("arena.noxscene") != std::string::npos);
        CHECK(message.find("'Wall'") != std::string::npos);
        CHECK(message.find("nox.Mesh.mesh") != std::string::npos);
        CHECK(message.find(kNothing) != std::string::npos);
    }

    TEST_CASE("Entity UUIDs and references to entities are not assets") {
        Basic p;
        const std::string scene =
            std::string(R"({ "format": "noxscene", "version": 3, "entities": [)") +
            R"({ "uuid": ")" + kEntityA + R"(", "name": "Player", "components": {} },)" +
            R"({ "uuid": ")" + kEntityB + R"(", "name": "Camera", "parent": ")" + kEntityA +
            R"(", "components": { "nox.ThirdPersonCamera": { "target": ")" + kEntityA + R"(" } } } ] })";
        const auto result = CollectReferencedSources(p.sources, {{"arena.noxscene", scene}});
        CHECK(result.missing.empty());
        CHECK(result.needed.empty());
    }

    TEST_CASE("Strings that aren't UUIDs, and the zero UUID, are ignored") {
        Basic p;
        const std::string scene =
            std::string(R"({ "format": "noxscene", "version": 3, "entities": [ { "uuid": ")") + kEntityA +
            R"(", "name": "Thing", "components": { "game.Tag": { "label": "not-a-uuid", )"
            R"("none": "00000000-0000-0000-0000-000000000000" } } } ] })";
        const auto result = CollectReferencedSources(p.sources, {{"arena.noxscene", scene}});
        CHECK(result.missing.empty());
        CHECK(result.needed.empty());
    }

    TEST_CASE("A model sub-asset pulls in the model file and its remapped material") {
        TempDir                 dir;
        std::vector<CookSource> sources;
        const std::string       model = dir.Write("knight.glb", "not parsed here");
        dir.Write("knight.glb.meta",
                  std::string(R"({ "uuid": ")") + kModel + R"(", "type": "model", "subAssets": [)" +
                      R"({ "key": "mesh:Body", "uuid": ")" + kModelMesh + R"(", "type": "mesh" } ],)" +
                      R"( "importVersion": 2, "materialRemap": [ { "key": "material:Armor", "uuid": ")" +
                      kRemapMat + R"(" } ], "metaVersion": 1 })");
        sources.push_back(Source(model, kModel, AssetType::Model));
        sources.push_back(Source(dir.Write("armor.noxmat", Material(kRemapTex)), kRemapMat, AssetType::Material));
        sources.push_back(Source(dir.Path("armor.png"), kRemapTex, AssetType::Texture));
        sources.push_back(Source(dir.Path("unused.png"), kUnusedTex, AssetType::Texture));

        const std::string scene =
            std::string(R"({ "format": "noxscene", "version": 3, "entities": [ { "uuid": ")") + kEntityA +
            R"(", "name": "Knight", "components": { "nox.Mesh": { "mesh": ")" + kModelMesh + R"(" } } } ] })";
        const auto result = CollectReferencedSources(sources, {{"arena.noxscene", scene}});

        CHECK(result.missing.empty());
        CHECK(result.needed.size() == 3);
        CHECK(Needs(result, sources, kModel));
        CHECK(Needs(result, sources, kRemapMat));
        CHECK(Needs(result, sources, kRemapTex));
        CHECK_FALSE(Needs(result, sources, kUnusedTex));
    }

    TEST_CASE("A material shared by two scenes is needed once") {
        Basic p;
        const auto result = CollectReferencedSources(
            p.sources, {{"a.noxscene", WallScene(kMesh, kMaterial)}, {"b.noxscene", WallScene(kMesh, kMaterial)}});
        CHECK(result.missing.empty());
        CHECK(result.needed.size() == 3);
        CHECK(std::is_sorted(result.needed.begin(), result.needed.end()));
    }

    TEST_CASE("The same missing reference in two scenes is reported for each scene") {
        Basic p;
        const auto result = CollectReferencedSources(
            p.sources, {{"a.noxscene", WallScene(kNothing, kMaterial)}, {"b.noxscene", WallScene(kNothing, kMaterial)}});
        CHECK(result.missing.size() == 2);
    }
}