#pragma once

#include "log.hpp"
#include "module_loader.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

/// @file
/// Loads plugin DLLs from a folder and runs them. Shared by the editor and nox_game.exe.

/// A plugin DLL that wasn't started, and why. It is already logged.
struct PluginProblem {
    std::string file;    ///< File name, without the folder.
    std::string message; ///< The reason, and how to fix it if known.
};

/// @cond INTERNAL
namespace plugin_loader_detail {

// The context's log function. Log is thread-safe, and the name doesn't change
// after loading, so a plugin may call this from its own threads.
template <typename LogLevel>
void LogFromPlugin(void* user, const LogLevel level, const char* message) {
    const std::string& file = *static_cast<const std::string*>(user);
    if (!message) return;
    switch (level) {
        case LogLevel::Info:    Log::Info("Plugin {}: {}", file, message); break;
        case LogLevel::Warning: Log::Warning("Plugin {}: {}", file, message); break;
        case LogLevel::Error:   Log::Error("Plugin {}: {}", file, message); break;
    }
}

// Windows shows a "Bad Image" message box when a .dll isn't a valid DLL, and
// the host would wait behind it. LoadLibrary just fails while this exists.
struct NoSystemErrorBoxes {
    DWORD previous = 0;
    NoSystemErrorBoxes() { SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous); }
    ~NoSystemErrorBoxes() { SetThreadErrorMode(previous, nullptr); }
    NoSystemErrorBoxes(const NoSystemErrorBoxes&)            = delete;
    NoSystemErrorBoxes& operator=(const NoSystemErrorBoxes&) = delete;
};

inline bool IsDll(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".dll";
}

} // namespace plugin_loader_detail
/// @endcond

/// Loads every DLL directly in a folder as a plugin, updates them, and stops
/// them in reverse order. Main thread only.
///
/// A DLL that can't be used is unloaded and reported; the others still start.
///
/// @tparam Traits Describes one kind of plugin:
///   - `Plugin`, `Context`, `LogLevel`: the types of its interface header
///   - `kKind`: its name in messages, e.g. "Nox editor plugin"
///   - `kCreate`, `kDestroy`, `kGetVersion`: names of the exported functions
///   - `kVersion`: the API version this host was built with
template <typename Traits>
class PluginLoader {
public:
    PluginLoader() = default;
    /// Stops and unloads the plugins.
    ~PluginLoader() { Shutdown(); }

    PluginLoader(const PluginLoader&)            = delete;
    PluginLoader& operator=(const PluginLoader&) = delete;

    /// Loads and starts the plugins, in order of file name. Does nothing while
    /// plugins are running.
    /// @param folder  Absolute path. A missing folder means no plugins.
    /// @param context What the plugins get. The loader fills in `log` and
    ///                `logUser`; everything else must outlive the plugins.
    /// @return The DLLs that weren't started.
    std::vector<PluginProblem> Load(const std::string& folder, typename Traits::Context context) {
        namespace fs = std::filesystem;
        std::vector<PluginProblem> problems;
        if (!m_plugins.empty()) return problems;

        std::vector<fs::path> dlls;
        std::error_code       error;
        for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
            std::error_code entryError;
            if (it->is_regular_file(entryError) && plugin_loader_detail::IsDll(it->path())) dlls.push_back(it->path());
        }
        std::sort(dlls.begin(), dlls.end()); // the same order every time

        const plugin_loader_detail::NoSystemErrorBoxes noBoxes;
        for (const fs::path& path : dlls) {
            auto plugin  = std::make_unique<Loaded>();
            plugin->file = path.filename().string();

            std::string why;
            if (!Start(*plugin, path.string(), context, why)) {
                Log::Warning("Plugin {} not loaded: {}", plugin->file, why);
                problems.push_back({plugin->file, std::move(why)});
                continue; // destroys the instance, if any, and frees the DLL
            }

            const char* name = plugin->instance->Name();
            Log::Info("Plugin {} started ({})", plugin->file, name ? name : "no name");
            m_plugins.push_back(std::move(plugin));
        }
        return problems;
    }

    /// Updates every plugin. Call once per frame.
    void Update() {
        for (const std::unique_ptr<Loaded>& plugin : m_plugins) plugin->instance->Update();
    }

    /// Stops the plugins in reverse order and unloads them. Safe to call twice.
    void Shutdown() {
        while (!m_plugins.empty()) {
            m_plugins.back()->instance->Stop();
            m_plugins.pop_back(); // destroys the instance, then frees the DLL
        }
    }

    /// Returns the number of running plugins.
    /// @return The count.
    [[nodiscard]] size_t Count() const { return m_plugins.size(); }

private:
    struct Loaded {
        std::string                           file;
        ScopedModule<typename Traits::Plugin> module; // freed after `instance` is destroyed
        typename Traits::Plugin*              instance = nullptr;

        ~Loaded() { module.Destroy(instance); } // before ~ScopedModule frees the DLL
    };

    // False, with the reason in `why`, if the DLL can't be used
    static bool Start(Loaded& plugin, const std::string& path, typename Traits::Context& context, std::string& why) {
        if (!plugin.module.Load(path.c_str(), Traits::kCreate, Traits::kDestroy)) {
            why = std::format("it isn't a {}, or a DLL it needs is missing", Traits::kKind);
            return false;
        }

        // Checked before anything is created: with another version even the
        // first virtual call could land in the wrong function
        using FnVersion    = uint32_t (*)();
        const auto version = reinterpret_cast<FnVersion>(GetProcAddress(plugin.module.lib, Traits::kGetVersion));
        if (!version) {
            why = "it doesn't say which plugin API version it uses";
            return false;
        }
        if (const uint32_t built = version(); built != Traits::kVersion) {
            why = std::format("it was built for plugin API version {}, this program has version {} - rebuild the plugin",
                              built, Traits::kVersion);
            return false;
        }

        plugin.instance = plugin.module.Create();
        if (!plugin.instance) {
            why = "it could not be created";
            return false;
        }

        context.log     = &plugin_loader_detail::LogFromPlugin<typename Traits::LogLevel>;
        context.logUser = &plugin.file; // Loaded lives on the heap: the address stays valid
        if (!plugin.instance->Start(context)) {
            why = "it could not start - see the log";
            return false;
        }
        return true;
    }

    std::vector<std::unique_ptr<Loaded>> m_plugins; // in start order
};