#include <doctest/doctest.h>
#include "asset_meta.hpp"

#include <cstdio>
#include <cstring>
#include <string>

// ── AssetMeta tests ────────────────────────────────────────────────────────
// Read/write round-trips, the exact bytes written, and every way a hand-edited
// or foreign .meta can be wrong. Files live in the working directory and are
// removed by each test.

namespace {

constexpr const char* k_uuid = "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47";

bool WriteTextFile(const char* path, const char* text) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") != 0 || !f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

std::string ReadTextFile(const char* path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) return {};
    std::string text;
    char buffer[256];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) text.append(buffer, n);
    fclose(f);
    return text;
}

bool FileExists(const char* path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) return false;
    fclose(f);
    return true;
}

AssetMeta SampleMeta(const AssetType type = AssetType::Mesh) {
    AssetMeta meta;
    REQUIRE(AssetID::FromString(k_uuid, &meta.id));
    meta.type = type;
    return meta;
}

// Writes `json` to a temp .meta, reads it back, removes the file.
MetaReadResult ReadText(const char* json, AssetMeta* out) {
    const char* path = "meta_read_test.meta";
    REQUIRE(WriteTextFile(path, json));
    const MetaReadResult result = ReadMeta(path, out);
    remove(path);
    return result;
}

// A texture meta with these extra fields between "type" and "metaVersion"
std::string TextureJson(const char* settings) {
    return std::string("{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"texture\", ") + settings +
           " \"metaVersion\": 1 }";
}

} // namespace

TEST_SUITE("AssetMeta") {

    // ── Type names and paths ───────────────────────────────────────────────

    TEST_CASE("AssetType names round-trip and unknown names are rejected") {
        AssetType type = AssetType::Texture;
        CHECK(AssetTypeFromName(AssetTypeName(AssetType::Mesh), &type));
        CHECK(type == AssetType::Mesh);
        CHECK(AssetTypeFromName(AssetTypeName(AssetType::Texture), &type));
        CHECK(type == AssetType::Texture);

        CHECK_FALSE(AssetTypeFromName("Mesh", &type)); // case-sensitive
        CHECK_FALSE(AssetTypeFromName("sound", &type));
        CHECK_FALSE(AssetTypeFromName(nullptr, &type));
        CHECK(type == AssetType::Texture); // untouched by the failures
        CHECK(AssetTypeName(static_cast<AssetType>(99)) == nullptr);
    }

    TEST_CASE("TextureUsage names round-trip and unknown names are rejected") {
        TextureUsage usage = TextureUsage::Data;
        for (const TextureUsage each : {TextureUsage::Color, TextureUsage::Data, TextureUsage::Normal}) {
            CHECK(TextureUsageFromName(TextureUsageName(each), &usage));
            CHECK(usage == each);
        }
        usage = TextureUsage::Normal;
        CHECK_FALSE(TextureUsageFromName("Color", &usage)); // case-sensitive
        CHECK_FALSE(TextureUsageFromName("colour", &usage));
        CHECK_FALSE(TextureUsageFromName(nullptr, &usage));
        CHECK(usage == TextureUsage::Normal); // untouched by the failures
        CHECK(TextureUsageName(static_cast<TextureUsage>(99)) == nullptr);
    }

    TEST_CASE("MakeMetaPath appends .meta and fails instead of truncating") {
        char path[32];
        REQUIRE(MakeMetaPath(path, sizeof(path), "models/cube.obj"));
        CHECK(strcmp(path, "models/cube.obj.meta") == 0);

        char exact[sizeof("cube.obj.meta")];
        CHECK(MakeMetaPath(exact, sizeof(exact), "cube.obj"));
        char oneShort[sizeof("cube.obj.meta") - 1];
        CHECK_FALSE(MakeMetaPath(oneShort, sizeof(oneShort), "cube.obj"));
        CHECK(oneShort[0] == '\0');

        CHECK_FALSE(MakeMetaPath(path, sizeof(path), nullptr));
        CHECK_FALSE(MakeMetaPath(path, sizeof(path), ""));
    }

    // ── Write ──────────────────────────────────────────────────────────────

    TEST_CASE("WriteMeta -> ReadMeta round-trips mesh and texture metas") {
        const char* path = "meta_roundtrip.meta";
        for (const AssetType type : {AssetType::Mesh, AssetType::Texture}) {
            AssetMeta written;
            written.id   = AssetID::Generate();
            written.type = type;
            REQUIRE(WriteMeta(path, written));

            AssetMeta read;
            REQUIRE(ReadMeta(path, &read) == MetaReadResult::Ok);
            CHECK(read.id == written.id);
            CHECK(read.type == written.type);
            CHECK(read.usage == written.usage);
            CHECK(read.flipGreen == written.flipGreen);
        }
        remove(path);
    }

    TEST_CASE("WriteMeta output is exact and deterministic") {
        const char* path = "meta_exact.meta";
        REQUIRE(WriteMeta(path, SampleMeta(AssetType::Texture)));
        const std::string first = ReadTextFile(path);

        // A texture's import settings sit between "type" and "metaVersion"
        CHECK(first ==
              "{\n"
              "  \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\",\n"
              "  \"type\": \"texture\",\n"
              "  \"usage\": \"color\",\n"
              "  \"flipGreen\": false,\n"
              "  \"metaVersion\": 1\n"
              "}\n");

        // Re-writing the same meta must not change a single byte (no Git diff)
        REQUIRE(WriteMeta(path, SampleMeta(AssetType::Texture)));
        CHECK(ReadTextFile(path) == first);

        // Other types have no import settings
        REQUIRE(WriteMeta(path, SampleMeta(AssetType::Mesh)));
        CHECK(ReadTextFile(path) ==
              "{\n"
              "  \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\",\n"
              "  \"type\": \"mesh\",\n"
              "  \"metaVersion\": 1\n"
              "}\n");
        remove(path);
    }

    TEST_CASE("WriteMeta replaces an existing file and leaves no temp file behind") {
        const char* path = "meta_replace.meta";
        REQUIRE(WriteTextFile(path, "old contents"));

        REQUIRE(WriteMeta(path, SampleMeta()));
        AssetMeta read;
        CHECK(ReadMeta(path, &read) == MetaReadResult::Ok);
        CHECK_FALSE(FileExists("meta_replace.meta.tmp"));
        remove(path);
    }

    TEST_CASE("WriteMeta refuses an invalid ID, an unknown type, an unknown usage and a null path") {
        const char* path = "meta_refuse.meta";

        AssetMeta invalidId = SampleMeta();
        invalidId.id = INVALID_ASSET;
        CHECK_FALSE(WriteMeta(path, invalidId));

        AssetMeta badType = SampleMeta();
        badType.type = static_cast<AssetType>(99);
        CHECK_FALSE(WriteMeta(path, badType));

        AssetMeta badUsage = SampleMeta(AssetType::Texture);
        badUsage.usage = static_cast<TextureUsage>(99);
        CHECK_FALSE(WriteMeta(path, badUsage));

        CHECK_FALSE(WriteMeta(nullptr, SampleMeta()));
        CHECK_FALSE(FileExists(path)); // nothing written by any failure
    }

    // ── Read ───────────────────────────────────────────────────────────────

    TEST_CASE("ReadMeta reports a missing file as NotFound") {
        AssetMeta out = SampleMeta();
        CHECK(ReadMeta("does_not_exist.meta", &out) == MetaReadResult::NotFound);
        CHECK(out.id == SampleMeta().id); // untouched
    }

    TEST_CASE("ReadMeta accepts hand-edited formatting, uppercase UUIDs and extra fields") {
        AssetMeta out;
        const char* handEdited =
            "{\r\n\t\"metaVersion\" : 1 ,\r\n"
            "\t\"type\":\"mesh\",\r\n"
            "\t\"uuid\": \"3F2A9C1E-7B4D-4E21-9A0F-5C8D2E6B1A47\",\r\n"
            "\t\"importer\": { \"handedness\": \"auto\", \"scale\": 0.01 }\r\n"
            "}";
        REQUIRE(ReadText(handEdited, &out) == MetaReadResult::Ok);
        CHECK(out.id == SampleMeta().id);
        CHECK(out.type == AssetType::Mesh);
    }

    TEST_CASE("ReadMeta rejects malformed files and leaves the output untouched") {
        const AssetMeta sentinel = SampleMeta(AssetType::Texture);

        const char* cases[] = {
            "",                                                              // empty
            "not json at all",
            "[\"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"mesh\", 1]",       // array, not object
            "{ \"type\": \"mesh\", \"metaVersion\": 1 }",                    // no uuid
            "{ \"uuid\": 42, \"type\": \"mesh\", \"metaVersion\": 1 }",      // uuid not a string
            "{ \"uuid\": \"not-a-uuid\", \"type\": \"mesh\", \"metaVersion\": 1 }",
            "{ \"uuid\": \"00000000-0000-0000-0000-000000000000\", \"type\": \"mesh\", \"metaVersion\": 1 }",
            "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"metaVersion\": 1 }",                  // no type
            "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"sound\", \"metaVersion\": 1 }",
            "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"mesh\" }",                  // no version
            "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"mesh\", \"metaVersion\": \"1\" }",
            "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"mesh\", \"metaVersion\": 0 }",
            "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"mesh\", \"metaVersion\": 1 ",  // truncated
        };

        for (const char* json : cases) {
            CAPTURE(json);
            AssetMeta out = sentinel;
            CHECK(ReadText(json, &out) == MetaReadResult::Malformed);
            CHECK(out.id == sentinel.id);
            CHECK(out.type == sentinel.type);
        }
    }

    TEST_CASE("ReadMeta reports a newer metaVersion separately from a broken file") {
        AssetMeta out = SampleMeta(AssetType::Texture);
        const char* newer =
            "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"mesh\", \"metaVersion\": 2 }";
        CHECK(ReadText(newer, &out) == MetaReadResult::UnsupportedVersion);
        CHECK(out.type == AssetType::Texture); // untouched

        // Even if the newer version renamed or removed the other fields
        CHECK(ReadText("{ \"metaVersion\": 7, \"id\": \"something else\" }", &out) ==
              MetaReadResult::UnsupportedVersion);
    }

    // ── Import settings (PBR step 1) ───────────────────────────────────────

    TEST_CASE("A texture's usage and flipGreen round-trip") {
        const char* path = "meta_usage.meta";
        for (const TextureUsage usage : {TextureUsage::Color, TextureUsage::Data, TextureUsage::Normal}) {
            for (const bool flip : {false, true}) {
                CAPTURE(TextureUsageName(usage));
                CAPTURE(flip);
                AssetMeta written = SampleMeta(AssetType::Texture);
                written.usage     = usage;
                written.flipGreen = flip;
                REQUIRE(WriteMeta(path, written));

                AssetMeta read;
                read.usage     = usage == TextureUsage::Color ? TextureUsage::Data : TextureUsage::Color;
                read.flipGreen = !flip; // both must be overwritten
                REQUIRE(ReadMeta(path, &read) == MetaReadResult::Ok);
                CHECK(read.usage == usage);
                CHECK(read.flipGreen == flip);
            }
        }
        remove(path);
    }

    TEST_CASE("A texture meta without settings reads as colour with green as is") {
        // Every .meta written before the settings existed looks like this
        AssetMeta out;
        out.usage     = TextureUsage::Normal;
        out.flipGreen = true;
        REQUIRE(ReadText(TextureJson("").c_str(), &out) == MetaReadResult::Ok);
        CHECK(out.usage == TextureUsage::Color);
        CHECK_FALSE(out.flipGreen);
        CHECK(out.IsSrgb());
    }

    TEST_CASE("The legacy srgb setting still reads as colour or data") {
        AssetMeta out;
        REQUIRE(ReadText(TextureJson("\"srgb\": false,").c_str(), &out) == MetaReadResult::Ok);
        CHECK(out.usage == TextureUsage::Data);
        CHECK_FALSE(out.IsSrgb());

        REQUIRE(ReadText(TextureJson("\"srgb\": true,").c_str(), &out) == MetaReadResult::Ok);
        CHECK(out.usage == TextureUsage::Color);

        // usage wins over srgb when a file has both
        REQUIRE(ReadText(TextureJson("\"srgb\": true, \"usage\": \"normal\",").c_str(), &out) ==
                MetaReadResult::Ok);
        CHECK(out.usage == TextureUsage::Normal);
    }

    TEST_CASE("Rewriting a legacy meta replaces srgb with usage") {
        const char* path = "meta_legacy_rewrite.meta";
        REQUIRE(WriteTextFile(path, TextureJson("\"srgb\": false,").c_str()));
        AssetMeta meta;
        REQUIRE(ReadMeta(path, &meta) == MetaReadResult::Ok);
        REQUIRE(WriteMeta(path, meta));

        const std::string text = ReadTextFile(path);
        CHECK(text.find("\"usage\": \"data\"") != std::string::npos);
        CHECK(text.find("srgb") == std::string::npos);
        remove(path);
    }

    TEST_CASE("Import settings with the wrong type or an unknown value are malformed, not ignored") {
        // "false" as a string must not silently mean true
        const char* settings[] = {
            "\"srgb\": \"false\",",
            "\"srgb\": 0,",
            "\"srgb\": null,",
            "\"usage\": \"colour\",",
            "\"usage\": \"Color\",",
            "\"usage\": 1,",
            "\"usage\": null,",
            "\"flipGreen\": \"true\",",
            "\"flipGreen\": 1,",
            "\"usage\": \"normal\", \"srgb\": \"yes\",", // a bad srgb is caught even next to usage
        };
        for (const char* setting : settings) {
            CAPTURE(setting);
            AssetMeta out = SampleMeta(AssetType::Mesh);
            CHECK(ReadText(TextureJson(setting).c_str(), &out) == MetaReadResult::Malformed);
            CHECK(out.type == AssetType::Mesh); // untouched
        }
    }

    TEST_CASE("Import settings on a mesh meta are ignored") {
        AssetMeta out;
        REQUIRE(ReadText("{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"mesh\", "
                         "\"srgb\": false, \"usage\": \"normal\", \"flipGreen\": true, \"metaVersion\": 1 }",
                         &out) == MetaReadResult::Ok);
        CHECK(out.type == AssetType::Mesh);
        CHECK(out.usage == TextureUsage::Color); // the defaults: meshes have no import settings
        CHECK_FALSE(out.flipGreen);
    }

    TEST_CASE("EnvironmentImportSettings round-trips through AssetMeta and checks its ranges") {
        AssetMeta meta = SampleMeta(AssetType::Environment);
        const EnvironmentImportSettings settings{1024, 512, 64.f, false};
        settings.ApplyTo(meta);
        CHECK(EnvironmentImportSettings::From(meta) == settings);
        CHECK(meta.type == AssetType::Environment); // nothing else touched

        CHECK(EnvironmentImportSettings{}.IsValid()); // the defaults
        const char* bad = nullptr;
        CHECK_FALSE(EnvironmentImportSettings{500, 256, 0.f, true}.IsValid(&bad)); // not a power of two
        CHECK(std::string(bad) == "faceSize");
        CHECK_FALSE(EnvironmentImportSettings{512, 8, 0.f, true}.IsValid(&bad));
        CHECK(std::string(bad) == "sampleCount");
        CHECK_FALSE(EnvironmentImportSettings{512, 256, -1.f, true}.IsValid(&bad));
        CHECK(std::string(bad) == "clampRadiance");
    }
}