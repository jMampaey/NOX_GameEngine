#include "model_import.hpp"
#include "cooker.hpp"
#include "file_utils.hpp"
#include "gltf_parser.hpp"
#include "model_anim.hpp"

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

    // The texture file a URI image names, next to the model. Empty: skipped (warned)
    fs::path UriImageFile(const std::string& sourceRoot, const fs::path& model, const ImportedScene& scene,
                          const int32_t index, std::vector<std::string>* warnings) {
        const ImportedImage& image = scene.images[static_cast<size_t>(index)];
        const std::string    label =
            "image #" + std::to_string(index) + (image.name.empty() ? std::string() : " '" + image.name + "'");

        const fs::path path = (model.parent_path() / fs::path(image.uri)).lexically_normal();
        if (!IsInside(sourceRoot, path)) {
            warnings->push_back(label + ": '" + image.uri + "' is outside the asset folder - skipped");
            return {};
        }
        std::error_code error;
        if (!fs::exists(path, error)) {
            warnings->push_back(label + ": '" + image.uri + "' not found - skipped");
            return {};
        }
        AssetType type;
        if (!AssetTypeFromSourcePath(path.string().c_str(), &type) || type != AssetType::Texture) {
            warnings->push_back(label + ": '" + path.filename().string() +
                                "' is not a texture format the cooker reads - skipped");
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

    // Whether image `index` is embedded and decodable (and so can be a sub-asset)
    bool IsEmbeddedImage(const ImportedScene& scene, const size_t index) {
        const ImportedImage& image = scene.images[index];
        return image.uri.empty() && !image.bytes.empty() && !ImageExtension(image).empty();
    }

    // E6: a label for every image whose key says little — an unnamed image,
    // keyed by index — from the first material slot that uses it:
    // "Wood · normal", "material 2 · base colour". "" for the others.
    std::vector<std::string> ImageLabels(const ImportedScene& scene) {
        std::vector<std::string> labels(scene.images.size());
        for (size_t m = 0; m < scene.materials.size(); ++m) {
            const ImportedMaterial& material = scene.materials[m];
            const std::string       name =
                material.name.empty() ? "material " + std::to_string(m) : material.name;
            const struct {
                int32_t     image;
                const char* slot;
            } slots[] = {{material.baseColorImage, "base colour"},
                         {material.metallicRoughnessImage, "metallic-roughness"},
                         {material.normalImage, "normal"},
                         {material.occlusionImage, "occlusion"},
                         {material.emissiveImage, "emissive"}};
            for (const auto& slot : slots) {
                if (slot.image < 0 || slot.image >= static_cast<int32_t>(labels.size())) continue;
                std::string& label = labels[static_cast<size_t>(slot.image)];
                if (label.empty() && scene.images[static_cast<size_t>(slot.image)].name.empty())
                    label = name + " \xC2\xB7 " + slot.slot; // U+00B7 middle dot
            }
        }
        return labels;
    }

    template <typename List>
    int32_t IndexOfKey(const List& keys, const std::string& key) {
        for (size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == key) return static_cast<int32_t>(i);
        return -1;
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

std::vector<std::string> ModelTextureKeys(const ImportedScene& scene) {
    // Which images a material uses: only those become sub-assets
    std::vector<bool> used(scene.images.size(), false);
    auto use = [&](const int32_t image) {
        if (image >= 0 && image < static_cast<int32_t>(used.size())) used[static_cast<size_t>(image)] = true;
    };
    for (const ImportedMaterial& m : scene.materials) {
        use(m.baseColorImage);
        use(m.metallicRoughnessImage);
        use(m.normalImage);
        use(m.occlusionImage);
        use(m.emissiveImage);
    }

    std::unordered_map<std::string, uint32_t> count;
    for (size_t i = 0; i < scene.images.size(); ++i)
        if (used[i] && IsEmbeddedImage(scene, i) && !scene.images[i].name.empty()) ++count[scene.images[i].name];

    std::vector<std::string> keys(scene.images.size());
    for (size_t i = 0; i < scene.images.size(); ++i) {
        if (!used[i] || !IsEmbeddedImage(scene, i)) continue;
        const std::string& name = scene.images[i].name;
        keys[i] = !name.empty() && count[name] == 1 ? "texture:" + name : "texture#" + std::to_string(i);
    }
    return keys;
}

void ImportModel(const std::string& sourceRoot, const std::string& sourcePath, const ImportedScene& scene,
                 const bool firstImport, ModelMetaData* data, std::vector<std::string>* warnings) {
    if (!data || !warnings) return;
    const fs::path model = fs::path(sourcePath);
    data->importVersion  = kModelImportVersion;

    // ── Meshes ─────────────────────────────────────────────────────────────
    std::vector<std::string> meshKeys;
    for (const ImportedMesh& mesh : scene.meshes)
        if (!mesh.primitives.empty()) meshKeys.push_back(mesh.key);
    std::vector<SubAssetEntry> subAssets = SyncSubAssets(data->subAssets, meshKeys, AssetType::Mesh);

    // ── Skeletons and clips (model_anim.hpp): with or without materials ────
    const std::vector<SubAssetEntry> animation = ImportModelAnimation(scene, data->subAssets, warnings);
    subAssets.insert(subAssets.end(), animation.begin(), animation.end());

    if (!data->settings.importMaterials) {
        // No new textures or materials, and the meshes use none of them
        // (ModelMaterialIds). Ones imported before stay listed, so their UUIDs
        // — and everything that refers to them, extracted materials and the
        // remap included — survive turning the setting off and on again.
        for (const SubAssetEntry& entry : data->subAssets)
            if (entry.type == AssetType::Texture || entry.type == AssetType::Material) subAssets.push_back(entry);
        data->subAssets = std::move(subAssets);
        return;
    }

    // ── Textures ───────────────────────────────────────────────────────────
    const std::unordered_map<int32_t, TextureUsage> usages      = ImageUsages(scene, warnings);
    const std::vector<std::string>                  textureKeys = ModelTextureKeys(scene);

    std::vector<std::string> embeddedKeys;
    for (const std::string& key : textureKeys)
        if (!key.empty()) embeddedKeys.push_back(key);
    std::vector<SubAssetEntry> textures = SyncSubAssets(data->subAssets, embeddedKeys, AssetType::Texture);
    const std::vector<std::string> labels = ImageLabels(scene);
    for (SubAssetEntry& entry : textures) {
        const int32_t image = IndexOfKey(textureKeys, entry.key);
        entry.label         = image >= 0 ? labels[static_cast<size_t>(image)] : std::string(); // follows the file
        if (data->Find(entry.key)) continue; // known: its usage is the user's
        const auto usage = usages.find(image);
        if (usage != usages.end()) entry.usage = usage->second;
    }

    for (const auto& [image, usage] : usages) {
        const ImportedImage& img = scene.images[static_cast<size_t>(image)];
        if (!img.uri.empty()) {
            const fs::path path = UriImageFile(sourceRoot, model, scene, image, warnings);
            if (!path.empty()) TextureId(path, usage, firstImport, warnings);
        } else if (textureKeys[static_cast<size_t>(image)].empty() && !img.bytes.empty()) {
            warnings->push_back("image #" + std::to_string(image) +
                                (img.name.empty() ? std::string() : " '" + img.name + "'") +
                                ": not PNG or JPEG - skipped");
        }
    }

    // ── Materials ──────────────────────────────────────────────────────────
    const std::vector<std::string> materialKeys = ModelMaterialKeys(scene);
    std::vector<SubAssetEntry> materials = SyncSubAssets(data->subAssets, materialKeys, AssetType::Material);
    for (const ImportedMaterial& material : scene.materials)
        MaterialFromImported(material, {}, warnings); // only for its warnings, once per import

    // Remap entries whose material left the file go; the files stay
    std::vector<MaterialRef> remap;
    for (const MaterialRef& ref : data->materialRemap)
        if (IndexOfKey(materialKeys, ref.key) >= 0) remap.push_back(ref);

    subAssets.insert(subAssets.end(), textures.begin(), textures.end());
    subAssets.insert(subAssets.end(), materials.begin(), materials.end());
    data->subAssets     = std::move(subAssets);
    data->materialRemap = std::move(remap);
}

std::vector<AssetID> ModelTextureIds(const std::string& sourcePath, const ImportedScene& scene,
                                     const ModelMetaData& data) {
    std::vector<AssetID> ids(scene.images.size(), INVALID_ASSET);
    if (!data.settings.importMaterials) return ids;

    const std::vector<std::string> keys  = ModelTextureKeys(scene);
    const fs::path                 model = fs::path(sourcePath);
    for (size_t i = 0; i < scene.images.size(); ++i) {
        if (!keys[i].empty()) {
            const SubAssetEntry* entry = data.Find(keys[i]);
            if (entry && entry->type == AssetType::Texture) ids[i] = entry->id;
            continue;
        }
        if (scene.images[i].uri.empty()) continue;

        // A URI image: the texture next to the model, by its .meta (made on import)
        const fs::path path = (model.parent_path() / fs::path(scene.images[i].uri)).lexically_normal();
        AssetMeta      meta;
        if (ReadMeta((path.string() + ".meta").c_str(), &meta) == MetaReadResult::Ok && meta.type == AssetType::Texture)
            ids[i] = meta.id;
    }
    return ids;
}

std::vector<AssetID> ModelMaterialIds(const ImportedScene& scene, const ModelMetaData& data) {
    std::vector<AssetID> ids(scene.materials.size(), INVALID_ASSET);
    if (!data.settings.importMaterials) return ids;

    const std::vector<std::string> keys = ModelMaterialKeys(scene);
    for (size_t i = 0; i < keys.size(); ++i) {
        const auto remapped = std::find_if(data.materialRemap.begin(), data.materialRemap.end(),
                                           [&](const MaterialRef& ref) { return ref.key == keys[i]; });
        if (remapped != data.materialRemap.end()) {
            ids[i] = remapped->id;
            continue;
        }
        const SubAssetEntry* entry = data.Find(keys[i]);
        if (entry && entry->type == AssetType::Material) ids[i] = entry->id;
    }
    return ids;
}

bool BuildModelMaterial(const std::string& sourcePath, const ImportedScene& scene, const ModelMetaData& data,
                        const std::string& key, MaterialData* out) {
    if (!out) return false;
    const int32_t index = IndexOfKey(ModelMaterialKeys(scene), key);
    if (index < 0) return false;
    *out = MaterialFromImported(scene.materials[static_cast<size_t>(index)], ModelTextureIds(sourcePath, scene, data));
    return true;
}

const ImportedImage* FindModelImage(const ImportedScene& scene, const std::string& key) {
    const int32_t index = IndexOfKey(ModelTextureKeys(scene), key);
    return index < 0 ? nullptr : &scene.images[static_cast<size_t>(index)];
}

// ── Extract Materials ──────────────────────────────────────────────────────

namespace {
    // A file-name-safe version of a material name: letters, digits, '-', '_',
    // '.' and spaces kept, anything else '_'; no leading or trailing dots or
    // spaces (Windows refuses those at the end); at most 64 characters
    std::string SafeFileName(const std::string& name) {
        std::string out;
        for (const char c : name) {
            const auto u    = static_cast<unsigned char>(c);
            const bool keep = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || c == '-' ||
                              c == '_' || c == '.' || c == ' ';
            out += keep ? c : '_';
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
        while (!out.empty() && (out.front() == ' ' || out.front() == '.')) out.erase(out.begin());
        if (out.size() > 64) out.resize(64);
        return out;
    }

    bool Refuse(std::string* reason, std::string why) {
        if (reason) *reason = std::move(why);
        return false;
    }

    std::string JoinPath(const std::string& folder, const std::string& name) {
        return folder.empty() ? name : folder + "/" + name;
    }
}

bool ExtractModelMaterials(const std::string& sourceRoot, const std::string& modelRelative,
                           const std::string& folderRelative, const std::vector<std::string>& keys,
                           std::vector<ExtractedMaterial>* out, std::string* reason) {
    if (out) out->clear();
    const fs::path    root     = fs::path(sourceRoot);
    const std::string source   = (root / modelRelative).string();
    const std::string metaPath = source + ".meta";

    ModelMetaData data;
    std::string   error;
    if (ReadModelMeta(metaPath.c_str(), &data, &error) != SubAssetReadResult::Ok)
        return Refuse(reason, "the model's .meta can't be read" + (error.empty() ? std::string() : ": " + error));
    if (!data.settings.importMaterials) return Refuse(reason, "the model's materials aren't imported (importMaterials is off)");

    ImportedScene scene;
    if (!ParseGltfFile(source.c_str(), &scene, &error)) return Refuse(reason, "cannot read the model: " + error);

    // Which materials: the asked keys, or every one not remapped yet
    const std::vector<std::string> materialKeys = ModelMaterialKeys(scene);
    auto remapped = [&](const std::string& key) {
        return std::any_of(data.materialRemap.begin(), data.materialRemap.end(),
                           [&](const MaterialRef& ref) { return ref.key == key; });
    };
    std::vector<std::string> wanted = keys.empty() ? materialKeys : keys;
    for (const std::string& key : wanted)
        if (IndexOfKey(materialKeys, key) < 0) return Refuse(reason, "the model has no material '" + key + "'");
    std::erase_if(wanted, remapped);
    if (wanted.empty()) return Refuse(reason, "every material is already extracted");

    std::error_code fsError;
    const fs::path  folder = folderRelative.empty() ? root : root / folderRelative;
    fs::create_directories(folder, fsError);
    if (fsError) return Refuse(reason, "cannot create the folder: " + fsError.message());

    std::vector<ExtractedMaterial> written;
    for (const std::string& key : wanted) {
        const int32_t index = IndexOfKey(materialKeys, key);
        MaterialData  material;
        if (!BuildModelMaterial(source, scene, data, key, &material)) continue; // can't happen: the key was checked

        std::string stem = SafeFileName(scene.materials[static_cast<size_t>(index)].name);
        if (stem.empty()) stem = "material_" + std::to_string(index);

        // Never over an existing file (or a .meta that would give it an old identity)
        std::string name = stem + NOXMAT_SOURCE_EXTENSION;
        for (int n = 2; fs::exists(folder / name, fsError) || fs::exists(folder / (name + ".meta"), fsError); ++n)
            name = stem + "_" + std::to_string(n) + NOXMAT_SOURCE_EXTENSION;

        // The .meta first: a scan between the two writes adopts its UUID
        const fs::path path = folder / name;
        AssetMeta      meta;
        meta.id   = AssetID::Generate();
        meta.type = AssetType::Material;
        if (!WriteMeta((path.string() + ".meta").c_str(), meta)) {
            error = "could not write '" + name + ".meta'";
            break;
        }
        const std::string text = WriteMaterialSource(material);
        if (!WriteFileAtomic(path.string().c_str(), text.data(), text.size())) {
            fs::remove(path.string() + ".meta", fsError); // no source: the .meta would be an orphan
            error = "could not write '" + name + "'";
            break;
        }
        written.push_back({key, JoinPath(folderRelative, name), meta.id});
    }
    if (written.empty()) return Refuse(reason, error.empty() ? std::string("nothing was written") : error);

    // The remap last: only to files that exist
    for (const ExtractedMaterial& material : written) data.materialRemap.push_back({material.key, material.id});
    if (!WriteModelMetaWithRemap(metaPath.c_str(), data.container, data.materialRemap)) {
        if (out) *out = written;
        return Refuse(reason, "the materials were written, but the model's .meta couldn't be updated");
    }
    if (out) *out = std::move(written);
    if (!error.empty() && reason) *reason = error; // some written, then a failure: say so
    return true;
}

bool UseEmbeddedMaterial(const std::string& sourceRoot, const std::string& modelRelative, const std::string& key,
                         std::string* reason) {
    const std::string metaPath = (fs::path(sourceRoot) / modelRelative).string() + ".meta";
    ModelMetaData     data;
    if (ReadModelMeta(metaPath.c_str(), &data) != SubAssetReadResult::Ok)
        return Refuse(reason, "the model's .meta can't be read");
    const size_t before = data.materialRemap.size();
    std::erase_if(data.materialRemap, [&](const MaterialRef& ref) { return ref.key == key; });
    if (data.materialRemap.size() == before) return Refuse(reason, "'" + key + "' isn't extracted");
    if (!WriteModelMetaWithRemap(metaPath.c_str(), data.container, data.materialRemap))
        return Refuse(reason, "could not write the model's .meta");
    return true;
}