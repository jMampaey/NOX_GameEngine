#include <doctest/doctest.h>
#include "material_fields.hpp"
#include "material_registry.hpp"

#include <cmath>
#include <string>

// ── Material fields (PBR step 3c) ──────────────────────────────────────────
// The Materials panel's texture slot table and value clamping: every slot
// edits its own texture, the order matches the renderer's, and whatever a
// widget produces becomes a material MaterialEditor accepts.

TEST_SUITE("Material fields") {

    TEST_CASE("There is one panel slot per material texture") {
        CHECK(MaterialFields::kTextureSlotCount == MATERIAL_TEXTURE_SLOTS);
        for (uint32_t i = 0; i < MaterialFields::kTextureSlotCount; ++i) {
            CAPTURE(i);
            REQUIRE(MaterialFields::kTextureSlots[i].label != nullptr);
            CHECK(std::string(MaterialFields::kTextureSlots[i].label).size() > 0);
            REQUIRE(MaterialFields::kTextureSlots[i].tooltip != nullptr);
            for (uint32_t j = i + 1; j < MaterialFields::kTextureSlotCount; ++j)
                CHECK(MaterialFields::kTextureSlots[i].member != MaterialFields::kTextureSlots[j].member);
        }
    }

    TEST_CASE("Slots are in the renderer's order") {
        MaterialData data;
        for (uint32_t i = 0; i < MaterialFields::kTextureSlotCount; ++i)
            MaterialFields::Texture(data, i) = AssetID::Generate();

        AssetID ordered[MATERIAL_TEXTURE_SLOTS];
        MaterialTextures(data, ordered);
        for (uint32_t i = 0; i < MaterialFields::kTextureSlotCount; ++i) {
            CAPTURE(i);
            CHECK(MaterialFields::Texture(data, i) == ordered[i]);
        }
    }

    TEST_CASE("Setting a slot changes that texture and nothing else") {
        for (uint32_t slot = 0; slot < MaterialFields::kTextureSlotCount; ++slot) {
            CAPTURE(slot);
            MaterialData       data;
            const MaterialData before = data;
            const AssetID      id     = AssetID::Generate();
            MaterialFields::Texture(data, slot) = id;

            AssetID textures[MATERIAL_TEXTURE_SLOTS];
            MaterialTextures(data, textures);
            for (uint32_t i = 0; i < MATERIAL_TEXTURE_SLOTS; ++i)
                CHECK(textures[i] == (i == slot ? id : INVALID_ASSET));

            MaterialFields::Texture(data, slot) = INVALID_ASSET; // cleared again
            CHECK(data == before);
        }
    }

    TEST_CASE("Clamp leaves a valid material alone") {
        MaterialData data;
        data.metallic          = 0.7f;
        data.roughness         = 0.1f;
        data.normalStrength    = 3.f;
        data.emissiveIntensity = 50.f;
        data.alphaMode         = MaterialAlphaMode::Mask;
        data.alphaCutoff       = 0.25f;
        const MaterialData before = data;
        MaterialFields::Clamp(data);
        CHECK(data == before);
    }

    TEST_CASE("Clamp makes typed values valid") {
        MaterialData data;
        data.metallic          = 2.f;
        data.roughness         = -1.f;
        data.normalStrength    = 1e30f;
        data.occlusionStrength = 1.5f;
        data.emissiveIntensity = -3.f;
        data.alphaCutoff       = 7.f;
        MaterialFields::Clamp(data);
        CHECK(IsValidMaterial(data));
        CHECK(data.metallic == 1.f);
        CHECK(data.roughness == 0.f);
        CHECK(data.normalStrength == MaterialFields::kMaxStrength);
        CHECK(data.occlusionStrength == 1.f);
        CHECK(data.emissiveIntensity == 0.f);
        CHECK(data.alphaCutoff == 1.f);
    }

    TEST_CASE("Clamp turns NaN and infinity into valid values") {
        MaterialData data;
        data.metallic          = std::nanf("");
        data.roughness         = std::nanf("");
        data.emissiveIntensity = INFINITY;
        data.normalStrength    = -INFINITY;
        data.alphaMode         = static_cast<MaterialAlphaMode>(7);
        MaterialFields::Clamp(data);
        CHECK(IsValidMaterial(data));
        const MaterialData defaults;
        CHECK(data.metallic == defaults.metallic);
        CHECK(data.roughness == defaults.roughness);
        CHECK(data.emissiveIntensity == MaterialFields::kMaxEmissiveIntensity);
        CHECK(data.normalStrength == 0.f);
        CHECK(data.alphaMode == MaterialAlphaMode::Opaque);
    }

    TEST_CASE("Every alpha mode has a label") {
        for (uint32_t i = 0; i < MATERIAL_ALPHA_MODE_COUNT; ++i)
            CHECK(std::string(MaterialFields::AlphaModeLabel(static_cast<MaterialAlphaMode>(i))) != "Unknown");
        CHECK(std::string(MaterialFields::AlphaModeLabel(static_cast<MaterialAlphaMode>(9))) == "Unknown");
    }
}