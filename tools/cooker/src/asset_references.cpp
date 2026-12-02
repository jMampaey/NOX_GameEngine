#include "asset_references.hpp"
#include "file_utils.hpp"
#include "model_meta.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <deque>
#include <initializer_list>
#include <unordered_map>
#include <unordered_set>

namespace {

constexpr size_t kMaxMaterialSize = 1024u * 1024u;

// UUIDs as lower-case text: a hashable key without needing std::hash<AssetID>
std::string Key(const AssetID& id) {
    char text[AssetID::kStringSize];
    id.ToString(text, sizeof(text));
    std::string key = text;
    std::transform(key.begin(), key.end(), key.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return key;
}

// A JSON string that is a valid (non-zero) UUID
bool AsAssetID(const nlohmann::json& value, AssetID* out) {
    if (!value.is_string()) return false;
    const std::string& text = value.get_ref<const std::string&>();
    if (text.size() + 1 != static_cast<size_t>(AssetID::kStringSize)) return false; // cheap reject before parsing
    AssetID id;
    if (!AssetID::FromString(text.c_str(), &id) || !id.IsValid()) return false;
    *out = id;
    return true;
}

std::string Display(const std::string& path, const std::string& root) {
    if (root.empty() || path.size() <= root.size() || path.compare(0, root.size(), root) != 0) return path;
    size_t start = root.size();
    while (start < path.size() && (path[start] == '/' || path[start] == '\\')) ++start;
    return path.substr(start);
}

struct Reference {
    AssetID     id;
    std::string from; // where it was found, for messages
};

// Every UUID string under `value`, with its field path ("components.nox.Mesh.mesh")
void CollectUuids(const nlohmann::json& value, const std::string& field, const std::string& where,
                  const std::unordered_set<std::string>& entities, std::vector<Reference>& out) {
    if (value.is_object()) {
        for (auto it = value.begin(); it != value.end(); ++it)
            CollectUuids(it.value(), field.empty() ? it.key() : field + "." + it.key(), where, entities, out);
    } else if (value.is_array()) {
        for (size_t i = 0; i < value.size(); ++i)
            CollectUuids(value[i], field + "[" + std::to_string(i) + "]", where, entities, out);
    } else {
        AssetID id;
        if (AsAssetID(value, &id) && !entities.contains(Key(id))) out.push_back({id, where + " " + field});
    }
}

// A scene's references. A scene that isn't JSON has none: IsPackagableScene
// has already refused it.
void CollectSceneReferences(const SceneFile& scene, std::vector<Reference>& out) {
    const nlohmann::json root = nlohmann::json::parse(scene.text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) return;

    const auto entities = root.find("entities");
    std::unordered_set<std::string> entityIds;
    if (entities != root.end() && entities->is_array())
        for (const nlohmann::json& entity : *entities) {
            AssetID id;
            if (const auto uuid = entity.find("uuid"); entity.is_object() && uuid != entity.end() &&
                                                       AsAssetID(*uuid, &id))
                entityIds.insert(Key(id));
        }

    for (auto it = root.begin(); it != root.end(); ++it) {
        if (it.key() != "entities") {
            CollectUuids(it.value(), it.key(), scene.name + ":", entityIds, out);
            continue;
        }
        if (!it->is_array()) continue;
        for (const nlohmann::json& entity : *it) {
            if (!entity.is_object()) continue;
            std::string name = "?";
            if (const auto n = entity.find("name"); n != entity.end() && n->is_string()) name = *n;
            const std::string where = scene.name + ": entity '" + name + "'";
            for (auto field = entity.begin(); field != entity.end(); ++field)
                if (field.key() != "uuid") CollectUuids(field.value(), field.key(), where, entityIds, out);
        }
    }
}

// What a source needs besides itself: a material's textures, a model's
// remapped materials. Unreadable files have none (their cook fails and says why).
std::vector<AssetID> Dependencies(const CookSource& source) {
    std::vector<AssetID> out;
    if (source.meta.type == AssetType::Material) {
        std::string    text;
        MaterialSource material;
        if (ReadWholeFile(source.path.c_str(), &text, kMaxMaterialSize) &&
            ParseMaterialSource(text, &material, nullptr))
            for (const AssetID& id : {material.texture, material.metallicRoughnessTexture, material.normalTexture,
                                      material.occlusionTexture, material.emissiveTexture})
                if (id.IsValid()) out.push_back(id);
    } else if (source.meta.type == AssetType::Model) {
        char          metaPath[1024];
        ModelMetaData model;
        if (MakeMetaPath(metaPath, sizeof(metaPath), source.path.c_str()) &&
            ReadModelMeta(metaPath, &model) == SubAssetReadResult::Ok)
            for (const MaterialRef& remap : model.materialRemap)
                if (remap.id.IsValid()) out.push_back(remap.id);
    }
    return out;
}

} // namespace

AssetReferenceResult CollectReferencedSources(const std::vector<CookSource>& sources,
                                              const std::vector<SceneFile>& scenes, const std::string& displayRoot) {
    // UUID → the source that cooks it: an asset's own UUID, and for a model
    // every sub-asset's UUID too
    std::unordered_map<std::string, size_t> owner;
    for (size_t i = 0; i < sources.size(); ++i) {
        owner.emplace(Key(sources[i].meta.id), i);
        if (sources[i].meta.type != AssetType::Model) continue;
        char          metaPath[1024];
        ModelMetaData model;
        if (MakeMetaPath(metaPath, sizeof(metaPath), sources[i].path.c_str()) &&
            ReadModelMeta(metaPath, &model) == SubAssetReadResult::Ok)
            for (const SubAssetEntry& sub : model.subAssets) owner.emplace(Key(sub.id), i);
    }

    std::deque<Reference> queue;
    {
        std::vector<Reference> fromScenes;
        for (const SceneFile& scene : scenes) CollectSceneReferences(scene, fromScenes);
        queue.assign(fromScenes.begin(), fromScenes.end());
    }

    AssetReferenceResult       result;
    std::vector<std::string>   firstReferrer(sources.size());
    std::vector<bool>          marked(sources.size(), false);
    std::unordered_set<std::string> reportedMissing; // "<where>|<uuid>": once each

    while (!queue.empty()) {
        Reference ref = std::move(queue.front());
        queue.pop_front();

        const std::string key = Key(ref.id);
        const auto        it  = owner.find(key);
        if (it == owner.end()) {
            if (reportedMissing.insert(ref.from + "|" + key).second)
                result.missing.push_back(ref.from + ": " + key + " is not an asset (deleted, or its .meta changed)");
            continue;
        }
        const size_t index = it->second;
        if (marked[index]) continue;
        marked[index]        = true;
        firstReferrer[index] = ref.from;

        const std::string self = Display(sources[index].path, displayRoot);
        for (const AssetID& dependency : Dependencies(sources[index])) queue.push_back({dependency, self});
    }

    for (size_t i = 0; i < sources.size(); ++i)
        if (marked[i]) {
            result.needed.push_back(i);
            result.neededBy.push_back(firstReferrer[i]);
        }
    return result;
}