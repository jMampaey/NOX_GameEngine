#include "material_editor.hpp"
#include "file_utils.hpp"
#include "log.hpp"

#include <algorithm>

// MaterialSource is MaterialData (cooker.hpp), so what is edited, saved and
// compared with the disk is always the whole material: no field can be lost
// between memory and the .noxmat (PBR step 3).

// ── Lifetime ───────────────────────────────────────────────────────────────

void MaterialEditor::Init(MaterialRegistry* materials, AssetWatcher* watcher, const AssetDatabase* database,
                          EventBus* bus, std::string sourceRoot) {
    Shutdown();
    m_materials  = materials;
    m_watcher    = watcher;
    m_database   = database;
    m_bus        = bus;
    m_sourceRoot = std::move(sourceRoot);
    if (!m_bus) return;
    m_bus->Subscribe(EVENT_ASSET_FILE_OP, &MaterialEditor::OnFileOp, this);
    m_bus->Subscribe(EVENT_ASSET_UPDATED, &MaterialEditor::OnUpdated, this);
    m_bus->Subscribe(EVENT_ASSET_MOVED,   &MaterialEditor::OnMoved,   this);
    m_bus->Subscribe(EVENT_ASSET_REMOVED, &MaterialEditor::OnRemoved, this);
}

void MaterialEditor::Shutdown() {
    if (m_bus) {
        m_bus->Unsubscribe(EVENT_ASSET_FILE_OP, &MaterialEditor::OnFileOp);
        m_bus->Unsubscribe(EVENT_ASSET_UPDATED, &MaterialEditor::OnUpdated);
        m_bus->Unsubscribe(EVENT_ASSET_MOVED,   &MaterialEditor::OnMoved);
        m_bus->Unsubscribe(EVENT_ASSET_REMOVED, &MaterialEditor::OnRemoved);
        m_bus = nullptr;
    }
    m_entries.clear();
    m_materials = nullptr;
    m_watcher   = nullptr;
    m_database  = nullptr;
}

// ── Editing ────────────────────────────────────────────────────────────────

bool MaterialEditor::IsEditable() const {
    return m_materials && m_watcher && m_database && (!isEditing || isEditing());
}

bool MaterialEditor::CanEdit(const AssetID& id) const {
    return IsEditable() && m_materials->Get(id) != nullptr && !m_materials->IsPending(id);
}

bool MaterialEditor::Edit(const AssetID& id, const MaterialData& data) {
    if (!CanEdit(id)) return false;
    // A value the cooker would refuse would make the saved file uncookable
    if (!IsValidMaterial(data)) return false;
    const MaterialData current = *m_materials->Get(id);

    Entry* entry = Find(id);
    if (!entry) {
        if (data == current) return true; // nothing to change, nothing to track
        const AssetRecord* record = m_database->Find(id);
        if (!record) return false; // not an asset (any more): nowhere to save it
        m_entries.push_back({id, record->sourcePath, current, false, {}});
    }

    if (!m_materials->Set(id, data)) return false;
    Prune(id); // an edit back to the original is clean again
    return true;
}

bool MaterialEditor::SetTexture(const AssetID& id, const AssetID& texture) {
    if (!CanEdit(id)) return false;
    MaterialData data = *m_materials->Get(id);
    data.texture      = texture;
    return Edit(id, data);
}

bool MaterialEditor::SetTint(const AssetID& id, const uint32_t tint) {
    if (!CanEdit(id)) return false;
    MaterialData data = *m_materials->Get(id);
    data.tint         = tint;
    return Edit(id, data);
}

// ── State ──────────────────────────────────────────────────────────────────

MaterialEditor::Entry* MaterialEditor::Find(const AssetID& id) {
    const auto it = std::find_if(m_entries.begin(), m_entries.end(), [&](const Entry& e) { return e.id == id; });
    return it == m_entries.end() ? nullptr : &*it;
}

const MaterialEditor::Entry* MaterialEditor::Find(const AssetID& id) const {
    const auto it = std::find_if(m_entries.begin(), m_entries.end(), [&](const Entry& e) { return e.id == id; });
    return it == m_entries.end() ? nullptr : &*it;
}

bool MaterialEditor::IsDirty(const AssetID& id) const {
    const Entry* entry = Find(id);
    const MaterialData* data = (entry && m_materials) ? m_materials->Get(id) : nullptr;
    return data && !(*data == entry->base);
}

bool MaterialEditor::IsSaving(const AssetID& id) const {
    const Entry* entry = Find(id);
    return entry && !entry->writes.empty();
}

bool MaterialEditor::HasDiskChange(const AssetID& id) const {
    const Entry* entry = Find(id);
    return entry && entry->diskChanged && IsDirty(id);
}

uint32_t MaterialEditor::DirtyCount() const {
    return static_cast<uint32_t>(Dirty().size());
}

std::vector<AssetID> MaterialEditor::Dirty() const {
    std::vector<AssetID> dirty;
    for (const Entry& entry : m_entries)
        if (IsDirty(entry.id)) dirty.push_back(entry.id);
    return dirty;
}

uint32_t MaterialEditor::WritesInFlight() const {
    uint32_t count = 0;
    for (const Entry& entry : m_entries) count += static_cast<uint32_t>(entry.writes.size());
    return count;
}

std::string MaterialEditor::NameOf(const Entry& entry) const {
    if (m_database)
        if (const AssetRecord* record = m_database->Find(entry.id)) return AssetDatabase::DisplayName(*record);
    return entry.path;
}

void MaterialEditor::Prune(const AssetID& id) {
    Entry*              entry = Find(id);
    const MaterialData* data  = m_materials ? m_materials->Get(id) : nullptr;
    if (!entry || !data || !entry->writes.empty() || !(*data == entry->base)) return;

    // Clean, nothing in flight: no reason to keep it. If the file changed
    // outside while it was dirty, the disk version is the one to show now.
    const bool takeDisk = entry->diskChanged;
    m_entries.erase(m_entries.begin() + (entry - m_entries.data()));
    if (takeDisk) m_materials->MarkStale(id);
}

// ── Saving and reverting ───────────────────────────────────────────────────

bool MaterialEditor::Save(const AssetID& id) {
    Entry*              entry = Find(id);
    const MaterialData* data  = (entry && IsEditable()) ? m_materials->Get(id) : nullptr;
    if (!data) return false;

    // Nothing newer than what is on disk, or already on its way there
    const MaterialData& newest = entry->writes.empty() ? entry->base : entry->writes.back().data;
    if (*data == newest) return false;

    const AssetRecord* record = m_database->Find(id);
    if (!record) return false; // the asset is gone
    entry->path = record->sourcePath;

    entry->writes.push_back({entry->path, *data});
    m_watcher->RequestWriteMaterial(entry->path, *data); // written as .noxmat version 2
    return true;
}

uint32_t MaterialEditor::SaveAll() {
    uint32_t queued = 0;
    for (const AssetID& id : Dirty())
        if (Save(id)) ++queued;
    return queued;
}

void MaterialEditor::Revert(const AssetID& id) {
    Entry* entry = Find(id);
    if (!entry || !m_materials) return;

    // What the file will hold once its writes land (those are saved, not unsaved)
    const MaterialData target = entry->writes.empty() ? entry->base : entry->writes.back().data;
    m_materials->Set(id, target);

    if (!entry->writes.empty()) {
        entry->diskChanged = false; // our writes overwrite the outside change anyway
        return;                     // success events move the baseline and drop the entry
    }
    const bool takeDisk = entry->diskChanged;
    m_entries.erase(m_entries.begin() + (entry - m_entries.data()));
    if (takeDisk) m_materials->MarkStale(id); // the file differs from what we showed: reload it
}

void MaterialEditor::RevertAll() {
    for (const AssetID& id : Dirty()) Revert(id);
}

// ── Events (main thread, from AssetWatcher::FlushEvents) ───────────────────

void MaterialEditor::OnFileOp(const void* data, void* user) {
    auto*       self  = static_cast<MaterialEditor*>(user);
    const auto* event = static_cast<const AssetFileOpEvent*>(data);
    if (event->op != AssetFileOp::WriteMaterial) return;

    // Writes are carried out in order, one event each, so it is the oldest
    // in-flight write of whichever entry sent that path
    const std::string path = event->path;
    for (Entry& entry : self->m_entries) {
        if (entry.writes.empty() || entry.writes.front().path != path) continue;

        const Write written = entry.writes.front();
        entry.writes.pop_front();
        if (event->succeeded) {
            entry.base        = written.data; // what is on disk now — not whatever is live
            entry.diskChanged = false;        // we just overwrote it
        }
        // A failed write changes nothing: still dirty, the user can Save again
        self->Prune(entry.id); // (entry may be erased: don't touch it after this)
        return;
    }
}

void MaterialEditor::OnUpdated(const void* data, void* user) {
    auto*       self  = static_cast<MaterialEditor*>(user);
    const auto* event = static_cast<const AssetUpdatedEvent*>(data);
    if (event->type != AssetType::Material) return;

    Entry* entry = self->Find(event->id);
    if (!entry || !self->IsDirty(event->id) || entry->diskChanged) return; // clean: the reloader handles it

    // Our own save also ends up here (the file changed, so it was cooked). Only
    // a file that differs from everything we wrote or know is an outside change.
    std::string    text;
    MaterialSource onDisk;
    if (!ReadWholeFile((self->m_sourceRoot + "/" + entry->path).c_str(), &text, 64 * 1024) ||
        !ParseMaterialSource(text, &onDisk, nullptr))
        return;
    if (entry->base == onDisk) return;
    for (const Write& write : entry->writes)
        if (write.data == onDisk) return;

    entry->diskChanged = true;
    if (self->onWarning)
        self->onWarning("Material changed on disk",
                        self->NameOf(*entry) + " was changed outside the editor while it has unsaved edits. "
                        "Your edits are kept: Save overwrites the file, Revert loads the disk version.");
}

void MaterialEditor::OnMoved(const void* data, void* user) {
    auto*       self  = static_cast<MaterialEditor*>(user);
    const auto* event = static_cast<const AssetMovedEvent*>(data);
    if (event->type != AssetType::Material) return;
    // The edit follows the asset: it is keyed by ID, only the path to save to changes
    if (Entry* entry = self->Find(event->id)) entry->path = event->newSourcePath;
}

void MaterialEditor::OnRemoved(const void* data, void* user) {
    auto*       self  = static_cast<MaterialEditor*>(user);
    const auto* event = static_cast<const AssetRemovedEvent*>(data);
    if (event->type != AssetType::Material) return;
    // Deleted with unsaved edits: they go with it (the delete dialog said so)
    if (Entry* entry = self->Find(event->id))
        self->m_entries.erase(self->m_entries.begin() + (entry - self->m_entries.data()));
}