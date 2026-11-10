#include "model_anim.hpp"
#include "anim_cook.hpp"
#include "log.hpp"

#include <algorithm>
#include <cstring>

namespace {

    bool IsImportedSkin(const ImportedSkin& skin) {
        return !skin.joints.empty() && skin.joints.size() <= NOX_SKEL_MAX_JOINTS;
    }

    const ImportedSkin* FindSkin(const ImportedScene& scene, const std::string& key, int32_t* index = nullptr) {
        for (size_t s = 0; s < scene.skins.size(); ++s)
            if (scene.skins[s].key == key && IsImportedSkin(scene.skins[s])) {
                if (index) *index = static_cast<int32_t>(s);
                return &scene.skins[s];
            }
        return nullptr;
    }

    const ImportedAnimation* FindAnimation(const ImportedScene& scene, const std::string& key) {
        for (const ImportedAnimation& animation : scene.animations)
            if (animation.key == key) return &animation;
        return nullptr;
    }

    // The skin a clip is cooked for, if that skin is imported; -1 otherwise
    int32_t ImportedClipSkin(const ImportedScene& scene, const ImportedAnimation& animation) {
        const int32_t skin = ClipSkin(scene, animation);
        return skin >= 0 && IsImportedSkin(scene.skins[static_cast<size_t>(skin)]) ? skin : -1;
    }

    std::string Named(const std::string& name, const char* kind, const size_t index) {
        return name.empty() ? std::string(kind) + " #" + std::to_string(index) : std::string(kind) + " '" + name + "'";
    }
}

std::vector<std::string> ModelSkeletonKeys(const ImportedScene& scene, std::vector<std::string>* warnings) {
    std::vector<std::string> keys;
    for (size_t s = 0; s < scene.skins.size(); ++s) {
        const ImportedSkin& skin = scene.skins[s];
        if (IsImportedSkin(skin)) {
            keys.push_back(skin.key);
        } else if (warnings && !skin.joints.empty()) {
            warnings->push_back(Named(skin.name, "skin", s) + " has " + std::to_string(skin.joints.size()) +
                                " joints, at most " + std::to_string(NOX_SKEL_MAX_JOINTS) +
                                " are supported - not imported, its meshes stay static");
        }
    }
    return keys;
}

std::vector<std::string> ModelClipKeys(const ImportedScene& scene, std::vector<std::string>* warnings) {
    std::vector<std::string> keys;
    for (size_t a = 0; a < scene.animations.size(); ++a) {
        const ImportedAnimation& animation = scene.animations[a];
        if (ImportedClipSkin(scene, animation) >= 0) keys.push_back(animation.key);
        else if (warnings)
            warnings->push_back(Named(animation.name, "animation", a) +
                                " animates no imported skeleton's joints - not imported");
    }
    return keys;
}

std::vector<SubAssetEntry> ImportModelAnimation(const ImportedScene& scene, const std::vector<SubAssetEntry>& existing,
                                                std::vector<std::string>* warnings) {
    std::vector<SubAssetEntry> entries = SyncSubAssets(existing, ModelSkeletonKeys(scene, warnings), AssetType::Skeleton);
    const std::vector<SubAssetEntry> clips =
        SyncSubAssets(existing, ModelClipKeys(scene, warnings), AssetType::AnimationClip);
    entries.insert(entries.end(), clips.begin(), clips.end());
    return entries;
}

std::vector<NoxAnimNotify> BuildClipNotifies(const ClipSettings* settings, const float duration,
                                             std::vector<std::string>* warnings) {
    std::vector<NoxAnimNotify> notifies;
    if (!settings) return notifies;
    const float end = duration > 0.f ? duration : 0.f;
    for (const ClipNotify& notify : settings->notifies) {
        std::string why;
        if (!IsValidClipNotify(notify, &why)) {
            if (warnings) warnings->push_back("notify '" + notify.name + "' of '" + settings->key + "' skipped: " + why);
            continue;
        }
        NoxAnimNotify out{};
        out.time     = std::clamp(notify.time, 0.f, end);
        out.nameHash = NoxNotifyHash(notify.name.c_str());
        std::memcpy(out.name, notify.name.data(), notify.name.size()); // < NOX_NOTIFY_NAME_SIZE: NUL stays
        notifies.push_back(out);
    }
    std::stable_sort(notifies.begin(), notifies.end(),
                     [](const NoxAnimNotify& a, const NoxAnimNotify& b) { return a.time < b.time; });
    return notifies;
}

bool CookModelSkeleton(const ImportedScene& scene, const ModelMetaData& data, const SubAssetEntry& entry,
                       const char* label, const char* dst) {
    const ImportedSkin* skin = FindSkin(scene, entry.key);
    if (!skin) {
        Log::Error("[cooker] '{}': no such skeleton in the file any more", label);
        return false;
    }
    SkeletonData skeleton;
    std::string  error;
    if (!BuildSkeleton(*skin, data.settings.scale, &skeleton, &error)) {
        Log::Error("[cooker] '{}': {}", label, error);
        return false;
    }
    if (!WriteNoxSkel(dst, entry.id, skeleton)) {
        Log::Error("[cooker] failed to write '{}'", dst);
        return false;
    }
    Log::Info("[cooker] {} -> {} ({} joints)", label, dst, skeleton.joints.size());
    return true;
}

bool CookModelClip(const ImportedScene& scene, const ModelMetaData& data, const SubAssetEntry& entry,
                   const char* label, const char* dst) {
    const ImportedAnimation* animation = FindAnimation(scene, entry.key);
    const int32_t            skinIndex = animation ? ImportedClipSkin(scene, *animation) : -1;
    if (skinIndex < 0) {
        Log::Error("[cooker] '{}': no such animation (or its skeleton) in the file any more", label);
        return false;
    }
    const ImportedSkin&  skin          = scene.skins[static_cast<size_t>(skinIndex)];
    const SubAssetEntry* skeletonEntry = data.Find(skin.key);
    if (!skeletonEntry || skeletonEntry->type != AssetType::Skeleton) {
        Log::Error("[cooker] '{}': its skeleton '{}' is not a sub-asset of the model", label, skin.key);
        return false;
    }

    SkeletonData skeleton;
    ClipData     clip;
    std::string  error;
    if (!BuildSkeleton(skin, data.settings.scale, &skeleton, &error) ||
        !ResampleClip(*animation, skin, data.settings.scale, &clip, &error)) {
        Log::Error("[cooker] '{}': {}", label, error);
        return false;
    }

    // Bounds over every mesh this skeleton skins (D11)
    std::vector<const ImportedMesh*> meshes;
    for (const ImportedMesh& mesh : scene.meshes)
        if (mesh.skin == skinIndex) meshes.push_back(&mesh);
    ComputeClipBounds(skeleton, meshes, data.settings.scale, &clip);

    std::vector<std::string>         warnings;
    const std::vector<NoxAnimNotify> notifies = BuildClipNotifies(data.FindClip(entry.key), clip.duration, &warnings);
    for (const std::string& warning : warnings) Log::Warning("[cooker] '{}': {}", label, warning);

    if (!WriteNoxAnim(dst, entry.id, skeletonEntry->id, clip, notifies)) {
        Log::Error("[cooker] failed to write '{}'", dst);
        return false;
    }
    Log::Info("[cooker] {} -> {} ({} frames, {:.2f} s, {} joints, {} notifies)", label, dst, clip.frameCount,
              clip.duration, clip.jointCount, notifies.size());
    return true;
}