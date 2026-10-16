#pragma once

#include "nox_mat.hpp"

#include <cmath>
#include <cstdint>

// ── Material fields (PBR step 3c) ──────────────────────────────────────────
// What the Materials panel shows for a material, kept free of ImGui so it can
// be tested: the five texture slots in panel order (the same order as
// MaterialTextures in material_registry.hpp and the shader's t0-t4), and the
// clamping that keeps whatever a widget produced a valid material.

namespace MaterialFields {

    struct TextureSlot {
        const char* label;   ///< Field label in the panel.
        const char* tooltip; ///< What the texture is for, and what an empty slot means.
        AssetID MaterialData::*member;
    };

    inline constexpr uint32_t kTextureSlotCount = 5;

    inline constexpr TextureSlot kTextureSlots[kTextureSlotCount] = {
        {"Base Colour", "sRGB colour, multiplied by Tint. Empty: white.", &MaterialData::texture},
        {"Metallic / Roughness",
         "Linear, glTF packing: roughness in green, metallic in blue. Multiplied by the factors. Empty: white.",
         &MaterialData::metallicRoughnessTexture},
        {"Normal", "Tangent-space normal map, +Y (OpenGL / glTF convention). Empty: flat.",
         &MaterialData::normalTexture},
        {"Occlusion", "Linear, red channel. An ORM texture can go here and in Metallic / Roughness. Empty: none.",
         &MaterialData::occlusionTexture},
        {"Emissive", "sRGB, multiplied by the emissive colour and intensity. Empty: white.",
         &MaterialData::emissiveTexture},
    };

    /// @return The texture in slot `index` (< kTextureSlotCount).
    inline AssetID& Texture(MaterialData& data, const uint32_t index) { return data.*kTextureSlots[index].member; }
    inline const AssetID& Texture(const MaterialData& data, const uint32_t index) {
        return data.*kTextureSlots[index].member;
    }

    /// @return The label of an alpha mode, "Unknown" for a value out of range.
    inline const char* AlphaModeLabel(const MaterialAlphaMode mode) {
        switch (mode) {
            case MaterialAlphaMode::Opaque: return "Opaque";
            case MaterialAlphaMode::Mask:   return "Mask";
        }
        return "Unknown";
    }

    // Upper ends for the unbounded factors: far beyond any useful value, but
    // finite, so a typed "1e40" can't become infinity
    inline constexpr float kMaxStrength          = 16.f;
    inline constexpr float kMaxEmissiveIntensity = 10000.f;

    /// Brings every factor into the range IsValidMaterial accepts. ImGui
    /// sliders clamp while dragging, but Ctrl+click typing does not, so the
    /// panel runs this before every edit. NaN becomes the field's default.
    inline void Clamp(MaterialData& data) {
        const MaterialData defaults;
        auto range = [](float& v, const float lo, const float hi, const float fallback) {
            if (std::isnan(v)) v = fallback;
            v = v < lo ? lo : (v > hi ? hi : v);
        };
        range(data.metallic, 0.f, 1.f, defaults.metallic);
        range(data.roughness, 0.f, 1.f, defaults.roughness);
        range(data.normalStrength, 0.f, kMaxStrength, defaults.normalStrength);
        range(data.occlusionStrength, 0.f, 1.f, defaults.occlusionStrength);
        range(data.emissiveIntensity, 0.f, kMaxEmissiveIntensity, defaults.emissiveIntensity);
        range(data.alphaCutoff, 0.f, 1.f, defaults.alphaCutoff);
        if (static_cast<uint32_t>(data.alphaMode) >= MATERIAL_ALPHA_MODE_COUNT) data.alphaMode = defaults.alphaMode;
    }

} // namespace MaterialFields