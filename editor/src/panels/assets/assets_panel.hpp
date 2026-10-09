#pragma once

#include "editor_panel.hpp"
#include "asset_database.hpp"
#include "asset_watcher.hpp"

#include <imgui.h>
#include <functional>
#include <string>
#include <vector>

// ── AssetsPanel ────────────────────────────────────────────────────────────
//
// Lists every source asset from the AssetDatabase (name, type, folder) —
// not the cooked files, which are named by UUID.
//
//   - Toolbar: Recook All, Clean Orphaned Files…, and a text filter.
//   - Warnings from the latest watcher poll (orphaned / broken .meta files)
//     at the top, plus notices from the startup scan (regenerated duplicates).
//   - Right-click an asset: Rename…, Move to Folder…, Copy UUID, Reveal Source
//     in Explorer. Rename and Move go through AssetWatcher::RequestMove, which
//     moves the source and its .meta together; the watcher then reports the
//     move like any other (Decision 7) and the list updates from the event.
//   - Clean Orphaned Files lists cooked files and .meta files nothing refers
//     to, and deletes them only after confirmation (Decision 9).
//   - Scenes: the .noxscene files in the scene folder; double-click one to
//     open it (through onOpenScene, which asks about unsaved changes first).
//
// Closing the panel doesn't affect the watcher — hot reload keeps working.

class AssetsPanel : public EditorPanel {
public:
    AssetsPanel() : EditorPanel("Assets") {}

    void SetWatcher(AssetWatcher* watcher)          { m_watcher  = watcher; }
    void SetAssetDatabase(const AssetDatabase* db)  { m_database = db; }

    // Folder listed under "Scenes" (game/assets/scenes)
    void SetSceneDirectory(const char* directory)   { m_sceneDirectory = directory ? directory : ""; }

    // Focus the panel and highlight this asset's row (scrolled into view,
    // filter cleared) — the Content Browser's "Show in Assets panel". Opens
    // the panel if it was closed.
    void RevealAsset(AssetID id);

    // Double-clicked scene file (full path)
    std::function<void(const std::string&)> onOpenScene;

    void Draw() override;

private:
    void DrawToolbar();
    void DrawWarnings() const;
    void DrawScenes();
    void DrawAssetTable();
    void DrawContextMenu(const AssetRecord& record);

    void DrawRenamePopup();
    void DrawMovePopup();
    void DrawCleanPopup();

    // Validates the target and queues the move; returns false with m_popupError set
    bool SubmitMove(const AssetRecord& record, const std::string& newRelative);

    void RevealInExplorer(const AssetRecord& record) const;

    AssetWatcher*        m_watcher  = nullptr;
    const AssetDatabase* m_database = nullptr;

    ImGuiTextFilter m_filter;

    std::string              m_sceneDirectory;
    std::vector<std::string> m_sceneFiles;          // cached listing, full paths
    double                   m_sceneListTime = -1.0; // ImGui time of the last scan

    // ── Popup state ────────────────────────────────────────────────────────
    // OpenPopup must run at the same ID-stack level as BeginPopupModal, so the
    // context menu only sets these flags and Draw opens the popup afterwards.
    AssetID       m_popupAsset;
    bool          m_openRename = false;
    bool          m_openMove   = false;
    bool          m_openClean  = false;
    char          m_nameBuffer[128]   = {};
    char          m_folderBuffer[200] = {};
    std::string   m_popupError;
    OrphanedFiles m_orphans; // snapshot shown in the clean-up confirmation

    // ── Reveal (RevealAsset) ───────────────────────────────────────────────
    AssetID m_revealed;             // highlighted row until another is revealed
    bool    m_focusNextDraw = false;
    bool    m_scrollToRevealed = false;
};