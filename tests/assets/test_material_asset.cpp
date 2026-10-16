#include <doctest/doctest.h>
#include "asset_scanner.hpp"
#include "asset_meta.hpp"
#include "cooker.hpp"
#include "nox_mat.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

// ── Materials as assets (Phase 19, Step 1) ─────────────────────────────────
// The .noxmat source format, the .noxmtl cook, and materials going through the
// same asset pipeline as meshes and textures (type detection, .meta, scanner,
// stale-cook detection, orphans). The version 2 (PBR) fields are covered in
// test_material_v2.cpp; the version 1 files here must keep loading.

namespace fs = std::filesystem;

namespace {

    struct Scratch {
        fs::path root;
        explicit Scratch(const char* name) : root(name) {
            std::error_code error;
            fs::remove_all(root, error);
            fs::create_directories(root / "src", error);
        }
        ~Scratch() {
            std::error_code error;
            fs::remove_all(root, error);
        }
        [[nodiscard]] std::string Src() const { return (root / "src").generic_string(); }
        [[nodiscard]] std::string Cooked() const { return (root / "cooked").generic_string(); }
        [[nodiscard]] fs::path SrcFile(const char* relative) const { return root / "src" / relative; }
    };

    bool WriteText(const fs::path& path, const std::string& text) {
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        FILE* f = nullptr;
        if (fopen_s(&f, path.string().c_str(), "wb") != 0 || !f) return false;
        const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
        fclose(f);
        return ok;
    }

    bool ReadCooked(const fs::path& path, NoxMatFile* out) {
        FILE* f = nullptr;
        if (fopen_s(&f, path.string().c_str(), "rb") != 0 || !f) return false;
        const bool ok = fread(out, sizeof(NoxMatFile), 1, f) == 1 && fgetc(f) == EOF; // exactly one record
        fclose(f);
        return ok;
    }

    AssetID Uuid(const char* text) {
        AssetID id;
        REQUIRE(AssetID::FromString(text, &id));
        return id;
    }

    constexpr const char* k_textureUuid = "e40e1c7a-5b2d-4f3e-9a10-2c3d4e5f6a7b";

    // A version 1 source with these extra keys
    std::string Source(const std::string& body) { return "{ \"format\": \"noxmat\", \"version\": 1" + body + " }"; }

} // namespace

TEST_SUITE("Material asset type") {

    TEST_CASE("A .noxmat source is a Material, cooked to <uuid>.noxmtl, named \"material\" in a .meta") {
        AssetType type{};
        CHECK(AssetTypeFromSourcePath("materials/stone.noxmat", &type));
        CHECK(type == AssetType::Material);
        CHECK(AssetTypeFromSourcePath("STONE.NOXMAT", &type)); // case-insensitive like the others
        CHECK_FALSE(AssetTypeFromSourcePath("stone.noxmtl", &type)); // a cooked file is not a source

        char path[256];
        REQUIRE(MakeCookedPath(path, sizeof(path), "assets", Uuid(k_textureUuid), AssetType::Material));
        CHECK(std::string(path) == std::string("assets/") + k_textureUuid + ".noxmtl");

        CHECK(std::strcmp(AssetTypeName(AssetType::Material), "material") == 0);
        CHECK(AssetTypeFromName("material", &type));
        CHECK(type == AssetType::Material);
    }
}

TEST_SUITE("Material source (.noxmat)") {

    TEST_CASE("A full version 1 file parses") {
        MaterialSource material;
        std::string    error;
        REQUIRE_MESSAGE(ParseMaterialSource(Source(std::string(", \"texture\": \"") + k_textureUuid +
                                                   "\", \"tint\": \"FF8040C0\""),
                                            &material, &error),
                        error);
        CHECK(material.texture == Uuid(k_textureUuid));
        CHECK(material.tint == 0xFF8040C0u);
    }

    TEST_CASE("texture and tint may be left out or null") {
        MaterialSource material;
        std::string    error;
        REQUIRE(ParseMaterialSource(Source(""), &material, &error));
        CHECK_FALSE(material.texture.IsValid());
        CHECK(material.tint == 0xFFFFFFFFu);

        REQUIRE(ParseMaterialSource(Source(", \"texture\": null, \"tint\": \"ff00ff00\""), &material, &error));
        CHECK_FALSE(material.texture.IsValid());
        CHECK(material.tint == 0xFF00FF00u); // lowercase hex accepted
    }

    TEST_CASE("Every malformed file is refused with a reason") {
        const char* const bad[] = {
            "not json at all",
            "[1, 2, 3]",
            R"({ "version": 1 })",                                         // no format
            R"({ "format": "noxscene", "version": 1 })",                   // wrong format
            R"({ "format": "noxmat" })",                                    // no version
            R"({ "format": "noxmat", "version": 0 })",
            R"({ "format": "noxmat", "version": -1 })",
            R"({ "format": "noxmat", "version": "1" })",
            R"({ "format": "noxmat", "version": 1, "texture": "not-a-uuid" })",
            R"({ "format": "noxmat", "version": 1, "texture": 42 })",
            R"({ "format": "noxmat", "version": 1, "texture": "00000000-0000-0000-0000-000000000000" })",
            R"({ "format": "noxmat", "version": 1, "tint": "FFF" })",
            R"({ "format": "noxmat", "version": 1, "tint": "GGGGGGGG" })",
            R"({ "format": "noxmat", "version": 1, "tint": 4294967295 })",
            R"({ "format": "noxmat", "version": 1, "tnt": "FFFFFFFF" })",  // a typo isn't silently ignored
            R"({ "format": "noxmat", "version": 1, "roughness": 0.5 })",   // a v2 key in a v1 file
        };
        for (const char* text : bad) {
            MaterialSource material;
            std::string    error;
            CHECK_MESSAGE(!ParseMaterialSource(text, &material, &error), text);
            CHECK_MESSAGE(!error.empty(), text);
        }
    }

    TEST_CASE("A file from a newer editor says so") {
        MaterialSource material;
        std::string    error;
        CHECK_FALSE(ParseMaterialSource(R"({ "format": "noxmat", "version": 3 })", &material, &error));
        CHECK(error.find("newer") != std::string::npos);
    }

    TEST_CASE("WriteMaterialSource is canonical version 2 and parses back") {
        MaterialSource material;
        material.texture = Uuid(k_textureUuid);
        material.tint    = 0x80FF00FF;
        const std::string text = WriteMaterialSource(material);
        CHECK(text == std::string("{\n"
                                  "  \"format\": \"noxmat\",\n"
                                  "  \"version\": 2,\n"
                                  "  \"baseColor\": \"80FF00FF\",\n"
                                  "  \"baseColorTexture\": \"") +
                          k_textureUuid +
                          "\",\n"
                          "  \"metallic\": 0,\n"
                          "  \"roughness\": 0.5,\n"
                          "  \"metallicRoughnessTexture\": null,\n"
                          "  \"normalTexture\": null,\n"
                          "  \"normalStrength\": 1,\n"
                          "  \"occlusionTexture\": null,\n"
                          "  \"occlusionStrength\": 1,\n"
                          "  \"emissive\": \"FFFFFFFF\",\n"
                          "  \"emissiveIntensity\": 0,\n"
                          "  \"emissiveTexture\": null,\n"
                          "  \"alphaMode\": \"opaque\",\n"
                          "  \"alphaCutoff\": 0.5\n"
                          "}\n");

        MaterialSource back;
        std::string    error;
        REQUIRE_MESSAGE(ParseMaterialSource(text, &back, &error), error);
        CHECK(back == material);

        CHECK(WriteMaterialSource({}).find("\"baseColorTexture\": null") != std::string::npos);
    }
}

TEST_SUITE("Material cook (.noxmtl)") {

    TEST_CASE("CookMaterial writes one 144-byte record with id, texture and tint") {
        Scratch dir("material_cook");
        const fs::path source = dir.SrcFile("stone.noxmat");
        REQUIRE(WriteText(source, Source(std::string(", \"texture\": \"") + k_textureUuid + "\", \"tint\": \"11223344\"")));

        const AssetID  id     = AssetID::Generate();
        const fs::path cooked = dir.root / "stone.noxmtl";
        REQUIRE(CookMaterial(source.string().c_str(), id, cooked.string().c_str()));
        CHECK(fs::file_size(cooked) == 144);

        NoxMatFile file{};
        REQUIRE(ReadCooked(cooked, &file));
        CHECK(file.magic == NOX_MAT_MAGIC);
        CHECK(file.version == NOX_MAT_VERSION);
        CHECK(file.id == id);
        CHECK(file.texture == Uuid(k_textureUuid));
        CHECK(file.tint == 0x11223344u);
        CHECK(file.roughness == 0.5f); // a v1 source cooks with the PBR defaults
        CHECK(file.reserved == 0u);
    }

    TEST_CASE("A broken source isn't cooked and leaves no file") {
        Scratch dir("material_cook_broken");
        const fs::path source = dir.SrcFile("broken.noxmat");
        REQUIRE(WriteText(source, R"({ "format": "noxmat", "version": 1, "tint": "nope" })"));

        const fs::path cooked = dir.root / "broken.noxmtl";
        CHECK_FALSE(CookMaterial(source.string().c_str(), AssetID::Generate(), cooked.string().c_str()));
        CHECK_FALSE(fs::exists(cooked));
        CHECK_FALSE(CookMaterial((dir.root / "missing.noxmat").string().c_str(), AssetID::Generate(),
                                 cooked.string().c_str()));
    }

    TEST_CASE("CookSourceFile gives a .noxmat a material .meta and a <uuid>.noxmtl") {
        Scratch dir("material_cook_source");
        const fs::path source = dir.SrcFile("materials/grid.noxmat");
        REQUIRE(WriteText(source, Source("")));

        AssetID id;
        REQUIRE(CookSourceFile(source.string().c_str(), dir.Cooked().c_str(), &id));

        AssetMeta meta;
        REQUIRE(ReadMeta((source.string() + ".meta").c_str(), &meta) == MetaReadResult::Ok);
        CHECK(meta.type == AssetType::Material);
        CHECK(meta.id == id);

        char path[512];
        REQUIRE(MakeCookedPath(path, sizeof(path), dir.Cooked().c_str(), id, AssetType::Material));
        NoxMatFile file{};
        REQUIRE(ReadCooked(path, &file));
        CHECK(file.id == id);
    }

    TEST_CASE("CookByType dispatches every type") {
        Scratch dir("material_cook_by_type");
        const fs::path source = dir.SrcFile("m.noxmat");
        REQUIRE(WriteText(source, Source("")));
        const fs::path cooked = dir.root / "m.noxmtl";
        CHECK(CookByType(AssetType::Material, source.string().c_str(), AssetID::Generate(), cooked.string().c_str()));
        CHECK(fs::exists(cooked));
        CHECK_FALSE(CookByType(static_cast<AssetType>(99), source.string().c_str(), AssetID::Generate(),
                               cooked.string().c_str()));
    }
}

TEST_SUITE("Materials in the asset scanner") {

    TEST_CASE("Scan finds a material, cooks it, and then needs no cook") {
        Scratch dir("material_scan");
        REQUIRE(WriteText(dir.SrcFile("materials/stone.noxmat"), Source("")));

        AssetScanner          scanner(dir.Src(), dir.Cooked());
        AssetTable            table;
        const AssetScanResult result = scanner.Scan(table);

        REQUIRE(result.changes.size() == 1);
        const AssetChange& change = result.changes[0];
        CHECK(change.kind == AssetChangeKind::Added);
        CHECK(change.type == AssetType::Material);
        CHECK(change.sourcePath == "materials/stone.noxmat");
        CHECK(change.needsCook);
        CHECK(fs::exists(dir.SrcFile("materials/stone.noxmat.meta")));

        REQUIRE(scanner.Cook(change));
        CHECK(scanner.Scan(table).changes.empty()); // cooked and current: nothing to report
    }

    TEST_CASE("A cook in an older binary version is redone") {
        Scratch dir("material_scan_stale");
        REQUIRE(WriteText(dir.SrcFile("m.noxmat"), Source("")));
        AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable   table;
        const auto   result = scanner.Scan(table);
        REQUIRE(result.changes.size() == 1);
        REQUIRE(scanner.Cook(result.changes[0]));

        // Overwrite the cooked header with an old version number
        const std::string cooked = scanner.CookedPath(result.changes[0].id, AssetType::Material);
        NoxMatFile        file{};
        REQUIRE(ReadCooked(cooked, &file));
        file.version = NOX_MAT_VERSION - 1;
        {
            std::ofstream out(cooked, std::ios::binary);
            REQUIRE(out.good());
            out.write(reinterpret_cast<const char*>(&file), sizeof(file));
        }

        const AssetScanResult again = scanner.Scan(table);
        REQUIRE(again.changes.size() == 1);
        CHECK(again.changes[0].kind == AssetChangeKind::Modified);
        CHECK(again.changes[0].needsCook);
    }

    TEST_CASE("An orphaned .noxmtl is found, a used one isn't") {
        Scratch dir("material_orphans");
        REQUIRE(WriteText(dir.SrcFile("m.noxmat"), Source("")));
        AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable   table;
        const auto   result = scanner.Scan(table);
        REQUIRE(result.changes.size() == 1);
        REQUIRE(scanner.Cook(result.changes[0]));

        // A cooked material nothing refers to
        const std::string stray = scanner.CookedPath(AssetID::Generate(), AssetType::Material);
        REQUIRE(WriteText(stray, std::string(sizeof(NoxMatFile), '\0')));

        const OrphanedFiles orphans = FindOrphanedFiles(scanner, table);
        REQUIRE(orphans.cookedFiles.size() == 1);
        CHECK(fs::path(orphans.cookedFiles[0]) == fs::path(stray));
    }
}