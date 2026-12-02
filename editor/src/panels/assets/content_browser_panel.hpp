#pragma once

#include "editor_panel.hpp"
#include "asset_database.hpp"
#include "asset_drag_drop.hpp"
#include "asset_watcher.hpp"
#include "content_browser_model.hpp"
#include "extract_materials_popup.hpp"
#include "import_settings_popup.hpp"
#include "scene_document.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// ── ContentBrowserPanel (Phase 18, Step 3) ─────────────────────────────────
//
// Unreal-style browser over the source tree (game/assets): a tile grid of the
// current folder, a toolbar with New / Import / Back / Forward / breadcrumb /
// search on top, and a status line with the tile
// size slider at the bottom. Layout and behaviour: engine_design.md, Phase 18.
//
// All state and logic lives in ContentBrowserModel; this class draws it and
// turns input into model calls and AssetWatcher requests. It never writes to
// disk itself (Decision 2): every file operation is queued on the watcher and
// the panel updates when the resulting events arrive.
//
// Refreshing: asset events and EVENT_ASSET_FILE_OP mark the model dirty; Tick
// rebuilds it (outside the ImGui frame's item loops, so the tile list never
// changes under a loop). It also rebuilds every couple of seconds, because
// folders and scene files created outside the editor send no events.
//
// The open scene: it can't be deleted (stop or switch first), and when it is
// renamed or moved — directly or inside a folder — onSceneFileMoved reports
// its new path so the SceneDocument follows it.
//
// Toolbar (Unreal-style): Back / Forward (also Alt+Left / Alt+Right and the
// mouse's side buttons), then the path as a breadcrumb — click a segment to
// go there, click the arrow after it for a menu of its subfolders. When the
// path doesn't fit, the leading segments fold into a "..." menu. Segments
// are drop targets, like folder tiles. (There is no folder tree: the
// breadcrumb's subfolder menus and the folder tiles cover navigation.)
//
// Drag and drop (Step 4): tiles are drag sources carrying the selection as
// an AssetDragPayload ("NOX_ASSETS"); folder tiles and the
// breadcrumb accept it and move the dragged items there. The Inspector, the
// Scene view and the Scene Tree accept it too (see their headers).
//
// Models (glTF import, step 6): a model tile has an expand arrow in its
// corner (also double-click, Enter, or Right / Left); its sub-assets then
// follow it on a tinted background (E1). Dragging a model places its meshes
// (E2). Sub-asset tiles can't be renamed, moved or deleted (E3); trying says
// so in a toast. A model's context menu has Extract Materials... and an
// embedded material's Extract... (E4, ExtractMaterialsPopup). Models and
// textures (files and embedded ones) have Import Settings... (E5,
// ImportSettingsPopup).
//
// The tile size and the open folder are editor state (Phase 21): EditorUI
// saves them in .nox/editor_state.json.
//
// Main thread only.

class ContentBrowserPanel : public EditorPanel {
public:
    ContentBrowserPanel() : EditorPanel("Content Browser") {}
    ~ContentBrowserPanel() override { Shutdown(); }

    ContentBrowserPanel(const ContentBrowserPanel&)            = delete; // the bus holds a pointer to this
    ContentBrowserPanel& operator=(const ContentBrowserPanel&) = delete;

    // Starts following the watcher's events on bus. Call once the asset
    // pipeline is running; without it the panel says so and draws nothing else.
    void Init(AssetWatcher* watcher, const AssetDatabase* database, EventBus* bus);
    void Shutdown(); // unsubscribes; safe to call more than once

    // Editor state (Phase 21, Step 3): EditorUI reads these every frame and
    // restores them at startup from .nox/editor_state.json
    [[nodiscard]] float TileSize() const { return m_tileSize; }
    void SetTileSize(const float size) { m_tileSize = std::clamp(size, 48.f, 160.f); }
    [[nodiscard]] const std::string& CurrentFolder() const { return m_model.CurrentFolder(); }
    // Opened once the folder list exists (the first rebuild); ignored if it is gone
    void RestoreFolder(const std::string& folder) {
        m_restoreFolder  = folder;
        m_restorePending = true;
    }

    void SetWindowHandle(void* hwnd)                        { m_hwnd = hwnd; } // Import dialog owner
    void SetScene(IScene* scene)                            { m_scene = scene; }
    void SetMaterialRegistry(const MaterialRegistry* reg)   { m_materials = reg; }
    void SetSceneDocument(const SceneDocument* document)    { m_document = document; }

    // ── Callbacks (set by EditorUI) ────────────────────────────────────────
    std::function<void(const std::string& fullPath)> onOpenScene;      // double-click / Open on a scene
    std::function<void(const std::string& fullPath)> onSceneFileMoved; // the open scene's file moved
    std::function<void(AssetID)>                     onShowInAssets;   // mesh / texture double-click
    std::function<void(AssetID)>                     onOpenMaterial;   // material double-click / Open: edit it
    std::function<bool()>                            isEditing;        // false while playing
    // A material with unsaved edits (Phase 19): its tile shows a '*', and
    // deleting it says the edits are lost
    std::function<bool(const AssetID&)>              isMaterialDirty;
    // Something the user tried was refused and nothing on screen says so
    // (an invalid rename) — EditorUI turns it into a Warning toast
    std::function<void(const char* title, const std::string& message)> onRefused;

    // Files dropped from Explorer (Step 5) at x, y in ImGui screen
    // coordinates. Over the panel: asset sources are imported into the
    // current folder (anything else is skipped with one onRefused toast) and
    // true is returned. False if the panel isn't visible or the point isn't
    // over it — the caller tells the user where to drop.
    bool ImportDroppedFiles(const std::vector<std::string>& files, float x, float y);

    void Tick() override;
    void Draw() override;

    [[nodiscard]] const ContentBrowserModel& Model() const { return m_model; }

private:
    // ── Drawing ────────────────────────────────────────────────────────────
    void DrawToolbar();
    void DrawHistoryButtons();
    void DrawBreadcrumb(float width);
    void DrawGrid(float statusHeight);
    void DrawTile(uint32_t index, float tileSize, float labelHeight);
    void DrawStatusBar();
    void DrawTileContextMenu();
    void DrawGridContextMenu();
    void DrawDeletePopup();
    void HandleGridKeys();
    void HandleHistoryInput();

    // ── Drag and drop ──────────────────────────────────────────────────────
    void BeginTileDrag(uint32_t index);          // after a tile's Selectable
    void FolderDropTarget(const std::string& folder); // after any folder item
    [[nodiscard]] bool CanMoveInto(const std::string& folder) const;
    void MoveInto(const std::string& folder);

    // ── Actions ────────────────────────────────────────────────────────────
    void Activate(const BrowserItem& item); // double-click / Enter
    void NewFolder(const std::string& parent);
    void NewScene(const std::string& folder);
    void NewMaterial(const std::string& folder);
    void Import();
    void BeginRename(const std::string& path);
    void CommitRename();
    void BeginDelete(const std::vector<std::string>& paths);
    void RevealInExplorer(const std::string& relative, bool isFolder) const;
    // A rename or delete of a sub-asset (E3): a toast saying why not
    void Refuse(const char* title, const std::string& name) const;
    // E4: the materials Extract would write for a model tile (those not
    // extracted yet) or an embedded material tile; empty = nothing to do
    void ExtractableMaterials(const BrowserItem& item, std::vector<std::string>* keys,
                              std::vector<std::string>* names) const;

    // Go to a folder after this frame's item loops. Normal navigation is
    // recorded in the history; Back / Forward move along it.
    enum class NavKind : uint8_t { Normal, Back, Forward };
    void Navigate(const std::string& folder, NavKind kind = NavKind::Normal);
    void ApplyNavigation();

    // Queue a move; remembers it if it affects the open scene
    void RequestMove(const std::string& from, const std::string& to);

    [[nodiscard]] bool Editing() const { return !isEditing || isEditing(); }
    [[nodiscard]] std::string FullPath(const std::string& relative) const;
    // The open scene's path relative to the source root; false if none / outside it
    [[nodiscard]] bool OpenSceneRelative(std::string* relative) const;

    // ── Events ─────────────────────────────────────────────────────────────
    static void OnAssetEvent(const void* data, void* user);
    static void OnFileOp(const void* data, void* user);

    AssetWatcher*           m_watcher   = nullptr;
    const AssetDatabase*    m_database  = nullptr;
    EventBus*               m_bus       = nullptr;
    IScene*                 m_scene     = nullptr;
    const MaterialRegistry* m_materials = nullptr;
    const SceneDocument*    m_document  = nullptr;
    void*                   m_hwnd      = nullptr;

    ContentBrowserModel m_model;
    bool                m_dirty = true;
    std::chrono::steady_clock::time_point m_lastRebuild{};

    // Applied after the frame's item loops (navigation rebuilds the tile list)
    bool        m_navigatePending = false;
    std::string m_navigateTo;
    NavKind     m_navigateKind = NavKind::Normal;

    // A model to expand or collapse after the item loops (it rebuilds the tile list)
    std::string m_toggleModel;

    // Back / Forward: folders visited, most recent last
    std::vector<std::string> m_backHistory;
    std::vector<std::string> m_forwardHistory;

    // The drag in progress: its payload and the dragged paths (folder moves
    // use the paths; other panels only see the payload). No paths when a
    // sub-asset is dragged: it can't move on its own.
    AssetDragPayload         m_dragPayload;
    std::vector<std::string> m_dragPaths;
    bool                     m_dragBuilt = false; // the payload of this drag exists

    // Waiting for a tile to appear after a rebuild
    std::string m_selectAfterRebuild; // rename / move target
    std::string m_renameAfterCreate;  // New Folder / New Scene: select it and start renaming

    // Moves that affect the open scene, until their EVENT_ASSET_FILE_OP arrives
    struct PendingMove {
        std::string from;
        std::string to;
    };
    std::vector<PendingMove> m_pendingMoves;

    // ── Inline rename ──────────────────────────────────────────────────────
    std::string m_renamePath;
    char        m_renameBuffer[128] = {};
    bool        m_renameFocus       = false;

    // ── Search ─────────────────────────────────────────────────────────────
    char m_searchBuffer[128] = {};

    // ── Popups (opened at window level, see AssetsPanel for why) ───────────
    bool m_openTileContext = false;
    bool m_openGridContext = false;
    bool m_openDelete      = false;

    ExtractMaterialsPopup m_extractPopup;  // E4
    ImportSettingsPopup   m_settingsPopup; // E5

    struct DeleteEntry {
        std::string label;  // "crate.obj", "props/ (3 assets, 1 scene)"
        std::string inUse;  // "used by 2 entities in the open scene", or empty
    };
    struct DeletePlan {
        std::vector<std::string> paths;
        std::vector<DeleteEntry> entries;
        std::vector<std::string> unsaved;  // materials whose unsaved edits the delete discards
        bool                     blocked = false; // the open scene is in it
    } m_deletePlan;

    // ── Where the panel was last drawn (for Explorer drops) ────────────────
    bool  m_windowVisible = false;
    float m_windowMin[2]  = {};
    float m_windowMax[2]  = {};

    // ── Settings ───────────────────────────────────────────────────────────
    float m_tileSize = 80.f; // at 100% scaling; GetDpiScale() applies on top

    // RestoreFolder: applied after the first rebuild in Tick
    std::string m_restoreFolder;
    bool        m_restorePending = false;
};