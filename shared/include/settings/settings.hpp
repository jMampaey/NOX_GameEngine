#pragma once

#include "reflection.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

/// @file
/// Persistent settings: declaring them (NOX_SETTINGS), holding them (SettingsRegistry) and saving them (SettingsFile).
///
/// Settings are plain structs described with the same reflection as
/// components, so they get JSON save/load and the Inspector's widgets for
/// free. They are never components, though: they live in a SettingsRegistry,
/// not in a scene, and are never part of the undo history.
/// @code
/// struct EditorCameraSettings {
///     float moveSpeed = 5.f;
///     float fastSpeed = 20.f;
/// };
/// NOX_SETTINGS(EditorCameraSettings, "settings.Editor.Camera", User, "Editor/Camera",
///              moveSpeed, fastSpeed)
/// NOX_META(EditorCameraSettings) {
///     r.Meta(&EditorCameraSettings::moveSpeed).Range(0.1f, 100.f).Tooltip("Units per second");
/// }
/// @endcode
///
/// NOX_META works exactly as for components (Range, Color, Angle, enums,
/// Tooltip, VisibleIf, Validate), and the same rules apply to the type: it
/// must be trivially copyable, and default member initialisers are the defaults.
///
/// Settings are engine and editor only for now: game.dll does not register any.

/// Which file a settings type is saved in.
enum class SettingsScope : uint8_t {
    User,        ///< `%APPDATA%/Nox/user_settings.json`: per person, never in Git.
    Project,     ///< `game/project.noxproject`: committed and shared.
    EditorState, ///< `<repo>/.nox/editor_state.json`: per checkout, in .gitignore.
};

/// Returns the name of a scope as written in settings files.
/// @param scope The scope.
/// @return "user", "project" or "editor_state".
const char* ToString(SettingsScope scope);

/// @cond INTERNAL
// ── Registration (what NOX_SETTINGS expands to) ────────────────────────────

struct LocalSettingsList {
    static constexpr uint32_t kCapacity = 64;

    struct Entry {
        ComponentTypeID  id;
        const char*      name;
        BuildComponentFn build;
        SettingsScope    scope;
        const char*      category;
    };

    Entry    entries[kCapacity] = {};
    uint32_t count              = 0;
    bool     overflow           = false;
};

// One list per module, like GetLocalComponentList
inline LocalSettingsList& GetLocalSettingsList() {
    static LocalSettingsList list;
    return list;
}

template <typename T>
struct SettingsAutoRegister {
    SettingsAutoRegister(const SettingsScope scope, const char* category) {
        reflection_detail::CheckComponentType<T>();
        LocalSettingsList& local = GetLocalSettingsList();
        if (local.count >= LocalSettingsList::kCapacity) {
            local.overflow = true;
            return;
        }
        local.entries[local.count++] = {ComponentID<T>(), ComponentName<T>(), &BuildComponentInfo<T>, scope, category};
    }
};
/// @endcond

/// Declares a settings type.
///
/// See the file description for an example. Registration is per module: the
/// type is registered by that module's SettingsRegistry::RegisterAll.
/// @param Type     The struct, unqualified.
/// @param Name     Unique name with a "settings." prefix; the key in the file. Never change it once saved.
/// @param Scope    A SettingsScope value name: User, Project or EditorState.
/// @param Category Where it appears in the settings window's tree; "/" nests, e.g. "Editor/Camera".
/// @param ...      The fields to save, by name.
#define NOX_SETTINGS(Type, Name, Scope, Category, ...)                                         \
    [[maybe_unused]] constexpr const char* NoxComponentName(const Type*) { return Name; }      \
    inline void NoxDescribeFields(const Type*, ::ComponentFieldList<Type>& noxFields) {        \
        NOX_PP_FOR_EACH(NOX_PP_FIELD, Type, __VA_ARGS__)                                      \
    }                                                                                          \
    inline const ::SettingsAutoRegister<Type> NOX_PP_CAT(noxSettingsAutoRegister_, Type){      \
        ::SettingsScope::Scope, Category};

/// One registered settings type and its live value.
struct SettingsEntry {
    const ComponentInfo* info     = nullptr;             ///< The type's description.
    SettingsScope        scope    = SettingsScope::User; ///< The file it's saved in.
    const char*          category = nullptr;             ///< Settings window category, e.g. "Editor/Camera".
    void*                value    = nullptr;             ///< `info->size` bytes, owned by the registry.
};

/// Owns one live value per registered settings type, starting at its defaults.
///
/// Code reads, and the settings window writes, the values in place:
/// @code
/// const auto& camera = settings.Get<EditorCameraSettings>();
/// @endcode
/// Main thread only.
class SettingsRegistry {
public:
    SettingsRegistry() = default;
    SettingsRegistry(const SettingsRegistry&)            = delete;
    SettingsRegistry& operator=(const SettingsRegistry&) = delete;

    /// Registers every NOX_SETTINGS of the calling module, each at its defaults.
    ///
    /// A type whose description is invalid, or whose name is taken, is logged
    /// and skipped. Calling it again registers nothing new.
    /// @return Number of types registered by this call.
    uint32_t RegisterAll();

    /// @return Number of registered types.
    [[nodiscard]] uint32_t Count() const { return static_cast<uint32_t>(m_entries.size()); }

    /// Returns a registered type by position.
    /// @param index Position in [0, Count()); not checked.
    /// @return The entry.
    [[nodiscard]] const SettingsEntry& At(uint32_t index) const { return m_entries[index]; }

    /// Finds a type by name.
    /// @param name The name, e.g. "settings.Editor.Camera".
    /// @return The entry, or nullptr if not registered.
    [[nodiscard]] const SettingsEntry* Find(const char* name) const;

    /// Finds a type by ID.
    /// @param id HashComponentName of its name.
    /// @return The entry, or nullptr if not registered.
    [[nodiscard]] const SettingsEntry* Find(ComponentTypeID id) const;

    /// Returns the live value of a settings type.
    ///
    /// If @p T isn't registered (a bug), an error is logged once and a default
    /// @p T is returned, so callers keep working.
    /// @tparam T Settings type, declared with NOX_SETTINGS.
    /// @return The live value, editable in place.
    template <typename T>
    T& Get() {
        const SettingsEntry* entry = Find(ComponentID<T>());
        if (entry && entry->info->size == sizeof(T)) return *static_cast<T*>(entry->value);
        static T fallback{};
        ReportMissing(ComponentName<T>());
        return fallback;
    }

    /// Returns the live value of a settings type, read-only. See Get().
    /// @tparam T Settings type, declared with NOX_SETTINGS.
    /// @return The live value.
    template <typename T>
    const T& Get() const {
        return const_cast<SettingsRegistry*>(this)->Get<T>();
    }

    /// Resets every type of a scope to its defaults.
    /// @param scope The scope.
    void ResetToDefaults(SettingsScope scope);

    /// Returns the JSON that the scope's file had but no registered type claimed.
    ///
    /// Unknown sections, and unknown fields of known ones. SettingsFile keeps
    /// it here on load and writes it back on save, so nothing is lost when a
    /// setting disappears from the code or a newer editor wrote the file.
    /// @param scope The scope.
    /// @return JSON object text; empty if there was nothing extra.
    [[nodiscard]] const std::string& Preserved(SettingsScope scope) const;

    /// Sets the preserved JSON for a scope. Used by SettingsFile; see Preserved().
    /// @param scope The scope.
    /// @param json  JSON object text.
    void SetPreserved(SettingsScope scope, std::string json);

private:
    void ReportMissing(const char* name);

    std::vector<SettingsEntry>                    m_entries;
    std::vector<std::unique_ptr<unsigned char[]>> m_storage;
    std::string                                   m_preserved[3];
    bool                                          m_reportedMissing = false;
};

/// Outcome of a SettingsFile load.
struct SettingsLoadResult {
    bool        found    = false; ///< The file existed (Load), or text was given (LoadFromString).
    bool        readable = false; ///< Valid JSON and a noxsettings document.
    uint32_t    warnings = 0;     ///< Number of warnings; each one is also logged.
    std::string firstWarning;     ///< The first warning, e.g. for a notification.
};

/// Saving and loading settings files, one file per scope.
///
/// @code{.json}
/// {
///   "format": "noxsettings", "version": 1, "scope": "user",
///   "settings": {
///     "settings.Editor.Camera": { "moveSpeed": 5.0, "fastSpeed": 20.0 }
///   }
/// }
/// @endcode
/// Types are written sorted by name and fields in declaration order, so a
/// committed project file only changes where a value changed.
///
/// **Reading is per field**, unlike a scene:
/// - A missing field keeps its default.
/// - A bad value (wrong type, outside its Range, unknown enum name) keeps its
///   default, with a warning.
/// - A type whose Validate rejects the result goes back to its defaults, with a warning.
/// - Unknown types and fields are kept (SettingsRegistry::Preserved) and written back.
/// - A file that isn't JSON, or isn't a settings file, leaves everything at
///   defaults. It's never an error that stops the editor.
namespace SettingsFile {

    /// The settings file format version.
    constexpr uint32_t kVersion = 1;

    /// Loads a scope's settings from text.
    ///
    /// The scope's types are reset to defaults first, then read from the text.
    /// @param text     The JSON.
    /// @param length   Length of @p text in bytes.
    /// @param registry Registry to load into.
    /// @param scope    The scope to load.
    /// @return What was found and any warnings.
    SettingsLoadResult LoadFromString(const char* text, size_t length, SettingsRegistry& registry, SettingsScope scope);

    /// Writes a scope's settings as text.
    /// @param registry Registry to save from.
    /// @param scope    The scope to save.
    /// @return The JSON, including preserved unknown data.
    std::string        SaveToString(const SettingsRegistry& registry, SettingsScope scope);

    /// Loads a scope's settings from a file.
    ///
    /// A missing file is not a warning: everything stays at defaults. An
    /// unreadable one is copied to `<path>.bak` before anything overwrites it.
    /// @param path     The file.
    /// @param registry Registry to load into.
    /// @param scope    The scope to load.
    /// @return What was found and any warnings.
    SettingsLoadResult Load(const char* path, SettingsRegistry& registry, SettingsScope scope);

    /// Saves a scope's settings to a file, atomically (WriteFileAtomic).
    ///
    /// Missing folders are created.
    /// @param path     The file.
    /// @param registry Registry to save from.
    /// @param scope    The scope to save.
    /// @return False, with a logged error, if it can't be written.
    bool Save(const char* path, const SettingsRegistry& registry, SettingsScope scope);

} // namespace SettingsFile