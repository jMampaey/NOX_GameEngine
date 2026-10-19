#include "material_migration.hpp"
#include "component_registry.hpp"
#include "log.hpp"
#include "reflection.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace {
    std::string Lowercase(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // Every field, not just texture and tint: an existing asset with the same
    // base colour but, say, a normal map or another roughness is a different
    // material, and an old table entry (which only had texture and tint) must
    // not be pointed at it
    bool SameMaterial(const MaterialSource& a, const MaterialSource& b) { return a == b; }
}

std::string MaterialFileStem(const std::string& name) {
    std::string stem;
    for (const char c : name) {
        const bool forbidden = std::strchr("\\/:*?\"<>|", c) != nullptr || static_cast<unsigned char>(c) < 32;
        stem += forbidden ? '_' : c;
    }
    const size_t first = stem.find_first_not_of(" .");
    if (first == std::string::npos) return "Material";
    const size_t last = stem.find_last_not_of(" .");
    return stem.substr(first, last - first + 1);
}

MaterialMigrationPlan PlanMaterialMigration(const SceneSerializer::LegacyMaterials& legacy,
                                            const std::vector<ExistingMaterial>& existing,
                                            const std::string& folder,
                                            const std::function<bool(const std::string&)>& isTaken,
                                            const std::function<AssetID()>& newId) {
    MaterialMigrationPlan plan;
    std::vector<std::string> plannedPaths; // lowercase

    auto freePath = [&](const std::string& stem) {
        for (uint32_t n = 0;; ++n) {
            const std::string name = n == 0 ? stem : stem + " (" + std::to_string(n) + ")";
            const std::string path = (folder.empty() ? "" : folder + "/") + name + NOXMAT_SOURCE_EXTENSION;
            const bool planned =
                std::find(plannedPaths.begin(), plannedPaths.end(), Lowercase(path)) != plannedPaths.end();
            if ((!planned && !(isTaken && isTaken(path))) || n >= 10000) {
                plannedPaths.push_back(Lowercase(path));
                return path;
            }
        }
    };

    for (const SceneSerializer::LegacyMaterials::Material& entry : legacy.materials) {
        MaterialSource data; // the PBR fields keep their defaults: old materials had none
        data.texture = entry.texture;
        data.tint    = entry.tint;

        // 1. An existing material asset that looks the same
        const auto match = std::find_if(existing.begin(), existing.end(),
                                        [&](const ExistingMaterial& e) { return SameMaterial(e.data, data); });
        if (match != existing.end()) {
            plan.assetForEntry.push_back(match->id);
            ++plan.reused;
            continue;
        }

        // 2. An earlier entry of this table that becomes the same new material
        const auto earlier = std::find_if(plan.create.begin(), plan.create.end(),
                                          [&](const MaterialMigrationPlan::NewMaterial& m) {
                                              return SameMaterial(m.data, data);
                                          });
        if (earlier != plan.create.end()) {
            plan.assetForEntry.push_back(earlier->id);
            continue;
        }

        // 3. A new asset, named after the old material
        MaterialMigrationPlan::NewMaterial created;
        created.path = freePath(MaterialFileStem(entry.name));
        created.id   = newId();
        created.data = data;
        plan.assetForEntry.push_back(created.id);
        plan.create.push_back(std::move(created));
    }
    return plan;
}

uint32_t ApplyMaterialMigration(IScene* scene, const SceneSerializer::LegacyMaterials& legacy,
                                const MaterialMigrationPlan& plan) {
    if (!scene) return 0;
    const ComponentRegistry* registry = scene->GetComponentRegistry();
    if (!registry) return 0;

    uint32_t filled = 0;
    for (const SceneSerializer::LegacyMaterials::Reference& ref : legacy.references) {
        if (ref.materialIndex >= plan.assetForEntry.size()) continue;

        const ComponentInfo* info  = registry->Find(ref.component.c_str());
        void*                value = info ? scene->GetComponentData(ref.entity, info->id, info->size) : nullptr;
        if (!value) {
            Log::Warning("Material migration: '{}' is no longer on the entity - reference skipped", ref.component);
            continue;
        }

        // The field must still be a material AssetID at that offset
        const FieldInfo* field = nullptr;
        for (uint32_t f = 0; f < info->fieldCount; ++f)
            if (info->fields[f].offset == ref.fieldOffset) field = &info->fields[f];
        if (!field || field->type != FieldType::AssetID || field->assetType != AssetType::Material) {
            Log::Warning("Material migration: {} has no material field at offset {} - reference skipped",
                         ref.component, ref.fieldOffset);
            continue;
        }

        const AssetID id = plan.assetForEntry[ref.materialIndex];
        std::memcpy(FieldPtr(*field, value), &id, sizeof(AssetID));
        ++filled;
    }
    return filled;
}