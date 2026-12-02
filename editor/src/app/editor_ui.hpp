#pragma once

#include "scene_serializer.hpp"

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx12.h>
#include <d3d12.h>
#include <string>
#include <vector>

#include "editor_panel.hpp"
#include "scene_tree_panel.hpp"
#include "inspector_panel.hpp"
#include "materials_panel.hpp"
#include "scene_view_panel.hpp"
#include "game_view_panel.hpp"
#include "performance_panel.hpp"
#include "assets_panel.hpp"
#include "material_editor.hpp"
#include "content_browser_panel.hpp"
#include "console_panel.hpp"
#include "log_capture.hpp"
#include "asset_database.hpp"
#include "asset_watcher.hpp"
#include "event_bus.hpp"
#include "texture_registry.hpp"
#include "i_scene.hpp"
#include "i_renderer.hpp"
#include "i_platform.hpp"
#include "i_scripting.hpp"
#include "i_debug_draw.hpp"
#include "lighting.hpp"
#include "notifications.hpp"
#include "debug_showcase.hpp"
#include "play_controller.hpp"
#include "render_system.hpp"
#include "scene_document.hpp"
#include "undo_stack.hpp"
#include "editor_commands.hpp"
#include "user_settings.hpp"
#include "editor_state.hpp"
#include "settings_window.hpp"
#include "project_settings.hpp"

struct ImGuiSettingsHandler; // imgui_internal.h

// ── EditorUI ───────────────────────────────────────────────────────────────
// Owns ImGui lifetime, the dockspace, and the asset pipeline (AssetDatabase +
// AssetWatcher). Panels are registered via AddPanel() and drawn in order each
// frame. EditorUI itself holds concrete instances of the built-in panels so
// main.cpp can reach their setters directly.

struct EditorUI {
    // ── Built-in panels ───────────────────────────────────────────────────
    SceneTreePanel  sceneTree;
    InspectorPanel  inspector;
    MaterialsPanel  materials;
    MaterialEditor  materialEditor; // live edits of material assets, saved with Ctrl+S (Phase 19, Step 5)
    SceneViewPanel  sceneView;  // "Scene": editor camera + overlays
    GameViewPanel   gameView;   // "Game": the scene's primary camera
    PerformancePanel performance;
    AssetsPanel     assets;
    ContentBrowserPanel contentBrowser; // Phase 18: tree + tiles, file management
    ConsolePanel    console;

    // Undo / redo (Phase 20): one history for the editor, and the facade
    // every panel edits through
    // Settings (Phase 21). User settings are loaded in Init and saved
    // shortly after they change, and on exit.
    SettingsRegistry settings;

    // Edit > Preferences… and Edit > Project Settings… (Phase 21, Step 4).
    // Project settings get their file and Save in Step 5.
    SettingsWindow preferences{"Preferences", SettingsScope::User};
    SettingsWindow projectSettings{"Project Settings", SettingsScope::Project};

    UndoStack      undoStack;
    EditorCommands commands;

    // Toasts in the bottom-right corner (save / load / reload feedback).
    // Public so main.cpp and other systems can push their own.
    Notifications   notifications;

    // Debug-draw demo in scenes with a Debug Showcase entity (main.cpp
    // updates it each frame, before IDebugDraw::Render)
    DebugShowcase   debugShowcase;

    bool showSkeletons = true;


    // ── Lifecycle ─────────────────────────────────────────────────────────
    // Also starts the asset pipeline: AssetDatabase::Scan over assetSourceDir
    // (creates missing .meta files), then the AssetWatcher, whose first poll
    // cooks everything stale into assetOutputDir before Init returns.
    bool Init(void* hwnd, ID3D12Device* device, int frame_count, DXGI_FORMAT rtv_format, ID3D12DescriptorHeap* srv_heap,
              D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu, D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu,
              EventBus* eventBus, const char* assetSourceDir, const char* assetOutputDir);

    void Shutdown();

    // ── Per-frame ─────────────────────────────────────────────────────────
    // Drains the asset watcher event queue and dispatches to EventBus before
    // beginning the ImGui frame. Must be called from the main thread.
    void BeginFrame();
    static void EndFrame(ID3D12GraphicsCommandList* commandList);

    // ── Convenience forwarding setters ────────────────────────────────────
    void SetScene(IScene* scene) {
        m_scene = scene; // ReportMissingAssets and CheckLighting walk it
        sceneTree.SetScene(scene);
        inspector.SetScene(scene);
        gameView.SetScene(scene);
        sceneView.SetScene(scene); // picking
        contentBrowser.SetScene(scene); // delete confirmation: references in the open scene
        commands.SetScene(scene);
        commands.SetUndoStack(&undoStack);
        inspector.SetCommands(&commands);
        sceneTree.SetCommands(&commands);
        sceneView.SetCommands(&commands);
    }

    void SetRenderer(IRenderer* renderer) {
        sceneView.SetRenderer(renderer);
        gameView.SetRenderer(renderer);
        performance.SetRenderer(renderer); // GPU time per pass
    }

    void SetPlatform(IPlatform* platform) { sceneView.SetPlatform(platform); }

    // Source of the Console panel's lines. Owned by main(); may be nullptr.
    void SetLogCapture(LogCapture* capture) { console.SetLogCapture(capture); }

    // Wire up the scripting module so Update() can propagate debug flags to the
    // live game module each frame. Call once during setup alongside SetScene/SetRenderer.
    // Registers the editor's reload / reload-failed callbacks (toasts). The first
    // LoadGame doesn't fire them: main.cpp pushes that toast itself.
    void SetScripting(IScripting* scripting) {
        m_scripting = scripting;
        if (!scripting) return;
        scripting->SetReloadCallback(&EditorUI::OnGameReloaded, this);
        scripting->SetReloadFailedCallback(&EditorUI::OnGameReloadFailed, this);
        scripting->SetBeforeUnloadCallback(&EditorUI::OnGameBeforeUnload, this);
    }

    // The Debug menu binds to this module's settings. Optional: without it the
    // Debug menu shows as unavailable.
    void SetDebugDraw(IDebugDraw* debugDraw) {
        m_debugDraw = debugDraw;
        sceneView.SetDebugDraw(debugDraw); // the Scene view draws the debug labels
        gameView.SetDebugDraw(debugDraw); // optional debug rendering in the Game view
    }

    // Inspector uses it for the per-entity picker; Materials panel edits the library
    void SetMaterialRegistry(MaterialRegistry* materialRegistry) {
        m_materials = materialRegistry; // ReportMissingAssets checks material textures
        inspector.SetMaterialRegistry(materialRegistry);
        materials.SetMaterialRegistry(materialRegistry);
        contentBrowser.SetMaterialRegistry(materialRegistry); // textures referenced through materials
        sceneView.SetMaterialRegistry(materialRegistry);      // a material dropped onto an entity is requested
        sceneTree.SetMaterialRegistry(materialRegistry);
        InitMaterialEditor();
    }

    // The inspector's mesh picker requests the chosen mesh from it
    void SetMeshRegistry(MeshRegistry* meshRegistry) {
        inspector.SetMeshRegistry(meshRegistry);
        sceneView.SetMeshRegistry(meshRegistry); // picking: mesh handle → bounds; dropped meshes
        sceneTree.SetMeshRegistry(meshRegistry); // a mesh dropped onto an entity is requested
    }

    // The Inspector's nox.Environment status line reads it (HDR environment maps, step 5)
    void SetEnvironmentRegistry(const EnvironmentRegistry* environments) {
        inspector.SetEnvironmentRegistry(environments);
    }

    // Play mode: the view toolbars drive it, the inspector forwards
    // transform edits to it, and a Stop clears the selection (entity IDs change)
    void SetPlayController(PlayController* play) {
        m_play = play;
        sceneView.SetPlayController(play);
        gameView.SetPlayController(play);
        inspector.SetPlayController(play);
        sceneTree.SetPlayController(play); // no scene edits while playing
        if (play) play->onSceneRestored = [this] { sceneTree.SetSelected(INVALID_ENTITY); };
    }

    // The scene document behind the File menu. sceneDirectory is where scene
    // files live (game/assets/scenes) — the dialogs start there and the Assets
    // panel lists it. Edits in the inspector / materials panel mark it dirty.
    void SetSceneDocument(SceneDocument* document, const char* sceneDirectory);

    // Closing the editor (window X, File > Exit): asks about unsaved changes
    // first. The main loop exits once ExitApproved() returns true.
    void RequestExit();

    // Files dropped from Explorer onto the window at clientX, clientY (window
    // client coordinates, from WM_DROPFILES). The Content Browser imports
    // them if they landed on it; otherwise a toast says where to drop.
    void HandleDroppedFiles(const std::vector<std::string>& files, float clientX, float clientY);
    [[nodiscard]] bool ExitApproved() const { return m_exitApproved; }

    void SetOffscreenHandles(D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        sceneView.SetOffscreenHandles(cpu, gpu);
    }

    // Call once per frame before BeginFrame: moves the editor camera. The
    // camera matrices are set per view by sceneView.ApplyCamera() /
    // gameView.ApplyCamera() after each BeginView.
    // The Scene view reads its billboard and gizmo options straight from the
    // user settings (Editor billboards, step 6): handed over here, before its
    // Update bakes the icon atlas at the set size. Its Show menu writes them,
    // and they autosave with the other preferences.
    void Update(float dt) {
        sceneView.SetBillboardSettings(&settings.Get<EditorBillboardSettings>());
        sceneView.SetGameViewAspect(gameView.AspectRatio()); // camera gizmos at the Game view's shape
        sceneView.Update(dt);
    }

    // The Scene view panel's image size from last frame.
    [[nodiscard]] ImVec2 GetSceneViewSize() const { return sceneView.GetSize(); }

    // UUID ↔ source path table for every source asset (tooling / display only)
    [[nodiscard]] const AssetDatabase& GetAssetDatabase() const { return m_assetDatabase; }

    // Warning toast if the current scene references meshes or material textures
    // that no longer exist in the asset database. Silent when everything resolves.
    // Called after every successful Open; main.cpp calls it for the startup scene.
    void ReportMissingAssets(const std::string& sceneName);

    // Phase 19, Step 4: if the open scene has an old-style materials table,
    // turn it into .noxmat assets (reusing identical existing ones) and point
    // the references at them, with an Info toast. A no-op otherwise. Called
    // after every Open; needs the asset pipeline (without it, a Warning toast
    // explains why the scene can't be saved).
    void MigrateLegacyMaterials();

    // The scene main() opens at startup (Phase 21, Step 3): the last open
    // scene if it still exists, else fallback; empty if neither exists
    [[nodiscard]] std::string StartupScene(const std::string& fallback) const;

    // Project settings (Phase 21, Step 5): game/project.noxproject
    [[nodiscard]] std::string ProjectStartupScene() const;   // full path, empty if unset
    [[nodiscard]] bool ProjectSettingsDirty() const { return m_projectSaved.HasUnsaved(settings); }
    bool SaveProjectSettings();
    void RevertProjectSettings();

private:
    // Non-static: the menu bar reads the debug draw module's settings.
    void SetupDockspace();

    // ── Window layout (persisted in .nox/imgui.ini) ────────────────────────
    // ImGui saves the docking layout itself; which panels are open is saved
    // in the same file by a "[NoxPanels]" handler, so the whole layout lives
    // in one place and one reset clears all of it.
    void BuildDefaultLayout(unsigned int dockspaceId);
    void ResetLayout();            // the default dock layout and open panels, next frame
    void RegisterPanelIniHandler(); // before the first NewFrame (ImGui loads the .ini there)
    void TrackPanelOpenState();    // every frame: an opened / closed panel marks the .ini dirty
    static void* PanelIniReadOpen(ImGuiContext*, ImGuiSettingsHandler*, const char* name);
    static void  PanelIniReadLine(ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line);
    static void  PanelIniWriteAll(ImGuiContext*, ImGuiSettingsHandler*, ImGuiTextBuffer* buffer);
    void DrawMainMenuBar();
    void DrawDebugMenu();

    // ── Scene files ────────────────────────────────────────────────────────
    // Anything that would replace the scene goes through RequestSceneAction:
    // with unsaved changes it opens the Save / Discard / Cancel prompt first.
    enum class SceneAction { None, New, Open, OpenPath, Exit };
    void RequestSceneAction(SceneAction action, const std::string& path = {});
    void PerformSceneAction(SceneAction action, const std::string& path);
    void DrawUnsavedChangesPopup();
    void HandleFileShortcuts();

    // Edit > Undo / Redo and their shortcuts: one step, a toast if it failed,
    // and the selection cleared if its entity went away (Phase 20)
    void UndoRedo(bool undo);

    // User settings → camera, gizmo snaps, outline (every frame), and the
    // debounced save of %APPDATA%/Nox/user_settings.json
    void ApplyUserSettings();
    void SaveUserSettings();

    // Editor state (Phase 21, Step 3): <repo>/.nox/editor_state.json.
    void TrackEditorState();       // every frame: scene switch, camera, Content Browser
    void SaveEditorState();
    void UpdateWindowTitle();

    bool Save();   // Save As when the scene has no file yet; false if cancelled or failed
    bool SaveAs();

    // Materials with unsaved edits count as unsaved work, like the scene itself
    [[nodiscard]] bool HasUnsavedWork() const;
    // What the unsaved-changes prompt's Save does: every dirty material, and
    // the scene if IT has unsaved changes (a clean scene isn't rewritten, and
    // an untitled clean one doesn't ask for a file name). False if cancelled
    // or failed.
    bool SaveUnsaved();
    void InitMaterialEditor(); // once the registry is known and the watcher runs

    // Win32 file dialogs; empty string when cancelled
    [[nodiscard]] std::string ShowOpenDialog() const;
    [[nodiscard]] std::string ShowSaveDialog() const;

    [[nodiscard]] bool IsEditing() const { return !m_play || m_play->IsEditing(); }

    // Prints a sample of every log level/format to stdout and stderr, to check
    // the Console panel's capture, colouring and filtering. Debug > Print Test Logs.
    static void PrintTestLogs();

    // Toasts the result of an Open, plus missing-asset warnings on success
    void NotifySceneOpened(const SceneResult& result);

    // Lighting (step 6): every frame, a warning toast when the scene starts
    // having several directional lights or environments (only the first of
    // each is used). Once per problem, not per frame: LightingWarningTracker.
    // Reset when the document's scene is replaced, so an opened scene that
    // already has the problem still warns.
    void CheckLighting();
    RenderSystem::LightingWarningTracker m_lightingWarnings;
    std::vector<PointLight>              m_lightingScratch; // CollectLighting's storage, reused every frame

    // ── Notification sources ──────────────────────────────────────────────
    // Asset event subscribers (main thread, via AssetWatcher::FlushEvents)
    static void OnAssetUpdated(const void* data, void* user);
    static void OnAssetAdded(const void* data, void* user);
    static void OnAssetRemoved(const void* data, void* user);
    static void OnAssetMoved(const void* data, void* user);
    static void OnAssetCookFailed(const void* data, void* user);
    static void OnAssetFileOp(const void* data, void* user); // toasts failed Content Browser file operations
    // IScripting callbacks (main thread, after a hot reload succeeds / fails)
    static void OnGameReloaded(void* user);
    static void OnGameReloadFailed(void* user, const char* reason);
    static void OnGameBeforeUnload(void* user);

    // Game components by field name, from before the old game.dll unloaded
    // until the reload finished (Phase 17, Step 6)
    SceneSerializer::ComponentSnapshot m_reloadSnapshot;
    void RestoreReloadSnapshot();

    AssetDatabase        m_assetDatabase;
    AssetWatcher         m_assetWatcher;
    bool                 m_watcherRunning = false; // Init succeeded: file requests will be carried out
    EventBus*            m_eventBus  = nullptr;
    IScene*              m_scene     = nullptr;
    MaterialRegistry*    m_materials = nullptr;
    IScripting*          m_scripting = nullptr;
    IDebugDraw*          m_debugDraw = nullptr;
    PlayController*      m_play      = nullptr;

    void*          m_hwnd          = nullptr;
    SceneDocument* m_document      = nullptr;
    std::string    m_sceneDirectory;
    SceneAction    m_pendingAction = SceneAction::None; // waiting for the unsaved-changes prompt
    std::string    m_pendingPath;
    bool           m_openUnsavedPopup = false;
    bool           m_exitApproved     = false;
    std::string    m_windowTitle;
    std::vector<EditorPanel*> m_panels;
    std::vector<bool>         m_panelDefaultOpen; // per m_panels entry, for Reset Layout
    std::vector<bool>         m_panelLastOpen;    // last frame's open flags
    bool                      m_layoutChecked = false; // first frame: the .ini's layout, or the default
    bool                      m_resetLayout   = false; // Reset Layout requested: rebuild next frame

    std::string      m_userSettingsPath;
    SettingsAutosave m_userAutosave{SettingsScope::User};

    std::string      m_editorStatePath;  // empty: not persisted (no project root)
    std::string      m_iniPath;          // .nox/imgui.ini — ImGui keeps the pointer
    std::string      m_trackedScene;     // normalized path whose camera the editor camera is
    bool             m_trackingStarted = false;
    std::string      m_projectSettingsPath;
    SettingsAutosave m_projectSaved{SettingsScope::Project}; // only for "changed since saved" — never autosaves
    SettingsAutosave m_stateAutosave{SettingsScope::EditorState, 30.f}; // crash-safe within 30 s
};