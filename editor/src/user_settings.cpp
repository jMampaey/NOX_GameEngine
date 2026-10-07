#include "user_settings.hpp"
#include "editor_camera.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace UserSettings {

std::string DefaultPath() {
    char*  appData = nullptr;
    size_t length  = 0;
    if (_dupenv_s(&appData, &length, "APPDATA") != 0 || !appData) return {};
    const std::string path = (std::filesystem::path(appData) / "Nox" / "user_settings.json").string();
    std::free(appData);
    return path;
}

void ApplyToCamera(const SettingsRegistry& settings, EditorCamera& camera) {
    const auto& s           = settings.Get<EditorCameraSettings>();
    camera.moveSpeed        = s.moveSpeed;
    camera.fastSpeed        = s.fastSpeed;
    camera.mouseSensitivity = s.mouseSensitivity;
}

OutlineStyle OutlineFrom(const SettingsRegistry& settings) {
    const auto&  s = settings.Get<EditorOutlineSettings>();
    OutlineStyle style;
    style.color       = s.color;
    style.widthPixels = s.widthPixels;
    style.hiddenAlpha = s.hiddenAlpha;
    return style;
}

} // namespace UserSettings

// ── SettingsAutosave ───────────────────────────────────────────────────────

std::vector<unsigned char> SettingsAutosave::Snapshot(const SettingsRegistry& settings) const {
    std::vector<unsigned char> bytes;
    for (uint32_t i = 0; i < settings.Count(); ++i) {
        const SettingsEntry& entry = settings.At(i);
        if (entry.scope != m_scope) continue;
        const auto* value = static_cast<const unsigned char*>(entry.value);
        bytes.insert(bytes.end(), value, value + entry.info->size);
    }
    return bytes;
}

void SettingsAutosave::MarkSaved(const SettingsRegistry& settings) {
    m_saved  = Snapshot(settings);
    m_last   = m_saved;
    m_stable = 0.f;
}

bool SettingsAutosave::Update(const SettingsRegistry& settings, const float deltaSeconds) {
    std::vector<unsigned char> now = Snapshot(settings);
    if (now != m_last) { // still changing: start waiting again
        m_last   = std::move(now);
        m_stable = 0.f;
        return false;
    }
    if (m_last == m_saved) return false;
    m_stable += deltaSeconds;
    return m_stable >= m_delay;
}

bool SettingsAutosave::HasUnsaved(const SettingsRegistry& settings) const { return Snapshot(settings) != m_saved; }