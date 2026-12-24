#include "editor_plugins.hpp"
#include "log.hpp"
#include "module_loader.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;

struct EditorPlugins::Plugin {
    std::string                 file;
    ScopedModule<IEditorPlugin> module; // freed after `instance` is destroyed
    IEditorPlugin*              instance = nullptr;

    ~Plugin() { module.Destroy(instance); } // before ~ScopedModule frees the DLL
};

namespace {

// EditorPluginContext::log. Log is thread-safe, and the name doesn't change
// after loading, so a plugin may call this from its own threads.
void LogFromPlugin(void* user, const EditorPluginLogLevel level, const char* message) {
    const std::string& file = *static_cast<const std::string*>(user);
    if (!message) return;
    switch (level) {
        case EditorPluginLogLevel::Info:    Log::Info("Plugin {}: {}", file, message); break;
        case EditorPluginLogLevel::Warning: Log::Warning("Plugin {}: {}", file, message); break;
        case EditorPluginLogLevel::Error:   Log::Error("Plugin {}: {}", file, message); break;
    }
}

// Windows shows a "Bad Image" message box when a .dll isn't a valid DLL, and
// the editor would wait behind it. LoadLibrary just fails while this exists.
struct NoSystemErrorBoxes {
    DWORD previous = 0;
    NoSystemErrorBoxes() { SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous); }
    ~NoSystemErrorBoxes() { SetThreadErrorMode(previous, nullptr); }
    NoSystemErrorBoxes(const NoSystemErrorBoxes&)            = delete;
    NoSystemErrorBoxes& operator=(const NoSystemErrorBoxes&) = delete;
};

bool IsDll(const fs::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".dll";
}

} // namespace

EditorPlugins::EditorPlugins() = default;
EditorPlugins::~EditorPlugins() { Shutdown(); }

std::vector<EditorPlugins::Problem> EditorPlugins::Load(const std::string& folder, IPlayControls& controls) {
    std::vector<Problem> problems;
    if (!m_plugins.empty()) return problems;

    // No folder is the normal case: the iterator is then empty
    std::vector<fs::path> dlls;
    std::error_code       error;
    for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        std::error_code entryError;
        if (it->is_regular_file(entryError) && IsDll(it->path())) dlls.push_back(it->path());
    }
    std::sort(dlls.begin(), dlls.end()); // the same order every time

    const NoSystemErrorBoxes noBoxes;
    for (const fs::path& path : dlls) {
        auto plugin  = std::make_unique<Plugin>();
        plugin->file = path.filename().string();

        const auto refuse = [&](std::string why) {
            Log::Warning("Plugin {} not loaded: {}", plugin->file, why);
            problems.push_back({plugin->file, std::move(why)});
        };

        if (!plugin->module.Load(path.string().c_str(), "CreateEditorPlugin", "DestroyEditorPlugin")) {
            refuse("it isn't a Nox editor plugin, or a DLL it needs is missing");
            continue;
        }

        // Checked before anything is created: with another version even the
        // first virtual call could land in the wrong function
        using FnVersion    = uint32_t (*)();
        const auto version = reinterpret_cast<FnVersion>(GetProcAddress(plugin->module.lib, "GetEditorPluginApiVersion"));
        if (!version) {
            refuse("it doesn't say which plugin API version it uses");
            continue;
        }
        if (const uint32_t built = version(); built != NOX_EDITOR_PLUGIN_API_VERSION) {
            refuse(std::format("it was built for plugin API version {}, this editor has version {} - rebuild the plugin",
                               built, NOX_EDITOR_PLUGIN_API_VERSION));
            continue;
        }

        plugin->instance = plugin->module.Create();
        if (!plugin->instance) {
            refuse("it could not be created");
            continue;
        }

        EditorPluginContext context;
        context.play    = &controls;
        context.log     = &LogFromPlugin;
        context.logUser = &plugin->file; // Plugin lives on the heap: the address stays valid
        if (!plugin->instance->Start(context)) {
            refuse("it could not start - see the Console");
            continue;
        }

        const char* name = plugin->instance->Name();
        Log::Info("Plugin {} started ({})", plugin->file, name ? name : "no name");
        m_plugins.push_back(std::move(plugin));
    }
    return problems;
}

void EditorPlugins::Update() {
    for (const std::unique_ptr<Plugin>& plugin : m_plugins) plugin->instance->Update();
}

void EditorPlugins::Shutdown() {
    while (!m_plugins.empty()) {
        m_plugins.back()->instance->Stop();
        m_plugins.pop_back(); // destroys the instance, then frees the DLL
    }
}

size_t EditorPlugins::Count() const { return m_plugins.size(); }