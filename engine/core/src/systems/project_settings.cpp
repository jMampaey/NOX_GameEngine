#include "project_settings.hpp"

#include <filesystem>

namespace ProjectSettings {

    std::string StartupScenePath(const SettingsRegistry& settings, const std::string& contentRoot) {
        const std::string relative = settings.Get<ProjectGeneralSettings>().startupScene;
        if (relative.empty()) return {};
        return (std::filesystem::path(contentRoot) / relative).lexically_normal().generic_string();
    }

    uint32_t ApplyInputBindings(const SettingsRegistry& settings, IInput* input, std::vector<std::string>* warnings) {
        InputBindings::Set set;
        InputBindings::Parse(settings.Get<ProjectInputSettings>().bindings, &set, warnings);
        return InputBindings::Apply(set, input);
    }

} // namespace ProjectSettings