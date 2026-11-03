#include "model_import.hpp"
#include "cooker.hpp"
#include "file_utils.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

    // ── Small helpers ──────────────────────────────────────────────────────

    float Clamp(const float v, const float lo, const float hi, const float fallback) {
        if (!std::isfinite(v)) return std::isnan(v) ? fallback : (v > 0.f ? hi : lo);
        return v < lo ? lo : (v > hi ? hi : v);
    }

    float LinearToSrgb(const float c) {
        const float v = Clamp(c, 0.f, 1.f, 0.f);
        return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
    }

    // Packs like Math::PackRGBA (R in the low byte) but rounds to the nearest
    // byte: PackRGBA truncates, and the sRGB curve gives 0.99999994 for 1.0,
    // which would turn every white factor into 254
    uint32_t PackRounded(const float r, const float g, const float b, const float a) {
        auto byte = [](const float v) { return static_cast<uint32_t>(std::lround(Clamp(v, 0.f, 1.f, 0.f) * 255.f)); };
        return (byte(a) << 24) | (byte(b) << 16) | (byte(g) << 8) | byte(r);
    }

    // Upper ends for the unbounded factors, as the Materials panel clamps them
    // (MaterialFields::kMaxStrength / kMaxEmissiveIntensity)
    constexpr float kMaxStrength          = 16.f;
    constexpr float kMaxEmissiveIntensity = 10000.f;

    // A file-name-safe version of a glTF name: letters, digits, '-', '_', '.'
    // and spaces kept, anything else '_'; empty (or only dots) gives ""
    std::string SafeName(const std::string& name) {
        std::string out;
        for (const char c : name) {
            const auto u    = static_cast<unsigned char>(c);
            const bool keep = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || c == '-' ||
                              c == '_' || c == '.' || c == ' ';
            out += keep ? c : '_';
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back(); // Windows refuses these at the end
        while (!out.empty() && (out.front() == ' ' || out.front() == '.')) out.erase(out.begin());
        if (out.size() > 64) out.resize(64);
        return out;
    }

    bool ReadBytes(const fs::path& path, std::vector<uint8_t>* out) {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        out->assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        return true;
    }

    // ".png" / ".jpg" from the MIME type, else the magic bytes; "" if neither
    std::string ImageExtension(const ImportedImage& image) {
        if (image.mimeType == "image/png") return ".png";
        if (image.mimeType == "image/jpeg") return ".jpg";
        const std::vector<uint8_t>& b = image.bytes;
        if (b.size() >= 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') return ".png";
        if (b.size() >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return ".jpg";
        return "";
    }

    // Whether `path` is inside `root` (both made absolute and normalised)
    bool IsInside(const fs::path& root, const fs::path& path) {
        std::error_code error;
        const fs::path  r   = fs::weakly_canonical(root, error);
        const fs::path  p   = fs::weakly_canonical(path, error);
        const fs::path  rel = p.lexically_relative(r);
        return !rel.empty() && *rel.begin() != "..";
    }

    // How strict an image's usage is: a normal map can't also be colour
    int UsageRank(const TextureUsage usage) {
        switch (usage) {
            case TextureUsage::Normal: return 3;
            case TextureUsage::Data:   return 2;
            case TextureUsage::Color:  return 1;
        }
        return 0;
    }

    // ── Images ─────────────────────────────────────────────────────────────

    // The usage every image needs, from the slots that use it; images no
    // material uses are left out
    std::unordered_map<int32_t, TextureUsage> ImageUsages(const ImportedScene& scene,
                                                          std::vector<std::string>* warnings) {
        std::unordered_map<int32_t, TextureUsage> usages;
        auto use = [&](const int32_t image, const TextureUsage usage) {
            if (image < 0 || image >= static_cast<int32_t>(scene.images.size())) return;
            const auto it = usages.find(image);
            if (it == usages.end()) {
                usages.emplace(image, usage);
                return;
            }
            if (it->second == usage) return;
            const TextureUsage strictest = UsageRank(usage) > UsageRank(it->second) ? usage : it->second;
            warnings->push_back("image #" + std::to_string(image) + " is used both as " +
                                TextureUsageName(it->second) + " and as " + TextureUsageName(usage) +
                                " - imported as " + TextureUsageName(strictest));
            it->second = strictest;
        };
        for (const ImportedMaterial& m : scene.materials) {
            use(m.baseColorImage, TextureUsage::Color);
            use(m.emissiveImage, TextureUsage::Color);
            use(m.metallicRoughnessImage, TextureUsage::Data);
            use(m.occlusionImage, TextureUsage::Data);
            use(m.normalImage, TextureUsage::Normal);
        }
        return usages;
    }

    // Where image `index` lives as a texture source, writing it there if it
    // was embedded. Empty path: skipped (warned)
    fs::path ImageFile(const std::string& sourceRoot, const fs::path& model, const ImportedScene& scene,
                       const int32_t index, std::vector<std::string>* warnings) {
        const ImportedImage& image = scene.images[static_cast<size_t>(index)];
        const std::string    label =
            "image #" + std::to_string(index) + (image.name.empty() ? std::string() : " '" + image.name + "'");

        fs::path path;
        if (!image.uri.empty()) {
            path = (model.parent_path() / fs::path(image.uri)).lexically_normal();
            if (!IsInside(sourceRoot, path)) {
                warnings->push_back(label + ": '" + image.uri + "' is outside the asset folder - skipped");
                return {};
            }
            std::error_code error;
            if (!fs::exists(path, error)) {
                warnings->push_back(label + ": '" + image.uri + "' not found - skipped");
                return {};
            }
        } else {
            if (image.bytes.empty()) return {}; // the parser already warned
            const std::string extension = ImageExtension(image);
            if (extension.empty()) {
                warnings->push_back(label + ": not PNG or JPEG - skipped");
                return {};
            }
            // "<model>_textures/<name>.png": the image's name if it is unique
            // among the model's images, else its index
            std::string name = SafeName(image.name);
            for (size_t i = 0; i < scene.images.size() && !name.empty(); ++i)
                if (static_cast<int32_t>(i) != index && SafeName(scene.images[i].name) == name) name.clear();
            if (name.empty()) name = "image_" + std::to_string(index);

            const fs::path folder = model.parent_path() / (model.stem().string() + "_textures");
            path                  = folder / (name + extension);

            // Written when missing or when the model's copy changed: an
            // extracted image belongs to the import
            std::vector<uint8_t> existing;
            if (!ReadBytes(path, &existing) || existing != image.bytes) {
                std::error_code error;
                fs::create_directories(folder, error);
                if (!WriteFileAtomic(path.string().c_str(), image.bytes.data(), image.bytes.size())) {
                    warnings->push_back(label + ": could not write '" + path.generic_string() + "' - skipped");
                    return {};
                }
            }
        }

        AssetType type;
        if (!AssetTypeFromSourcePath(path.string().c_str(), &type) || type != AssetType::Texture) {
            warnings->push_back(label + ": '" + path.filename().string() + "' is not a texture format the cooker reads - skipped");
            return {};
        }
        return path;
    }

    // The texture's AssetID, creating its .meta (or, on a first import,
    // setting its usage); INVALID_ASSET when its .meta can't be used
    AssetID TextureId(const fs::path& path, const TextureUsage usage, const bool firstImport,
                      std::vector<std::string>* warnings) {
        const std::string metaPath = path.string() + ".meta";
        AssetMeta         meta;
        switch (ReadMeta(metaPath.c_str(), &meta)) {
            case MetaReadResult::Ok:
                if (meta.type != AssetType::Texture) {
                    warnings->push_back("'" + path.filename().string() + ".meta' is not a texture's - slot left empty");
                    return INVALID_ASSET;
                }
                if (firstImport && meta.usage != usage) {
                    meta.usage = usage;
                    if (!WriteMeta(metaPath.c_str(), meta))
                        warnings->push_back("could not set the usage in '" + path.filename().string() + ".meta'");
                }
                return meta.id;

            case MetaReadResult::NotFound:
                meta.id    = AssetID::Generate();
                meta.type  = AssetType::Texture;
                meta.usage = usage;
                if (!WriteMeta(metaPath.c_str(), meta)) {
                    warnings->push_back("could not create '" + path.filename().string() + ".meta' - slot left empty");
                    return INVALID_ASSET;
                }
                return meta.id;

            case MetaReadResult::Malformed:
            case MetaReadResult::UnsupportedVersion:
                warnings->push_back("'" + path.filename().string() + ".meta' can't be used - slot left empty");
                return INVALID_ASSET;
        }
        return INVALID_ASSET;
    }

    // ── Materials ──────────────────────────────────────────────────────────

    // A new .noxmat (and its .meta) for one material. INVALID_ASSET on failure
    AssetID CreateMaterial(const fs::path& model, const std::string& name, const MaterialData& data,
                           std::vector<std::string>* warnings) {
        const fs::path folder = model.parent_path() / (model.stem().string() + "_materials");
        std::error_code error;
        fs::create_directories(folder, error);

        // Never over an existing file, ours or not
        fs::path path = folder / (name + NOXMAT_SOURCE_EXTENSION);
        for (int n = 2; fs::exists(path, error) || fs::exists(path.string() + ".meta", error); ++n)
            path = folder / (name + "_" + std::to_string(n) + NOXMAT_SOURCE_EXTENSION);

        AssetMeta meta;
        meta.id   = AssetID::Generate();
        meta.type = AssetType::Material;
        const std::string text = WriteMaterialSource(data);
        if (!WriteFileAtomic(path.string().c_str(), text.data(), text.size()) ||
            !WriteMeta((path.string() + ".meta").c_str(), meta)) {
            warnings->push_back("could not create '" + path.generic_string() + "'");
            return INVALID_ASSET;
        }
        return meta.id;
    }
}

std::vector<std::string> ModelMaterialKeys(const ImportedScene& scene) {
    std::unordered_map<std::string, uint32_t> count;
    for (const ImportedMaterial& m : scene.materials)
        if (!m.name.empty()) ++count[m.name];

    std::vector<std::string> keys;
    keys.reserve(scene.materials.size());
    for (size_t i = 0; i < scene.materials.size(); ++i) {
        const std::string& name = scene.materials[i].name;
        keys.push_back(!name.empty() && count[name] == 1 ? "material:" + name : "material#" + std::to_string(i));
    }
    return keys;
}

MaterialData MaterialFromImported(const ImportedMaterial& m, const std::vector<AssetID>& textureIds,
                                  std::vector<std::string>* warnings) {
    auto texture = [&](const int32_t image) {
        return image >= 0 && image < static_cast<int32_t>(textureIds.size()) ? textureIds[static_cast<size_t>(image)]
                                                                            : INVALID_ASSET;
    };
    const std::string label = m.name.empty() ? std::string("a material") : "material '" + m.name + "'";

    MaterialData data;
    data.tint = PackRounded(LinearToSrgb(m.baseColor.x), LinearToSrgb(m.baseColor.y), LinearToSrgb(m.baseColor.z),
                            Clamp(m.baseColor.w, 0.f, 1.f, 1.f));
    data.texture                  = texture(m.baseColorImage);
    data.metallic                 = Clamp(m.metallic, 0.f, 1.f, 1.f);
    data.roughness                = Clamp(m.roughness, 0.f, 1.f, 1.f);
    data.metallicRoughnessTexture = texture(m.metallicRoughnessImage);
    data.normalTexture            = texture(m.normalImage);
    data.normalStrength           = Clamp(m.normalScale, 0.f, kMaxStrength, 1.f);
    data.occlusionTexture         = texture(m.occlusionImage);
    data.occlusionStrength        = Clamp(m.occlusionStrength, 0.f, 1.f, 1.f);
    data.emissiveTexture          = texture(m.emissiveImage);

    // Emissive: the colour's largest channel moves into the intensity, so the
    // colour fits RGBA8 and HDR factors (with emissive_strength) survive
    const float peak = std::max({Clamp(m.emissive.x, 0.f, kMaxEmissiveIntensity, 0.f),
                                 Clamp(m.emissive.y, 0.f, kMaxEmissiveIntensity, 0.f),
                                 Clamp(m.emissive.z, 0.f, kMaxEmissiveIntensity, 0.f)});
    if (peak > 0.f) {
        data.emissive = PackRounded(LinearToSrgb(m.emissive.x / peak), LinearToSrgb(m.emissive.y / peak),
                                    LinearToSrgb(m.emissive.z / peak), 1.f);
        data.emissiveIntensity = Clamp(peak * m.emissiveStrength, 0.f, kMaxEmissiveIntensity, 0.f);
    } else {
        data.emissive          = 0xFFFFFFFF;
        data.emissiveIntensity = 0.f;
    }

    switch (m.alphaMode) {
        case ImportedAlphaMode::Opaque: data.alphaMode = MaterialAlphaMode::Opaque; break;
        case ImportedAlphaMode::Mask:   data.alphaMode = MaterialAlphaMode::Mask; break;
        case ImportedAlphaMode::Blend:
            data.alphaMode = MaterialAlphaMode::Opaque;
            if (warnings) warnings->push_back(label + ": blended transparency isn't supported yet - imported as opaque");
            break;
    }
    data.alphaCutoff = Clamp(m.alphaCutoff, 0.f, 1.f, 0.5f);
    if (m.doubleSided && warnings) warnings->push_back(label + ": double-sided isn't supported - drawn one-sided");
    return data;
}

void ImportModelMaterials(const std::string& sourceRoot, const std::string& sourcePath, const ImportedScene& scene,
                          const bool firstImport, ModelMetaData* data, std::vector<std::string>* warnings) {
    if (!data || !warnings || !data->settings.importMaterials) return;
    const fs::path model = fs::path(sourcePath);

    // ── Textures ───────────────────────────────────────────────────────────
    std::vector<AssetID> textureIds(scene.images.size(), INVALID_ASSET);
    for (const auto& [image, usage] : ImageUsages(scene, warnings)) {
        const fs::path path = ImageFile(sourceRoot, model, scene, image, warnings);
        if (!path.empty()) textureIds[static_cast<size_t>(image)] = TextureId(path, usage, firstImport, warnings);
    }

    // ── Materials ──────────────────────────────────────────────────────────
    const std::vector<std::string> keys = ModelMaterialKeys(scene);
    std::vector<MaterialRef>       refs;
    refs.reserve(keys.size());
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto known = std::find_if(data->materials.begin(), data->materials.end(),
                                        [&](const MaterialRef& ref) { return ref.key == keys[i]; });
        if (known != data->materials.end()) {
            refs.push_back(*known); // the user's file now: never regenerated
            continue;
        }

        const ImportedMaterial& material = scene.materials[i];
        std::string             name     = SafeName(material.name);
        if (name.empty()) name = "material_" + std::to_string(i);

        const MaterialData contents = MaterialFromImported(material, textureIds, warnings);
        const AssetID      id       = CreateMaterial(model, name, contents, warnings);
        if (id.IsValid()) refs.push_back({keys[i], id});
    }
    data->materials = std::move(refs); // keys no longer in the file are dropped (their files stay)
}

std::vector<AssetID> ModelMaterialIds(const ImportedScene& scene, const ModelMetaData& data) {
    std::vector<AssetID> ids(scene.materials.size(), INVALID_ASSET);
    if (!data.settings.importMaterials) return ids;
    const std::vector<std::string> keys = ModelMaterialKeys(scene);
    for (size_t i = 0; i < keys.size(); ++i)
        for (const MaterialRef& ref : data.materials)
            if (ref.key == keys[i]) ids[i] = ref.id;
    return ids;
}