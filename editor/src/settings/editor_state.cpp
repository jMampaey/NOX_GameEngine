#include "editor_state.hpp"
#include "editor_camera.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

namespace {

struct Slot {
    char* scene;
    vec3* position;
    vec3* angles;
};

// Slot i of the history, found by field name (scene3, position3, angles3)
Slot SlotAt(const SettingsRegistry& settings, const uint32_t i) {
    const SettingsEntry* entry = settings.Find(ComponentID<EditorCameraHistory>());
    if (!entry) return {};
    char name[16];
    auto field = [&](const char* prefix) -> void* {
        std::snprintf(name, sizeof(name), "%s%u", prefix, i);
        const FieldInfo* info = FindField(*entry->info, name);
        return info ? FieldPtr(*info, entry->value) : nullptr;
    };
    return {static_cast<char*>(field("scene")), static_cast<vec3*>(field("position")),
            static_cast<vec3*>(field("angles"))};
}

void CopyText(char* dst, const std::string& text) {
    std::memset(dst, 0, kMaxPath);
    if (text.size() < kMaxPath) std::memcpy(dst, text.data(), text.size());
}

} // namespace

namespace EditorState {

std::string NormalizePath(const std::string& path) {
    if (path.empty()) return {};
    std::error_code error;
    std::filesystem::path p = std::filesystem::absolute(std::filesystem::path(path), error);
    if (error) p = std::filesystem::path(path);
    std::string text = p.lexically_normal().generic_string();
    std::transform(text.begin(), text.end(), text.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool FindCamera(const SettingsRegistry& settings, const std::string& scenePath, CameraPose* out) {
    const std::string key = NormalizePath(scenePath);
    if (key.empty()) return false;
    for (uint32_t i = 0; i < kCameraSlots; ++i) {
        const Slot slot = SlotAt(settings, i);
        if (!slot.scene || key != slot.scene) continue;
        if (out) *out = {*slot.position, slot.angles->x, slot.angles->y};
        return true;
    }
    return false;
}

void RememberCamera(SettingsRegistry& settings, const std::string& scenePath, const CameraPose& pose) {
    const std::string key = NormalizePath(scenePath);
    if (key.empty() || key.size() >= kMaxPath || !SlotAt(settings, 0).scene) return;

    // Where it is now (or the last slot, which drops out), then shift the
    // more recent ones down by one and put it first
    uint32_t from = kCameraSlots - 1;
    for (uint32_t i = 0; i < kCameraSlots; ++i)
        if (key == SlotAt(settings, i).scene) { from = i; break; }
    for (uint32_t i = from; i > 0; --i) {
        const Slot dst = SlotAt(settings, i);
        const Slot src = SlotAt(settings, i - 1);
        std::memcpy(dst.scene, src.scene, kMaxPath);
        *dst.position = *src.position;
        *dst.angles   = *src.angles;
    }
    const Slot first = SlotAt(settings, 0);
    CopyText(first.scene, key);
    *first.position = pose.position;
    *first.angles   = {pose.yaw, pose.pitch, 0.f};
}

CameraPose PoseOf(const EditorCamera& camera) { return {camera.position, camera.yaw, camera.pitch}; }

void Apply(const CameraPose& pose, EditorCamera& camera) {
    camera.position = pose.position;
    camera.yaw      = pose.yaw;
    camera.pitch    = pose.pitch;
}

std::string StartupScene(const SettingsRegistry& settings, const std::string& fallback,
                         const std::function<bool(const std::string&)>& exists) {
    const std::string last = settings.Get<EditorSessionState>().lastScene;
    if (!last.empty() && exists(last)) return last;
    if (!fallback.empty() && exists(fallback)) return fallback;
    return {};
}

void SetLastScene(SettingsRegistry& settings, const std::string& scenePath) {
    const std::string key = NormalizePath(scenePath);
    CopyText(settings.Get<EditorSessionState>().lastScene, key.size() < kMaxPath ? key : std::string());
}

void SetContentFolder(SettingsRegistry& settings, const std::string& folder) {
    CopyText(settings.Get<EditorSessionState>().contentFolder, folder.size() < kMaxPath ? folder : std::string());
}

} // namespace EditorState