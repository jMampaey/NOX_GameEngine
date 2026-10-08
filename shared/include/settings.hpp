#pragma once

#include "reflection.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// ── Settings (Phase 21) ────────────────────────────────────────────────────
//
// Persistent settings are plain structs described with the same reflection
// as components, so they get JSON save/load and the Inspector's widgets for
// free — but they are never components: they live in a SettingsRegistry,
// not in a scene, and are never part of the undo history.
//
//     struct EditorCameraSettings {
//         float moveSpeed = 5.f;
//         float fastSpeed = 20.f;
//     };
//     NOX_SETTINGS(EditorCameraSettings, "settings.Editor.Camera", User, "Editor/Camera",
//                  moveSpeed, fastSpeed)
//     NOX_META(EditorCameraSettings) {
//         r.Meta(&EditorCameraSettings::moveSpeed).Range(0.1f, 100.f).Tooltip("Units per second");
//     }
//
// Arguments: the type, its unique name ("settings." prefix), the scope (which
// file it lives in) and the category shown in the settings window's tree
// ("/" nests). NOX_META works exactly as for components (Range, Color, Angle,
// enums, Tooltip, VisibleIf, Validate). Same rules for the type: trivially
// copyable, default member initialisers are the defaults.
//
// Settings are engine / editor only for now (Decision F): game.dll does not
// register any.

enum class SettingsScope : uint8_t {
    User,        // %APPDATA%/Nox/user_settings.json — per person, never in Git
    Project,     // game/project.noxproject — committed, shared
    EditorState, // <repo>/.nox/editor_state.json — per checkout, .gitignore'd
};

const char* ToString(SettingsScope scope); // "user", "project", "editor_state"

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

#define NOX_SETTINGS(Type, Name, Scope, Category, ...)                                         \
    [[maybe_unused]] constexpr const char* NoxComponentName(const Type*) { return Name; }      \
    inline void NoxDescribeFields(const Type*, ::ComponentFieldList<Type>& noxFields) {        \
        NOX_PP_FOR_EACH(NOX_PP_FIELD, Type, __VA_ARGS__)                                      \
    }                                                                                          \
    inline const ::SettingsAutoRegister<Type> NOX_PP_CAT(noxSettingsAutoRegister_, Type){      \
        ::SettingsScope::Scope, Category};

// ── SettingsRegistry ───────────────────────────────────────────────────────
//
// Owns one live value per registered settings type, starting at its
// defaults. Code reads (and the settings window writes) them in place:
//     const auto& camera = settings.Get<EditorCameraSettings>();
// Main thread only.

struct SettingsEntry {
    const ComponentInfo* info     = nullptr;
    SettingsScope        scope    = SettingsScope::User;
    const char*          category = nullptr;
    void*                value    = nullptr; // info->size bytes, owned by the registry
};

class SettingsRegistry {
public:
    SettingsRegistry() = default;
    SettingsRegistry(const SettingsRegistry&)            = delete;
    SettingsRegistry& operator=(const SettingsRegistry&) = delete;

    // Registers every NOX_SETTINGS of this module, each at its defaults.
    // A type whose description is invalid, or whose name is taken, is
    // logged and skipped. Returns how many were registered. Calling it again
    // registers nothing new.
    uint32_t RegisterAll();

    [[nodiscard]] uint32_t Count() const { return static_cast<uint32_t>(m_entries.size()); }
    [[nodiscard]] const SettingsEntry& At(uint32_t index) const { return m_entries[index]; }

    [[nodiscard]] const SettingsEntry* Find(const char* name) const;
    [[nodiscard]] const SettingsEntry* Find(ComponentTypeID id) const;

    // The live value. T must be registered; if it isn't (a bug), an error is
    // logged once and a default T is returned so callers keep working.
    template <typename T>
    T& Get() {
        const SettingsEntry* entry = Find(ComponentID<T>());
        if (entry && entry->info->size == sizeof(T)) return *static_cast<T*>(entry->value);
        static T fallback{};
        ReportMissing(ComponentName<T>());
        return fallback;
    }

    template <typename T>
    const T& Get() const {
        return const_cast<SettingsRegistry*>(this)->Get<T>();
    }

    // Every type of the scope back to its defaults
    void ResetToDefaults(SettingsScope scope);

    // JSON (object text) the file had that no registered type claimed —
    // unknown sections and unknown fields of known ones. SettingsFile keeps
    // it here on load and writes it back on save, so nothing is lost when a
    // setting disappears from the code or a newer editor wrote the file.
    [[nodiscard]] const std::string& Preserved(SettingsScope scope) const;
    void SetPreserved(SettingsScope scope, std::string json);

private:
    void ReportMissing(const char* name);

    std::vector<SettingsEntry>                    m_entries;
    std::vector<std::unique_ptr<unsigned char[]>> m_storage;
    std::string                                   m_preserved[3];
    bool                                          m_reportedMissing = false;
};

// ── SettingsFile ───────────────────────────────────────────────────────────
//
// One file per scope:
//     {
//       "format": "noxsettings", "version": 1, "scope": "user",
//       "settings": {
//         "settings.Editor.Camera": { "moveSpeed": 5.0, "fastSpeed": 20.0 }
//       }
//     }
// Types are written sorted by name, fields in declaration order, so a
// committed project file only changes where a value changed.
//
// Reading is per field (Decision C), unlike a scene: a missing field keeps
// its default; a bad value (wrong type, outside its Range, unknown enum
// name) keeps its default with a warning; a type whose Validate rejects the
// result goes back to its defaults with a warning; unknown types and fields
// are kept (SettingsRegistry::Preserved) and written back. A file that isn't
// JSON, or isn't a settings file, leaves everything at defaults — never an
// error that stops the editor.

struct SettingsLoadResult {
    bool        found    = false; // the file existed (Load) / text was given (LoadFromString)
    bool        readable = false; // valid JSON and a noxsettings document
    uint32_t    warnings = 0;     // each one is also logged
    std::string firstWarning;     // for a toast
};

namespace SettingsFile {

    constexpr uint32_t kVersion = 1;

    // The scope's types are reset to defaults first, then read from the text
    SettingsLoadResult LoadFromString(const char* text, size_t length, SettingsRegistry& registry, SettingsScope scope);
    std::string        SaveToString(const SettingsRegistry& registry, SettingsScope scope);

    // A missing file is not a warning: everything stays at defaults. An
    // unreadable one is copied to "<path>.bak" before anything overwrites it.
    SettingsLoadResult Load(const char* path, SettingsRegistry& registry, SettingsScope scope);

    // Atomic (WriteFileAtomic); missing folders are created. False and a
    // logged error if it can't be written.
    bool Save(const char* path, const SettingsRegistry& registry, SettingsScope scope);

} // namespace SettingsFile