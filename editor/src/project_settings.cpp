#include "project_settings.hpp"

#include <filesystem>

namespace ProjectSettings {

std::string StartupScenePath(const SettingsRegistry& settings, const std::string& assetSourceRoot) {
    const std::string relative = settings.Get<ProjectGeneralSettings>().startupScene;
    if (relative.empty()) return {};
    return (std::filesystem::path(assetSourceRoot) / relative).lexically_normal().generic_string();
}

} // namespace ProjectSettings
