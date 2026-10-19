#include <doctest/doctest.h>
#include "cooker.hpp"
#include "material_registry.hpp"
#include "nox_mat.hpp"

#include "support/cooked_files.hpp"
#include "support/stub_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

// ── Materials v2 (PBR step 3a) ─────────────────────────────────────────────
// The PBR fields through every layer that only moves data: the .noxmat v2
// JSON (parse, write, round-trip, errors), version 1 loading, the cooked
// .noxmtl v2 record, and MaterialRegistry reading both cooked versions.

namespace {

    constexpr const char* k_base   = "11111111-1111-4111-8111-111111111111";
    constexpr const char* k_orm    = "22222222-2222-4222-8222-222222222222";
    constexpr const char* k_normal = "33333333-3333-4333-8333-333333333333";
    constexpr const char* k_ao     = "44444444-4444-4444-8444-444444444444";
    constexpr const char* k_glow   = "55555555-5555-4555-8555-555555555555";

    AssetID Uuid(const char* text) {
        AssetID id;
        REQUIRE(AssetID::FromString(text, &id));
        return id;
    }

    // A material with every field away from its default
    MaterialData Everything() {
        MaterialData m;
        m.texture                  = Uuid(k_base);
        m.tint                     = 0xFF336699;
        m.metallicRoughnessTexture = Uuid(k_orm);
        m.metallic                 = 1.f;
        m.roughness                = 0.1f; // no exact binary form: must still round-trip
        m.normalTexture            = Uuid(k_normal);
        m.normalStrength           = 1.5f;
        m.occlusionTexture         = Uuid(k_ao);
        m.occlusionStrength        = 0.333333343f;
        m.emissiveTexture          = Uuid(k_glow);
        m.emissive                 = 0xFF00A0FF;
        m.emissiveIntensity        = 12.25f;
        m.alphaMode                = MaterialAlphaMode::Mask;
        m.alphaCutoff              = 0.75f;
        return m;
    }

    // A version 2 source with these extra keys
    std::string V2(const std::string& body) { return "{ \"format\": \"noxmat\", \"version\": 2" + body + " }"; }

    bool Parses(const std::string& text, MaterialSource* out = nullptr, std::string* error = nullptr) {
        MaterialSource scratch;
        return ParseMaterialSource(text, out ? out : &scratch, error);
    }

    // Writes bytes to a file; false if it can't be opened or written
    bool WriteFile(const char* path, const void* data, const size_t size) {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "wb") != 0 || !f) return false;
        const bool ok = fwrite(data, 1, size, f) == size;
        fclose(f);
        return ok;
    }

    // Reads exactly one NoxMatFile; false if the file can't be read, is
    // shorter, or has bytes after it
    bool ReadExactlyOneRecord(const char* path, NoxMatFile& out) {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return false;
        const bool ok = fread(&out, sizeof(out), 1, f) == 1 && fgetc(f) == EOF;
        fclose(f);
        return ok;
    }

    struct Cache {
        TestFiles::ScratchDir dir{"material_v2_registry"};
        MaterialRegistry      materials;

        Cache() { materials.Init(dir.root.c_str()); }
        ~Cache() { materials.Shutdown(); }

        bool WriteRaw(const AssetID id, const void* data, const size_t size) const {
            char path[512];
            if (!MakeCookedPath(path, sizeof(path), dir.root.c_str(), id, AssetType::Material)) return false;
            return WriteFile(path, data, size);
        }

        bool WriteV2(const AssetID id, const MaterialData& data) const {
            NoxMatFile file{};
            file.magic   = NOX_MAT_MAGIC;
            file.version = NOX_MAT_VERSION;
            file.id      = id;
            MaterialToCooked(data, file);
            return WriteRaw(id, &file, sizeof(file));
        }
    };

} // namespace

TEST_SUITE("Materials v2 - source") {

    TEST_CASE("Defaults are a white half-rough dielectric") {
        const MaterialData m;
        CHECK_FALSE(m.texture.IsValid());
        CHECK(m.tint == 0xFFFFFFFFu);
        CHECK(m.metallic == 0.f);
        CHECK(m.roughness == 0.5f);
        CHECK(m.normalStrength == 1.f);
        CHECK(m.occlusionStrength == 1.f);
        CHECK(m.emissiveIntensity == 0.f);
        CHECK(m.alphaMode == MaterialAlphaMode::Opaque);
        CHECK(m.alphaCutoff == 0.5f);
        CHECK(IsValidMaterial(m));

        MaterialSource parsed;
        REQUIRE(Parses(V2(""), &parsed));
        CHECK(parsed == m); // every key may be left out
    }

    TEST_CASE("A full version 2 file parses into every field") {
        const MaterialData expected = Everything();
        MaterialSource     parsed;
        std::string        error;
        REQUIRE_MESSAGE(Parses(WriteMaterialSource(expected), &parsed, &error), error);
        CHECK(parsed == expected);
    }

    TEST_CASE("Write, parse, write gives the same bytes") {
        for (const MaterialData& material : {MaterialData{}, Everything()}) {
            const std::string first = WriteMaterialSource(material);
            MaterialSource    back;
            std::string       error;
            REQUIRE_MESSAGE(Parses(first, &back, &error), error);
            CHECK(back == material);
            CHECK(WriteMaterialSource(back) == first);
        }
    }

    TEST_CASE("Awkward floats are written short and read back exactly") {
        MaterialData m;
        m.roughness         = 0.1f;
        m.metallic          = 0.7f;
        m.emissiveIntensity = 1000000.f;
        m.normalStrength    = 1e-7f;
        const std::string text = WriteMaterialSource(m);
        CHECK(text.find("\"roughness\": 0.1,") != std::string::npos);
        CHECK(text.find("\"metallic\": 0.7,") != std::string::npos);

        MaterialSource back;
        REQUIRE(Parses(text, &back));
        CHECK(back.roughness == m.roughness); // exact, not approximately
        CHECK(back.metallic == m.metallic);
        CHECK(back.emissiveIntensity == m.emissiveIntensity);
        CHECK(back.normalStrength == m.normalStrength);
    }

    TEST_CASE("A version 1 file becomes the base colour with defaults, and saves as version 2") {
        MaterialSource v1;
        REQUIRE(Parses(std::string(R"({ "format": "noxmat", "version": 1, "texture": ")") + k_base +
                           R"(", "tint": "FF8040C0" })",
                       &v1));
        CHECK(v1.texture == Uuid(k_base));
        CHECK(v1.tint == 0xFF8040C0u);
        CHECK(v1.metallic == 0.f);
        CHECK(v1.roughness == 0.5f);
        CHECK_FALSE(v1.normalTexture.IsValid());

        const std::string saved = WriteMaterialSource(v1);
        CHECK(saved.find("\"version\": 2") != std::string::npos);
        CHECK(saved.find("\"tint\"") == std::string::npos); // the v1 keys are gone
        MaterialSource again;
        REQUIRE(Parses(saved, &again));
        CHECK(again == v1);
    }

    TEST_CASE("Unknown keys, v1 keys and bad values in a version 2 file are errors") {
        const char* const bad[] = {
            R"(, "rougness": 0.5)",                 // a typo isn't silently ignored
            R"(, "tint": "FFFFFFFF")",              // a v1 key in a v2 file
            R"(, "texture": null)",
            R"(, "metallic": "1")",                 // wrong types
            R"(, "roughness": null)",
            R"(, "baseColor": 4294967295)",
            R"(, "normalTexture": 7)",
            R"(, "emissive": "FFF")",
            R"(, "alphaMode": "blend")",            // not supported (yet)
            R"(, "alphaMode": "Mask")",             // case-sensitive
            R"(, "alphaMode": 1)",
            R"(, "metallic": 1.5)",                 // out of range
            R"(, "roughness": -0.1)",
            R"(, "normalStrength": -1)",
            R"(, "occlusionStrength": 2)",
            R"(, "emissiveIntensity": -0.5)",
            R"(, "alphaCutoff": 1.01)",
            R"(, "emissiveTexture": "00000000-0000-0000-0000-000000000000")",
        };
        for (const char* body : bad) {
            CAPTURE(body);
            std::string error;
            CHECK_FALSE(Parses(V2(body), nullptr, &error));
            CHECK_FALSE(error.empty());
        }
    }

    TEST_CASE("Range edges and big intensities are accepted") {
        MaterialSource m;
        REQUIRE(Parses(V2(R"(, "metallic": 0, "roughness": 1, "occlusionStrength": 0, "alphaCutoff": 1,)"
                          R"( "normalStrength": 4, "emissiveIntensity": 500, "alphaMode": "mask")"),
                       &m));
        CHECK(m.roughness == 1.f);
        CHECK(m.emissiveIntensity == 500.f);
        CHECK(m.alphaMode == MaterialAlphaMode::Mask);
    }

    TEST_CASE("IsValidMaterial names the first bad field and refuses NaN and infinity") {
        MaterialData m;
        const char*  field = nullptr;
        m.roughness        = std::numeric_limits<float>::quiet_NaN();
        CHECK_FALSE(IsValidMaterial(m, &field));
        CHECK(std::strcmp(field, "roughness") == 0);

        m                   = {};
        m.emissiveIntensity = std::numeric_limits<float>::infinity();
        CHECK_FALSE(IsValidMaterial(m, &field));
        CHECK(std::strcmp(field, "emissiveIntensity") == 0);

        m           = {};
        m.alphaMode = static_cast<MaterialAlphaMode>(7);
        CHECK_FALSE(IsValidMaterial(m, &field));
        CHECK(std::strcmp(field, "alphaMode") == 0);

        CHECK(IsValidMaterial(Everything(), &field));
        CHECK(field == nullptr);
    }
}

TEST_SUITE("Materials v2 - cooked") {

    TEST_CASE("MaterialToCooked and MaterialFromCooked round-trip every field") {
        NoxMatFile file{};
        MaterialToCooked(Everything(), file);
        CHECK(file.reserved == 0u);
        CHECK(file.alphaMode == static_cast<uint32_t>(MaterialAlphaMode::Mask));
        CHECK(MaterialFromCooked(file) == Everything());
    }

    TEST_CASE("CookMaterial writes every v2 field") {
        TestFiles::ScratchDir dir("material_v2_cook");
        const std::string     source = dir.root + "/all.noxmat";
        const std::string     text   = WriteMaterialSource(Everything());
        REQUIRE(WriteFile(source.c_str(), text.data(), text.size()));

        const AssetID     id     = AssetID::Generate();
        const std::string cooked = dir.root + "/all.noxmtl";
        REQUIRE(CookMaterial(source.c_str(), id, cooked.c_str()));

        NoxMatFile file{};
        REQUIRE(ReadExactlyOneRecord(cooked.c_str(), file));

        CHECK(file.version == 2);
        CHECK(file.id == id);
        CHECK(MaterialFromCooked(file) == Everything());
    }
}

TEST_SUITE("Materials v2 - registry") {

    TEST_CASE("A version 2 cook loads every field and requests all five textures") {
        Cache             c;
        TextureRegistry   textures;
        RecordingRenderer renderer;
        const AssetID     id = AssetID::Generate();
        REQUIRE(c.WriteV2(id, Everything()));

        c.materials.Request(id);
        c.materials.FlushPending(&textures);
        REQUIRE(c.materials.Get(id) != nullptr);
        CHECK(*c.materials.Get(id) == Everything());
        CHECK(textures.Count() == 5);
        for (const char* texture : {k_base, k_orm, k_normal, k_ao, k_glow}) {
            CAPTURE(texture);
            CHECK(textures.IsPending(Uuid(texture)));
        }
        textures.Shutdown(&renderer);
    }

    TEST_CASE("A version 1 cook still loads, with the PBR defaults") {
        Cache         c;
        const AssetID id = AssetID::Generate();

        NoxMatFileV1 v1{};
        v1.magic   = NOX_MAT_MAGIC;
        v1.version = 1;
        v1.id      = id;
        v1.texture = Uuid(k_base);
        v1.tint    = 0xFF102030;
        REQUIRE(c.WriteRaw(id, &v1, sizeof(v1)));

        REQUIRE(c.materials.Load(id));
        MaterialData expected;
        expected.texture = Uuid(k_base);
        expected.tint    = 0xFF102030;
        CHECK(*c.materials.Get(id) == expected);
    }

    TEST_CASE("The size must match the version, and values must be in range") {
        Cache         c;
        const AssetID id = AssetID::Generate();

        // A v2 header on a v1-sized file, and the other way round
        NoxMatFileV1 v1{};
        v1.magic   = NOX_MAT_MAGIC;
        v1.version = 2;
        v1.id      = id;
        REQUIRE(c.WriteRaw(id, &v1, sizeof(v1)));
        CHECK_FALSE(c.materials.Load(id));

        NoxMatFile v2{};
        v2.magic   = NOX_MAT_MAGIC;
        v2.version = 1;
        v2.id      = id;
        REQUIRE(c.WriteRaw(id, &v2, sizeof(v2)));
        CHECK_FALSE(c.materials.Load(id));

        // Damaged values
        MaterialData bad = Everything();
        bad.roughness    = 7.f;
        REQUIRE(c.WriteV2(id, bad));
        CHECK_FALSE(c.materials.Load(id));

        REQUIRE(c.WriteV2(id, Everything()));
        CHECK(c.materials.Load(id)); // and the same ID loads once the file is right
    }

    TEST_CASE("Set keeps every field and requests the new textures") {
        Cache             c;
        TextureRegistry   textures;
        RecordingRenderer renderer;
        const AssetID     id = AssetID::Generate();
        REQUIRE(c.WriteV2(id, MaterialData{}));
        REQUIRE(c.materials.Load(id));

        REQUIRE(c.materials.Set(id, Everything()));
        CHECK(*c.materials.Get(id) == Everything());
        c.materials.FlushPending(&textures);
        CHECK(textures.Count() == 5);
        textures.Shutdown(&renderer);
    }

    TEST_CASE("Resolve still gives the base colour texture and factor") {
        Cache         c;
        const AssetID id = AssetID::Generate();
        REQUIRE(c.WriteV2(id, Everything()));
        REQUIRE(c.materials.Load(id));
        CHECK(c.materials.Resolve(id, nullptr).tint == 0xFF336699u);
    }
}
