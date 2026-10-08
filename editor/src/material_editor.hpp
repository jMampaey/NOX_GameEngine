#pragma once

#include "asset_database.hpp"
#include "asset_events.hpp"
#include "asset_watcher.hpp"
#include "event_bus.hpp"
#include "material_registry.hpp"

#include <deque>
#include <functional>
#include <string>
#include <vector>

// ── MaterialEditor (Phase 19, Step 5) ──────────────────────────────────────
//
// Editing material ASSETS: live in memory, saved on purpose. No ImGui — the
// Materials panel, Content Browser, Save and the unsaved-changes prompts all
// ask this class.
//
//   Edit       applies to the MaterialRegistry at once (every entity using the
//              material changes in the next frame) and marks it dirty. Nothing
//              is written.
//   Save       queues AssetWatcher::RequestWriteMaterial — the source tree has
//              one writer. The material STAYS dirty until the watcher reports
//              the write succeeded (EVENT_ASSET_FILE_OP); a failed write keeps
//              it dirty (EditorUI toasts the failure).
//   Revert     back to what is on disk.
//
// "Dirty" is not a flag: a material is dirty when its live data differs from
// the baseline (what is on disk). Editing a value and then back to the
// original is clean again, and there is no flag to forget to clear.
//
// An entry exists only while a material is dirty or has writes in flight, so a
// clean material costs nothing and the baseline can never go stale.
//
// Outside changes (the .noxmat edited by hand, a git checkout):
//   - a CLEAN material hot-reloads, as always (AssetReloader);
//   - a DIRTY one keeps the in-memory edit (the reloader asks IsDirty and
//     skips it) and onWarning fires once. Save then overwrites the file;
//     Revert takes the disk version.
//
// Writes can be in flight while the user keeps editing, so each write keeps
// the exact data it carries and the baseline moves to THAT data when its
// success event arrives — never to whatever is live by then.
//
// Read-only while playing (isEditing returns false): materials are assets, not
// scene state, so Stop could not undo an edit made in Play.
//
// Main thread only.

class MaterialEditor {
public:
    MaterialEditor() = default;
    ~MaterialEditor() { Shutdown(); }
    MaterialEditor(const MaterialEditor&)            = delete; // the bus holds a pointer to this
    MaterialEditor& operator=(const MaterialEditor&) = delete;

    // sourceRoot: the watcher's source folder, to read a .noxmat when it
    // changed on disk. Everything is refused until Init has run.
    void Init(MaterialRegistry* materials, AssetWatcher* watcher, const AssetDatabase* database, EventBus* bus,
              std::string sourceRoot);
    void Shutdown();

    // false while the editor is playing; unset = always editing
    std::function<bool()> isEditing;
    // A Warning toast: (title, message)
    std::function<void(const char* title, const std::string& message)> onWarning;

    // ── Editing ────────────────────────────────────────────────────────────
    // Initialised and not playing — what the UI uses to show controls disabled
    [[nodiscard]] bool IsEditable() const;
    // IsEditable, and this material is loaded and settled (no reload pending)
    [[nodiscard]] bool CanEdit(const AssetID& id) const;

    // False (nothing changes) if the material can't be edited right now. A
    // transient refusal (a reload is pending) is fine to ignore: a slider
    // simply sends the value again next frame.
    bool Edit(const AssetID& id, const MaterialData& data);
    bool SetTexture(const AssetID& id, const AssetID& texture);
    bool SetTint(const AssetID& id, uint32_t tint);

    // ── State ──────────────────────────────────────────────────────────────
    [[nodiscard]] bool IsDirty(const AssetID& id) const;
    [[nodiscard]] bool IsSaving(const AssetID& id) const;      // a write is in flight
    [[nodiscard]] bool HasDiskChange(const AssetID& id) const; // changed outside while dirty
    [[nodiscard]] uint32_t DirtyCount() const;
    [[nodiscard]] std::vector<AssetID> Dirty() const; // oldest edit first
    // Writes queued and not yet confirmed — Exit waits for the watcher's
    // shutdown to carry them out (AssetWatcher::Shutdown)
    [[nodiscard]] uint32_t WritesInFlight() const;

    // ── Saving and reverting ───────────────────────────────────────────────
    // False if the material isn't dirty, has nothing newer than what is on
    // disk or already on its way, or its asset is gone.
    bool Save(const AssetID& id);
    uint32_t SaveAll(); // how many writes were queued

    // Back to what is on disk (the disk version if it changed outside)
    void Revert(const AssetID& id);
    void RevertAll();

private:
    struct Write {
        std::string  path; // the request's path, to match its result event
        MaterialData data;
    };
    struct Entry {
        AssetID           id;
        std::string       path;     // current source path, relative to the source root
        MaterialData      base;     // what is on disk, as far as we know
        bool              diskChanged = false;
        std::deque<Write> writes;   // in flight, oldest first
    };

    Entry*       Find(const AssetID& id);
    const Entry* Find(const AssetID& id) const;
    [[nodiscard]] std::string NameOf(const Entry& entry) const;
    // Drops the entry if it is clean with nothing in flight (and asks for the
    // disk version if the file changed outside meanwhile)
    void Prune(const AssetID& id);

    static void OnFileOp(const void* data, void* user);
    static void OnUpdated(const void* data, void* user);
    static void OnMoved(const void* data, void* user);
    static void OnRemoved(const void* data, void* user);

    MaterialRegistry*    m_materials = nullptr;
    AssetWatcher*        m_watcher   = nullptr;
    const AssetDatabase* m_database  = nullptr;
    EventBus*            m_bus       = nullptr;
    std::string          m_sourceRoot;

    std::vector<Entry> m_entries;
};