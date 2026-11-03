#include "editor_ui.hpp"
#include <filesystem>
#include "scene_serializer.hpp"
#include "material_migration.hpp"
#include "file_utils.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <thread>
#include <vector>

#include "editor_icons.hpp"
#include "editor_theme.hpp"
#include <ImGuizmo.h>
#include "log.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <commdlg.h>
#include <filesystem>

// ── Notification helpers ───────────────────────────────────────────────────
namespace {
    // Success toast with the scene name, or an error toast with the reason
    void NotifySceneResult(Notifications& n, const SceneResult& r, const char* okTitle,
                           const char* failTitle, const std::string& name) {
        if (r.ok) n.Push(ToastType::Success, okTitle, name);
        else      n.Push(ToastType::Error, failTitle, r.message);
    }

    // The lighting warnings (CheckLighting), also used by Debug > Test Toasts
    std::string SeveralDirectionalMessage(const uint32_t count) {
        return std::format("{} entities have a nox.DirectionalLight - only the first one lights the scene. "
                           "Remove the component from the others.", count);
    }

    std::string SeveralEnvironmentsMessage(const uint32_t count) {
        return std::format("{} entities have a nox.Environment - only the first one is used. "
                           "Remove the component from the others.", count);
    }
}

// ── Menu helpers ───────────────────────────────────────────────────────────
namespace {
    // "<icon>  text" for a menu item, or plain text without the icon font.
    // `id` keeps the item's ImGui ID fixed while the text changes (Undo/Redo).
    std::string MenuLabel(const char* icon, const std::string& text, const char* id = nullptr) {
        std::string label = nox::editor::IconsLoaded() ? std::format("{}  {}", icon, text) : text;
        if (id) label += std::string("###") + id;
        return label;
    }
}

// ── Dialog helpers ─────────────────────────────────────────────────────────
namespace {
    // A "×" close button in the top-right corner of the current window,
    // vertically centred on a line that starts at screen y `lineY` and is
    // `lineHeight` tall (e.g. a heading). Drawn with lines, so it needs no
    // glyph in the font. Returns true when clicked. Doesn't move the cursor.
    // (boxMin/boxMax, not min/max: <Windows.h> defines min and max as macros)
    bool DrawCloseButton(const float lineY, const float lineHeight) {
        const float  dpi  = nox::editor::GetDpiScale();
        const float  size = 28.0f * dpi;                 // hit area / hover square
        const float  arm  = 6.0f * dpi;                  // half-length of each stroke
        const ImVec2 windowPos  = ImGui::GetWindowPos();
        const float  windowW    = ImGui::GetWindowWidth();
        const float  rightInset = 12.0f * dpi;

        const ImVec2 boxMin(windowPos.x + windowW - rightInset - size, lineY + (lineHeight - size) * 0.5f);
        const ImVec2 backup = ImGui::GetCursorScreenPos();

        ImGui::SetCursorScreenPos(boxMin);
        const bool clicked = ImGui::InvisibleButton("##close", ImVec2(size, size));
        const bool hovered = ImGui::IsItemHovered();
        const bool held    = ImGui::IsItemActive();
        ImGui::SetCursorScreenPos(backup);

        ImDrawList*  draw   = ImGui::GetWindowDrawList();
        const ImVec2 boxMax(boxMin.x + size, boxMin.y + size);
        const ImVec2 center((boxMin.x + boxMax.x) * 0.5f, (boxMin.y + boxMax.y) * 0.5f);

        if (hovered)
            draw->AddRectFilled(boxMin, boxMax, ImGui::GetColorU32(held ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered),
                                ImGui::GetStyle().FrameRounding);

        const ImU32 color = ImGui::GetColorU32(hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled);
        const float thick = 1.5f * dpi;
        draw->AddLine(ImVec2(center.x - arm, center.y - arm), ImVec2(center.x + arm, center.y + arm), color, thick);
        draw->AddLine(ImVec2(center.x + arm, center.y - arm), ImVec2(center.x - arm, center.y + arm), color, thick);

        if (hovered) ImGui::SetTooltip("Cancel (Esc)");
        return clicked;
    }
}

// ── Debug menu helpers ─────────────────────────────────────────────────────
namespace {
    // ── Test toasts ────────────────────────────────────────────────────────
    // Debug > Test Toasts: every type and edge case of the Notifications
    // widget, plus look-alikes of each real editor notification, for checking
    // layout, colours, wrapping, merging and stacking by eye.
    void DrawToastTestMenu(Notifications& n) {
        // One of each type
        if (ImGui::MenuItem("Info"))    n.Push(ToastType::Info,    "Info toast",    "Something happened in the background.");
        if (ImGui::MenuItem("Success")) n.Push(ToastType::Success, "Success toast", "The operation completed.");
        if (ImGui::MenuItem("Warning")) n.Push(ToastType::Warning, "Warning toast", "Something might need your attention.");
        if (ImGui::MenuItem("Error"))   n.Push(ToastType::Error,   "Error toast",   "Something went wrong.");
        if (ImGui::MenuItem("All Types")) {
            n.Push(ToastType::Info,    "Info toast",    "Something happened in the background.");
            n.Push(ToastType::Success, "Success toast", "The operation completed.");
            n.Push(ToastType::Warning, "Warning toast", "Something might need your attention.");
            n.Push(ToastType::Error,   "Error toast",   "Something went wrong.");
        }
        ImGui::Separator();

        // Layout edge cases
        if (ImGui::MenuItem("Title Only")) n.Push(ToastType::Info, "Toast without a message");
        if (ImGui::MenuItem("Long Message (Wrapping)"))
            n.Push(ToastType::Warning, "Long message",
                   "This message is deliberately long so it has to wrap over several lines. It checks that the "
                   "toast grows in height, that the stripe covers the full height, and that the stack above it "
                   "moves up to make room. game/assets/meshes/props/very_long_folder_name/really_long_file_name.obj");
        if (ImGui::MenuItem("Long Title"))
            n.Push(ToastType::Error, "A very long title that is much wider than a normal toast title would be",
                   "Checks what happens when the title is wider than the toast.");
        ImGui::Separator();

        // Behaviour
        if (ImGui::MenuItem("Merge (Same Toast x3)"))
            for (int i = 0; i < 3; ++i) n.Push(ToastType::Info, "Asset updated"); // one toast, "x3"
        if (ImGui::MenuItem("Overflow (8 Toasts)")) // only the newest 5 stay
            for (int i = 1; i <= 8; ++i) {
                char title[32];
                std::snprintf(title, sizeof(title), "Toast %d of 8", i);
                n.Push(static_cast<ToastType>(i % 4), title, "Oldest ones are dropped past the limit.");
            }
        if (ImGui::MenuItem("Clear All")) n.Clear();
        ImGui::Separator();

        // Look-alikes of the real notifications (no side effects)
        if (ImGui::BeginMenu("Editor Events")) {
            if (ImGui::MenuItem("Scene Saved"))    n.Push(ToastType::Success, "Scene saved", "default.noxscene");
            if (ImGui::MenuItem("Save Failed"))    n.Push(ToastType::Error, "Save failed", "could not open 'C:/scenes/test.noxscene' for writing");
            if (ImGui::MenuItem("Scene Loaded"))   n.Push(ToastType::Success, "Scene loaded", "default.noxscene");
            if (ImGui::MenuItem("Load Failed"))    n.Push(ToastType::Error, "Load failed", "entities[3].parent: 7 is not < 3");
            if (ImGui::MenuItem("New Scene"))      n.Push(ToastType::Info, "New scene");
            if (ImGui::MenuItem("Missing Assets")) n.Push(ToastType::Warning, "Missing assets",
                                                          "default.noxscene references 2 assets that no longer exist. "
                                                          "Select entities in the Inspector to see which.");
            if (ImGui::MenuItem("Several Directional Lights"))
                n.Push(ToastType::Warning, "Several directional lights", SeveralDirectionalMessage(2));
            if (ImGui::MenuItem("Several Environments"))
                n.Push(ToastType::Warning, "Several environments", SeveralEnvironmentsMessage(2));
            ImGui::Separator();
            if (ImGui::MenuItem("Asset Updated"))  n.Push(ToastType::Info, "Asset updated");
            if (ImGui::MenuItem("Asset Added"))    n.Push(ToastType::Info, "Asset added", "meshes/crate.obj");
            if (ImGui::MenuItem("Asset Removed"))  n.Push(ToastType::Warning, "Asset removed", "textures/old_brick.png");
            if (ImGui::MenuItem("Asset Moved"))    n.Push(ToastType::Info, "Asset moved", "meshes/props/crate.obj");
            if (ImGui::MenuItem("Cook Failed"))    n.Push(ToastType::Error, "Cook failed",
                                                          "meshes/broken.obj - fix and save the file to retry. "
                                                          "See the Console for details.");
            if (ImGui::MenuItem("Delete Failed"))  n.Push(ToastType::Error, "Delete failed",
                                                          "meshes/crate.obj - the Recycle Bin operation was "
                                                          "aborted (a file may be in use)");
            if (ImGui::MenuItem("Import Failed"))  n.Push(ToastType::Error, "Import failed",
                                                          "notes.txt - only .obj and .png files can be imported");
            if (ImGui::MenuItem("Rename Refused")) n.Push(ToastType::Warning, "Rename refused",
                                                          "crate.obj - Something with that name already exists here.");
            if (ImGui::MenuItem("Import Skipped")) n.Push(ToastType::Warning, "Import skipped",
                                                          "2 items skipped - only .obj and .png files can be imported");
            if (ImGui::MenuItem("Drop Outside"))   n.Push(ToastType::Warning, "Import",
                                                          "Drop files onto the Content Browser to import them.");
            if (ImGui::MenuItem("Materials Migrated")) n.Push(ToastType::Info, "Materials migrated",
                                                          "3 old materials became 2 new assets in materials/ "
                                                          "(1 reused). Save the scene to keep the change.");
            if (ImGui::MenuItem("Material Changed On Disk")) n.Push(ToastType::Warning, "Material changed on disk",
                                                          "stone was changed outside the editor while it has unsaved "
                                                          "edits. Your edits are kept: Save overwrites the file, "
                                                          "Revert loads the disk version.");
            ImGui::Separator();
            if (ImGui::MenuItem("Game Loaded"))    n.Push(ToastType::Success, "Game module loaded", "game.dll");
            if (ImGui::MenuItem("Game Reloaded"))  n.Push(ToastType::Success, "Game module reloaded", "game.dll");
            if (ImGui::MenuItem("Reload Failed"))  n.Push(ToastType::Error, "Game module reload failed",
                                                          "Could not load the new DLL (error 32). The old game keeps running.");
            ImGui::EndMenu();
        }
    }

    ImVec4 ToImVec4(const vec3& c) { return {c.x, c.y, c.z, 1.f}; }

    // One legend row: a small swatch followed by a label
    void LegendRow(const char* label, const vec3& color) {
        ImGui::ColorButton(label, ToImVec4(color),
                           ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker,
                           ImVec2(12.f, 12.f));
        ImGui::SameLine();
        ImGui::TextUnformatted(label);
    }

    // ── Test logs ──────────────────────────────────────────────────────────
    // Sample output for checking the Console panel by eye. Each group can be
    // printed on its own from Debug > Test Logs, or all at once.

    // Log:: API — level comes from the tag, text is shown without it
    void PrintLogApiTests() {
        Log::Debug("[Test] Log::Debug plain message");
        Log::Debug("[Test] Log::Debug formatted values entity={} pos=({:.1f}, {:.1f}, {:.1f})", 7, 1.f, 2.5f, -3.f);
        Log::Info("[Test] Log::Info plain message");
        Log::Info("[Test] Log::Info formatted values int={} float={:.2f} string='{}'", 42, 3.14159f, "hello");
        Log::Warning("[Test] Log::Warning texture '{}' not found, using fallback", "missing.png");
        Log::Error("[Test] Log::Error could not open '{}'", "broken.noxmesh");

        // Every line of a multi-line message gets the same level
        Log::Warning("[Test] Log::Warning multi-line, line 1\n[Test] Log::Warning multi-line, line 2");

        Log::Info("[Test] Log::Info long line for horizontal scrolling: "
                  "Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt "
                  "ut labore et dolore magna aliqua. Ut enim ad minim veniam, quis nostrud exercitation ullamco "
                  "laboris nisi ut aliquip ex ea commodo consequat.");
    }

    // Cases the old keyword guessing got wrong; with tags they come out right
    void PrintTagOverrideTests() {
        Log::Info("[Test] Info despite keywords: 0 errors, 0 failures, no asserts hit");
        Log::Warning("[Test] Warning without the keyword: asset reload took 120 ms");
        Log::Error("[Test] Error without a keyword: scene file is truncated");
        Log::Debug("[Test] Debug despite keywords: assert and error paths checked");
        Log::Info("[Test] Info with [WARN] in the middle of the line (only a leading tag counts)");
    }

    // Plain printf — no tag, so the level is still guessed from the text.
    // Kept to check the fallback for code that doesn't use Log:: yet.
    void PrintPlainPrintfTests() {
        // Info — no level keywords
        printf("[Test] printf plain message\n");
        printf("[Test] printf formatted values int=%d float=%.2f string='%s'\n", 42, 3.14159f, "hello");

        // Warnings — detected by the word "warn" (any case)
        printf("[Test] printf Warning: texture 'missing.png' not found, using fallback\n");
        printf("[Test] printf WARN: upper-case keyword is also a warning\n");

        // Errors — detected by error / fail / fatal / exception / assert
        printf("[Test] printf Error: could not open 'broken.noxmesh'\n");
        printf("[Test] printf Physics: body creation failed (body limit reached?)\n");
        printf("[Test] printf Fatal: this is only a test, nothing is actually wrong\n");

        // stderr is always an error, whatever the text says
        fprintf(stderr, "[Test] stderr: always shown as an error\n");

        // Line assembly edge cases
        printf("[Test] printf partial line written by one call... ");
        printf("and finished by a second one\n");
        printf("[Test] printf multi-line, line 1\n[Test] printf multi-line, line 2\n");
    }

    // Several threads logging at once — every line should arrive whole, with
    // no text from one thread spliced into another's line
    void PrintWorkerThreadTests() {
        constexpr int kThreads        = 4;
        constexpr int kLinesPerThread = 5;

        std::vector<std::thread> threads;
        threads.reserve(kThreads);
        for (int t = 0; t < kThreads; ++t) {
            threads.emplace_back([t] {
                for (int i = 0; i < kLinesPerThread; ++i) {
                    if (i == kLinesPerThread - 1)
                        Log::Warning("[Test] worker {} line {} (last line is a warning)", t, i);
                    else if (i == 0)
                        Log::Debug("[Test] worker {} line {} (first line is debug)", t, i);
                    else
                        Log::Info("[Test] worker {} line {}", t, i);
                }
            });
        }
        for (std::thread& thread : threads) thread.join();
    }
}

bool EditorUI::Init(void* hwnd, ID3D12Device* device, const int frame_count, const DXGI_FORMAT rtv_format,
                    ID3D12DescriptorHeap* srv_heap, const D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu,
                    const D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu,
                    EventBus* eventBus, const char* assetSourceDir, const char* assetOutputDir) {
    m_hwnd = hwnd;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

    // Editor state lives in <repo>/.nox (Phase 21, Step 3): the dock layout
    // (imgui.ini) and editor_state.json. An imgui.ini from before is moved
    // in once, so the layout survives the switch.
    {
        namespace fs = std::filesystem;
        std::error_code error;
        const fs::path  stateDir = fs::path(NOX_PROJECT_ROOT) / ".nox";
        fs::create_directories(stateDir, error);
        m_iniPath = (stateDir / "imgui.ini").string();
        if (!fs::exists(m_iniPath, error) && fs::exists("imgui.ini", error))
            fs::copy_file("imgui.ini", m_iniPath, error);
        io.IniFilename    = m_iniPath.c_str();
        m_editorStatePath = (stateDir / "editor_state.json").string();
    }

    // User settings first: the UI scale is applied with the theme
    settings.RegisterAll();
    m_userSettingsPath = UserSettings::DefaultPath();
    if (!m_userSettingsPath.empty()) {
        const SettingsLoadResult loaded =
            SettingsFile::Load(m_userSettingsPath.c_str(), settings, SettingsScope::User);
        if (loaded.warnings > 0)
            notifications.Push(ToastType::Warning, "Preferences partly reset to defaults", loaded.firstWarning);
    }
    m_userAutosave.MarkSaved(settings);
    preferences.SetSettings(&settings);
    projectSettings.SetSettings(&settings);

    // Project settings: committed with the game. A missing file is written
    // with the defaults right away, so there is something to commit.
    m_projectSettingsPath = NOX_PROJECT_FILE;
    {
        const SettingsLoadResult loaded =
            SettingsFile::Load(m_projectSettingsPath.c_str(), settings, SettingsScope::Project);
        if (loaded.warnings > 0)
            notifications.Push(ToastType::Warning, "Project settings partly reset to defaults", loaded.firstWarning);
        if (!loaded.found) SettingsFile::Save(m_projectSettingsPath.c_str(), settings, SettingsScope::Project);
    }
    m_projectSaved.MarkSaved(settings);
    projectSettings.isDirty  = [this] { return ProjectSettingsDirty(); };
    projectSettings.onSave   = [this] { SaveProjectSettings(); };
    projectSettings.onRevert = [this] { RevertProjectSettings(); };

    // Editor state: missing on first run (defaults, no warning); a broken
    // file just starts fresh — it is only where things were left
    if (!m_editorStatePath.empty())
        SettingsFile::Load(m_editorStatePath.c_str(), settings, SettingsScope::EditorState);
    m_stateAutosave.MarkSaved(settings);

    // Match the monitor's Windows scaling (1.0 at 100%, 1.5 at 150%, ...),
    // times the user's own UI scale
    nox::editor::ApplyEditorTheme(ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd) *
                                  settings.Get<EditorThemeSettings>().uiScale);
    io.Fonts->Build();

    // Panel tabs get their icon in front of the title (EditorPanel::GetName);
    // the window IDs ("###Scene Tree") are the same with or without it
    EditorPanel::SetIconProvider([](const char* label) -> const char* {
        return nox::editor::IconsLoaded() ? nox::editor::EditorIcons::ForPanel(label) : nullptr;
    });

    if (!ImGui_ImplWin32_Init(hwnd)) return false;
    if (!ImGui_ImplDX12_Init(device, frame_count, rtv_format, srv_heap, srv_cpu, srv_gpu)) return false;

    ImGui_ImplDX12_CreateDeviceObjects();

    // Wire the inspector to read selection from the scene tree
    inspector.SetSceneTree(&sceneTree);

    // The Materials panel's texture picker lists what's loaded in the registry,
    // named through the asset database
    materials.SetAssetDatabase(&m_assetDatabase);
    materials.SetAssetWatcher(&m_assetWatcher);
    inspector.SetAssetDatabase(&m_assetDatabase); // mesh picker, missing-asset warnings

    // The Content Browser's tile size and folder come from the editor state
    contentBrowser.SetTileSize(settings.Get<EditorSessionState>().tileSize);
    contentBrowser.RestoreFolder(settings.Get<EditorSessionState>().contentFolder);
    contentBrowser.SetWindowHandle(hwnd);

    // Each view's view mode, from where it was left (TrackEditorState keeps it)
    sceneView.viewMode = ViewModeFromIndex(settings.Get<EditorSessionState>().sceneViewMode);
    gameView.viewMode  = ViewModeFromIndex(settings.Get<EditorSessionState>().gameViewMode);

    // ── Asset pipeline ─────────────────────────────────────────────────────
    // BeginFrame drains the watcher's queue into this bus every frame, so it
    // must be stored before anything can queue an event.
    m_eventBus = eventBus;

    if (assetSourceDir && assetOutputDir && eventBus) {
        // 1. Startup scan on the main thread: creates missing .meta files and
        //    resolves duplicate UUIDs, before the watcher thread exists
        if (!m_assetDatabase.Scan(assetSourceDir, assetOutputDir)) {
            Log::Error("EditorUI: asset scan of '{}' failed", assetSourceDir);
            notifications.Push(ToastType::Error, "Asset scan failed", assetSourceDir);
        }
        Log::Info("EditorUI: {} assets in '{}' ({} warnings)", m_assetDatabase.Count(), assetSourceDir,
                  m_assetDatabase.Warnings().size());

        // 2. The database follows the watcher's events from here on
        m_assetDatabase.Subscribe(eventBus);

        // 3. The watcher takes over the table (Decision 7); its first poll cooks
        //    everything stale synchronously, before the game loads any asset
        //    (warnings the startup scan already logged aren't logged again)
        m_watcherRunning = m_assetWatcher.Init(assetSourceDir, assetOutputDir, m_assetDatabase.Snapshot(), 500,
                                               true, m_assetDatabase.Warnings());
        if (!m_watcherRunning) {
            Log::Error("EditorUI: AssetWatcher::Init failed - asset hot-reload unavailable");
            notifications.Push(ToastType::Warning, "Asset hot-reload unavailable",
                               "The asset watcher failed to start. See the Console for details.");
        }

        assets.SetWatcher(&m_assetWatcher);
        assets.SetAssetDatabase(&m_assetDatabase);

        // The Content Browser follows the same events and queues its file
        // operations on the same watcher (Phase 18, Decision 2)
        contentBrowser.Init(&m_assetWatcher, &m_assetDatabase, eventBus);
        contentBrowser.onShowInAssets = [this](const AssetID id) { assets.RevealAsset(id); };
        contentBrowser.onRefused      = [this](const char* title, const std::string& message) {
            notifications.Push(ToastType::Warning, title, message);
        };

        // 4. Toasts for asset changes. The watcher's synchronous first poll has
        //    already queued its events; they are flushed (and toasted) in the
        //    first BeginFrame, so startup cook failures show up too.
        eventBus->Subscribe(EVENT_ASSET_UPDATED,     &EditorUI::OnAssetUpdated,    this);
        eventBus->Subscribe(EVENT_ASSET_ADDED,       &EditorUI::OnAssetAdded,      this);
        eventBus->Subscribe(EVENT_ASSET_REMOVED,     &EditorUI::OnAssetRemoved,    this);
        eventBus->Subscribe(EVENT_ASSET_MOVED,       &EditorUI::OnAssetMoved,      this);
        eventBus->Subscribe(EVENT_ASSET_COOK_FAILED, &EditorUI::OnAssetCookFailed, this);
        eventBus->Subscribe(EVENT_ASSET_FILE_OP,     &EditorUI::OnAssetFileOp,     this);
    } else {
        Log::Warning("EditorUI: asset pipeline not started (missing event bus or asset directories) "
                     "- asset hot-reload unavailable");
        notifications.Push(ToastType::Warning, "Asset pipeline not started",
                           "Missing event bus or asset directories - asset hot-reload is unavailable.");
    }

    // Register panels in draw order — also the order of the Window menu
    m_panels = {&sceneTree,   &inspector, &materials,      &sceneView, &gameView,
                &performance, &assets,    &contentBrowser, &console,
                &preferences, &projectSettings}; // floating, closed until opened from Edit
    preferences.SetOpen(false);
    projectSettings.SetOpen(false);

    // The window layout: ImGui reads .nox/imgui.ini in the first NewFrame,
    // including which panels were open (RegisterPanelIniHandler)
    for (const EditorPanel* panel : m_panels) m_panelDefaultOpen.push_back(panel->IsOpen());
    RegisterPanelIniHandler();
    preferences.footerActions.push_back(
        {"Reset Layout", "Dock every panel back where it starts on a fresh install, and reopen the default panels",
         "Put every panel back in the default layout?\nYour current layout is replaced.", [this] { ResetLayout(); }});

    // Clicking in the Scene view selects like clicking in the Scene Tree
    // (Multi-select): Ctrl toggles, Shift adds, a plain click on empty space
    // clears. The tree reveals the primary.
    sceneView.onEntityPicked = [this](const EntityID entity) {
        const ImGuiIO& pickIo = ImGui::GetIO();
        sceneTree.GetSelection().Click(entity, pickIo.KeyCtrl, pickIo.KeyShift);
        sceneTree.RevealPrimary();
    };

    // Meshes dropped from the Content Browser became entities: select all of
    // them (the last one is primary) and mark the scene dirty
    sceneView.onEntitiesCreated = [this](const std::vector<EntityID>& created) {
        sceneTree.SelectAll(created);
        if (m_document) m_document->MarkDirty();
    };

    // A material dropped onto an entity in the Scene view: select it, scene changed
    sceneView.onMaterialAssigned = [this](const EntityID entity) {
        sceneTree.SetSelected(entity);
        if (m_document) m_document->MarkDirty();
    };

    // Double-clicking a material tile edits it in the Materials panel
    contentBrowser.onOpenMaterial = [this](const AssetID id) { materials.Select(id); };

    // The gizmo edits the selection's primary, with the same follow-up as
    // an Inspector transform edit: mark the scene dirty, and while playing
    // move the entity's physics body along
    sceneView.getSelected       = [this] { return sceneTree.GetSelected(); };
    // ...and the outline, billboard tint and light / camera shapes cover the
    // whole selection (Multi-select, step 3)
    sceneView.getSelection = [this]() -> const std::vector<EntityID>& {
        return sceneTree.GetSelection().Entities();
    };
    sceneView.onTransformEdited = [this](const EntityID entity) {
        if (m_play) m_play->OnTransformEdited(entity);
        if (m_document) m_document->MarkDirty();
    };

    return true;
}

void EditorUI::Shutdown() {
    if (m_userAutosave.HasUnsaved(settings)) SaveUserSettings(); // don't wait for the debounce
    TrackEditorState(); // the camera's final pose
    SaveEditorState();
    contentBrowser.Shutdown(); // unsubscribes from the bus
    materialEditor.Shutdown();
    if (m_eventBus) {
        m_eventBus->Unsubscribe(EVENT_ASSET_UPDATED,     &EditorUI::OnAssetUpdated);
        m_eventBus->Unsubscribe(EVENT_ASSET_ADDED,       &EditorUI::OnAssetAdded);
        m_eventBus->Unsubscribe(EVENT_ASSET_REMOVED,     &EditorUI::OnAssetRemoved);
        m_eventBus->Unsubscribe(EVENT_ASSET_MOVED,       &EditorUI::OnAssetMoved);
        m_eventBus->Unsubscribe(EVENT_ASSET_COOK_FAILED, &EditorUI::OnAssetCookFailed);
        m_eventBus->Unsubscribe(EVENT_ASSET_FILE_OP,     &EditorUI::OnAssetFileOp);
    }

    // Carries out what is still queued — a material saved just before Exit
    m_assetWatcher.Shutdown();
    m_assetDatabase.Unsubscribe();

    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
}

void EditorUI::BeginFrame() {
    // Drain any events queued by the asset watcher thread and dispatch them
    // onto the EventBus now that we're on the main thread.
    m_assetWatcher.FlushEvents(m_eventBus);

    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    ImGuizmo::BeginFrame(); // after NewFrame, before any panel draws a gizmo

    // No history while playing: Play edits are thrown away by Stop
    undoStack.SetFrozen(!IsEditing());
    ApplyUserSettings();
    TrackEditorState();
    if (m_play) {
        const auto& physics = settings.Get<ProjectPhysicsSettings>();
        m_play->SetPhysicsSettings(physics.gravity, physics.stepRate);
    }

    SetupDockspace();
    HandleFileShortcuts();

    for (EditorPanel* panel : m_panels) {
        panel->Tick();                       // always — e.g. Console keeps draining logs
        if (panel->IsOpen()) panel->Draw();  // only open panels submit a window
    }
    TrackPanelOpenState();
    CheckLighting(); // after the panels: this frame's Inspector edits are in

    DrawUnsavedChangesPopup();
    notifications.Draw(); // last, so toasts sit on top of every panel
    UpdateWindowTitle();
}

void EditorUI::EndFrame(ID3D12GraphicsCommandList* commandList) {
    ImGui::Render();
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), commandList);
}

void EditorUI::SetupDockspace() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::SetNextWindowViewport(vp->ID);

    constexpr ImGuiWindowFlags host_flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                            ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_MenuBar |
                                            // A click on the dock area must not raise the host (and every
                                            // docked panel with it) over floating windows such as Preferences
                                            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("##DockspaceHost", nullptr, host_flags);
    ImGui::PopStyleVar(2);

    // The layout from .nox/imgui.ini when there is one (ImGui loaded it in
    // NewFrame, before this); the default layout on a first run or after
    // Reset Layout. Checked before DockSpace(), which would create the node.
    const ImGuiID dockspaceId = ImGui::GetID("MainDockspace");
    const bool    buildDefault = m_resetLayout || (!m_layoutChecked && ImGui::DockBuilderGetNode(dockspaceId) == nullptr);
    m_layoutChecked = true;
    m_resetLayout   = false;

    ImGui::DockSpace(dockspaceId, ImVec2(0, 0), ImGuiDockNodeFlags_PassthruCentralNode);
    if (buildDefault) BuildDefaultLayout(dockspaceId);

    DrawMainMenuBar();
    ImGui::End();
}

void EditorUI::BuildDefaultLayout(const unsigned int dockspaceIdIn) {
    const ImGuiViewport* vp           = ImGui::GetMainViewport();
    ImGuiID              dockspace_id = dockspaceIdIn;
    ImGui::DockBuilderRemoveNode(dockspace_id);
    ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_PassthruCentralNode);
    ImGui::DockBuilderSetNodeSize(dockspace_id, vp->Size);

    const ImGuiID dock_left =
            ImGui::DockBuilderSplitNode(dockspace_id, ImGuiDir_Left, 0.2f, nullptr, &dockspace_id);
    const ImGuiID dock_right = ImGui::DockBuilderSplitNode(dockspace_id, ImGuiDir_Right, 0.25f, nullptr,
                                                           &dockspace_id);

    // Console along the bottom of the centre column, under the viewport
    const ImGuiID dock_bottom = ImGui::DockBuilderSplitNode(dockspace_id, ImGuiDir_Down, 0.28f, nullptr,
                                                            &dockspace_id);

    // Split the right column: Performance on top, Inspector below
    ImGuiID dock_right_bottom;
    const ImGuiID dock_right_top = ImGui::DockBuilderSplitNode(dock_right, ImGuiDir_Up, 0.3f, nullptr,
                                                               &dock_right_bottom);

    // Split the left column: Scene Tree on top, Assets below
    ImGuiID dock_left_bottom;
    const ImGuiID dock_left_top = ImGui::DockBuilderSplitNode(dock_left, ImGuiDir_Up, 0.6f, nullptr,
                                                              &dock_left_bottom);

    // Window names come from the panels, so a title is defined in one place.
    // Docking a closed panel only decides where it lands when it's opened.
    ImGui::DockBuilderDockWindow(sceneTree.GetName(),   dock_left_top);
    ImGui::DockBuilderDockWindow(assets.GetName(),      dock_left_bottom);
    ImGui::DockBuilderDockWindow(materials.GetName(),   dock_left_bottom); // tab next to Assets
    ImGui::DockBuilderDockWindow(performance.GetName(), dock_right_top);
    ImGui::DockBuilderDockWindow(inspector.GetName(),   dock_right_bottom);
    ImGui::DockBuilderDockWindow(console.GetName(),     dock_bottom);
    // The Content Browser needs width for its tree + grid, so it gets the
    // bottom strip as a tab next to the Console (the Assets panel's
    // column is too narrow)
    ImGui::DockBuilderDockWindow(contentBrowser.GetName(), dock_bottom);
    ImGui::DockBuilderDockWindow(sceneView.GetName(),    dockspace_id);
    ImGui::DockBuilderDockWindow(gameView.GetName(),    dockspace_id); // tab next to Scene
    ImGui::DockBuilderFinish(dockspace_id);
    ImGui::MarkIniSettingsDirty();
}

void EditorUI::ResetLayout() {
    m_resetLayout = true;
    for (size_t i = 0; i < m_panels.size(); ++i) m_panels[i]->SetOpen(m_panelDefaultOpen[i]);
    preferences.SetOpen(true); // the reset was clicked there: don't pull it away
    notifications.Push(ToastType::Success, "Layout reset to the default");
}

// ── Panel open state in imgui.ini ──────────────────────────────────────────
//     [NoxPanels][Open]
//     Scene Tree=1
//     Preferences=0
// A panel missing from the file keeps its default; an unknown name is ignored.
// Keyed by the plain label (GetLabel), not the window name with its icon.

void EditorUI::RegisterPanelIniHandler() {
    ImGuiSettingsHandler handler;
    handler.TypeName   = "NoxPanels";
    handler.TypeHash   = ImHashStr("NoxPanels");
    handler.ReadOpenFn = &EditorUI::PanelIniReadOpen;
    handler.ReadLineFn = &EditorUI::PanelIniReadLine;
    handler.WriteAllFn = &EditorUI::PanelIniWriteAll;
    handler.UserData   = this;
    ImGui::AddSettingsHandler(&handler);
}

void* EditorUI::PanelIniReadOpen(ImGuiContext*, ImGuiSettingsHandler* handler, const char* name) {
    return std::strcmp(name, "Open") == 0 ? handler->UserData : nullptr;
}

void EditorUI::PanelIniReadLine(ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line) {
    auto*       ui     = static_cast<EditorUI*>(entry);
    const char* equals = std::strrchr(line, '=');
    if (!equals || (equals[1] != '0' && equals[1] != '1')) return;
    const std::string name(line, equals);
    for (EditorPanel* panel : ui->m_panels)
        if (name == panel->GetLabel()) panel->SetOpen(equals[1] == '1');
}

void EditorUI::PanelIniWriteAll(ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* buffer) {
    const auto* ui = static_cast<const EditorUI*>(handler->UserData);
    buffer->appendf("[%s][Open]\n", handler->TypeName);
    for (const EditorPanel* panel : ui->m_panels) buffer->appendf("%s=%d\n", panel->GetLabel(), panel->IsOpen() ? 1 : 0);
    buffer->append("\n");
}

void EditorUI::TrackPanelOpenState() {
    // Closing a panel isn't a layout change ImGui notices: mark the .ini so
    // its periodic save (and the one on exit) writes it
    bool changed = m_panelLastOpen.size() != m_panels.size();
    m_panelLastOpen.resize(m_panels.size());
    for (size_t i = 0; i < m_panels.size(); ++i) {
        if (m_panelLastOpen[i] != m_panels[i]->IsOpen()) changed = true;
        m_panelLastOpen[i] = m_panels[i]->IsOpen();
    }
    if (changed) ImGui::MarkIniSettingsDirty();
}

void EditorUI::DrawMainMenuBar() {
    namespace EditorIcons = nox::editor::EditorIcons;
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            // Scene files can't change while playing: Stop restores the
            // snapshot and would silently throw a newly opened scene away
            ImGui::BeginDisabled(!m_document || !IsEditing());
            if (ImGui::MenuItem(MenuLabel(EditorIcons::NewFile, "New Scene").c_str(), "Ctrl+N"))
                RequestSceneAction(SceneAction::New);
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Open, "Open Scene...").c_str(), "Ctrl+O"))
                RequestSceneAction(SceneAction::Open);
            ImGui::Separator();
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Save, "Save Scene").c_str(), "Ctrl+S")) Save();
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Save, "Save Scene As...").c_str(), "Ctrl+Shift+S")) SaveAs();
            ImGui::EndDisabled();
            ImGui::Separator();
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Exit, "Exit").c_str(), "Alt+F4")) RequestExit();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            // Labelled with the step they apply: "Undo Move "Box"". Disabled
            // while playing (the stack is frozen) or with nothing to apply.
            const std::string undoLabel = undoStack.UndoLabel();
            const std::string redoLabel = undoStack.RedoLabel();
            const std::string undoItem  = undoLabel.empty() ? "Undo" : "Undo " + undoLabel;
            const std::string redoItem  = redoLabel.empty() ? "Redo" : "Redo " + redoLabel;
            // "###" keeps the item's ID fixed while its text changes
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Undo, undoItem, "Undo").c_str(), "Ctrl+Z", false,
                                undoStack.CanUndo()))
                UndoRedo(true);
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Redo, redoItem, "Redo").c_str(), "Ctrl+Y", false,
                                undoStack.CanRedo()))
                UndoRedo(false);
            ImGui::Separator();
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Settings, "Preferences...").c_str())) preferences.Open();
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Project, "Project Settings...").c_str())) projectSettings.Open();
            if (!IsEditing()) ImGui::TextDisabled("Stop playing to undo or redo");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            // One item per registered panel. Passing the panel's open flag makes
            // ImGui show a checkmark and toggle it on click.
            for (EditorPanel* panel : m_panels)
                ImGui::MenuItem(panel->GetName(), nullptr, panel->OpenFlag());
            ImGui::Separator();
            if (ImGui::MenuItem(MenuLabel(EditorIcons::Layout, "Reset Layout").c_str())) ResetLayout();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Debug")) {
            DrawDebugMenu();
            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }
}

void EditorUI::DrawDebugMenu() {
    // Logging — independent of the debug draw module, so always available
    if (ImGui::BeginMenu("Test Logs")) {
        if (ImGui::MenuItem("Log:: API"))              PrintLogApiTests();
        if (ImGui::MenuItem("Tag Overrides Keywords")) PrintTagOverrideTests();
        if (ImGui::MenuItem("Plain printf (Fallback)")) PrintPlainPrintfTests();
        if (ImGui::MenuItem("Worker Threads"))         PrintWorkerThreadTests();
        ImGui::Separator();
        if (ImGui::MenuItem("All"))                    PrintTestLogs();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Test Toasts")) {
        DrawToastTestMenu(notifications);
        ImGui::EndMenu();
    }
    ImGui::Separator();

    DebugDrawSettings* debugSettings = m_debugDraw ? m_debugDraw->GetSettings() : nullptr;
    if (!debugSettings) {
        ImGui::MenuItem("Debug draw unavailable", nullptr, false, false);
        return;
    }

    // Master switch for every debug shape and label. The toggles below keep
    // their state while it is off, so turning it back on restores the view.
    ImGui::MenuItem("Show Debug Drawing", nullptr, &debugSettings->enabled);
    ImGui::Separator();

    ImGui::BeginDisabled(!debugSettings->enabled);

    // Passing a bool* makes ImGui draw a checkmark and flip the value on click.
    ImGui::MenuItem("Physics", nullptr, &debugSettings->physics);

    // Per-type filters are greyed out while the master toggle is off,
    // but keep their state so turning Physics back on restores them.
    ImGui::BeginDisabled(!debugSettings->physics);
    ImGui::Indent();
    ImGui::MenuItem("Dynamic",   nullptr, &debugSettings->physicsDynamic);
    ImGui::MenuItem("Static",    nullptr, &debugSettings->physicsStatic);
    ImGui::MenuItem("Kinematic", nullptr, &debugSettings->physicsKinematic);
    ImGui::Unindent();

    if (ImGui::BeginMenu("Legend")) {
        ImGui::SeparatorText("Shape");
        LegendRow("Box",     m_debugDraw->GetPhysicsColor(ShapeType::Box,     MotionType::Dynamic));
        LegendRow("Sphere",  m_debugDraw->GetPhysicsColor(ShapeType::Sphere,  MotionType::Dynamic));
        LegendRow("Capsule", m_debugDraw->GetPhysicsColor(ShapeType::Capsule, MotionType::Dynamic));

        ImGui::SeparatorText("Brightness (Box shown)");
        LegendRow("Dynamic",   m_debugDraw->GetPhysicsColor(ShapeType::Box, MotionType::Dynamic));
        LegendRow("Kinematic", m_debugDraw->GetPhysicsColor(ShapeType::Box, MotionType::Kinematic));
        LegendRow("Static",    m_debugDraw->GetPhysicsColor(ShapeType::Box, MotionType::Static));
        ImGui::EndMenu();
    }
    ImGui::EndDisabled();

    ImGui::Separator();
    ImGui::MenuItem("Custom Shapes", nullptr, &debugSettings->customShapes);
    ImGui::BeginDisabled(!debugSettings->customShapes);
    ImGui::Indent();
    ImGui::MenuItem("X-Ray (ignore depth)", nullptr, &debugSettings->customXRay);
    ImGui::Unindent();
    ImGui::EndDisabled();

    ImGui::MenuItem("Labels", nullptr, &debugSettings->labels);

    ImGui::EndDisabled(); // Show Debug Drawing

    ImGui::Separator();
    if (ImGui::MenuItem("Clear Timed Shapes")) m_debugDraw->Clear();
}

void EditorUI::PrintTestLogs() {
    PrintLogApiTests();
    PrintTagOverrideTests();
    PrintPlainPrintfTests();
    PrintWorkerThreadTests();
}

// ── Scene files ────────────────────────────────────────────────────────────

void EditorUI::SetSceneDocument(SceneDocument* document, const char* sceneDirectory) {
    m_document       = document;

    // Every recorded edit, undo and redo marks the scene dirty. The exact
    // answer is still HasUnsavedChanges (it compares text), so undoing back
    // to the saved state doesn't prompt about unsaved changes on exit.
    commands.onChanged = [this] { if (m_document) m_document->MarkDirty(); };
    m_sceneDirectory = sceneDirectory ? sceneDirectory : "";

    inspector.SetSceneDocument(document);
    sceneTree.SetSceneDocument(document);
    assets.SetSceneDirectory(m_sceneDirectory.c_str());
    assets.onOpenScene = [this](const std::string& path) {
        if (IsEditing()) RequestSceneAction(SceneAction::OpenPath, path);
    };

    contentBrowser.SetSceneDocument(document);
    contentBrowser.isEditing   = [this] { return IsEditing(); };
    contentBrowser.isMaterialDirty = [this](const AssetID& id) { return materialEditor.IsDirty(id); };
    contentBrowser.onOpenScene = [this](const std::string& path) {
        if (IsEditing()) RequestSceneAction(SceneAction::OpenPath, path); // asks about unsaved changes
    };
    contentBrowser.onSceneFileMoved = [this](const std::string& path) {
        if (m_document) m_document->SetPath(path);
    };

    if (document) {
        // Play-time edits are discarded by Stop, so they don't make the scene dirty
        document->isEditing       = [this] { return IsEditing(); };
        document->onSceneReplaced = [this] {
            sceneTree.SetSelected(INVALID_ENTITY);
            m_lightingWarnings.Reset(); // a scene opened with several suns still warns
        };
    }
}

void EditorUI::RequestExit() {
    // Leaving while playing: the play-time scene isn't the document, so put
    // the authored scene back before asking about unsaved changes
    if (m_play && !m_play->IsEditing()) m_play->Stop();
    RequestSceneAction(SceneAction::Exit);
}

void EditorUI::RequestSceneAction(const SceneAction action, const std::string& path) {
    // The exact check (serialized scene vs. last saved) — a missed MarkDirty
    // can't lose work, and an edit undone by hand doesn't prompt. Materials
    // with unsaved edits count too.
    if (HasUnsavedWork()) {
        m_pendingAction    = action;
        m_pendingPath      = path;
        m_openUnsavedPopup = true;
        return;
    }
    PerformSceneAction(action, path);
}

void EditorUI::PerformSceneAction(const SceneAction action, const std::string& path) {
    switch (action) {
        case SceneAction::None:
            break;
        case SceneAction::New:
            if (m_document) {
                m_document->New();
                undoStack.Clear(); // the history belongs to the old scene
                notifications.Push(ToastType::Info, "New scene");
            }
            break;
        case SceneAction::Open:
            if (const std::string chosen = ShowOpenDialog(); !chosen.empty() && m_document) {
                const SceneResult opened = m_document->Open(chosen.c_str()); // Open also logs
                if (opened.ok) undoStack.Clear();
                NotifySceneOpened(opened);
            }
            break;
        case SceneAction::OpenPath:
            if (m_document) {
                const SceneResult opened = m_document->Open(path.c_str());
                if (opened.ok) undoStack.Clear();
                NotifySceneOpened(opened);
            }
            break;
        case SceneAction::Exit:
            m_exitApproved = true;
            break;
    }
}

void EditorUI::DrawUnsavedChangesPopup() {
    constexpr const char* kPopup = "Unsaved Changes";

    // Sizes at 100% scaling, multiplied by the DPI scale
    const float dpi          = nox::editor::GetDpiScale();
    const float width        = 520.0f * dpi;
    const float buttonWidth  = 120.0f * dpi;
    const float buttonHeight = 36.0f * dpi;

    if (m_openUnsavedPopup) {
        ImGui::OpenPopup(kPopup);
        m_openUnsavedPopup = false;
    }

    // Centred on the editor window, fixed width, height fits the content
    const ImGuiViewport* mainViewport = ImGui::GetMainViewport(); // not "viewport": avoids confusion with the sceneView panel
    ImGui::SetNextWindowPos(mainViewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f));

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f * dpi, 20.0f * dpi));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f * dpi, 8.0f * dpi));
    const bool open = ImGui::BeginPopupModal(kPopup, nullptr,
                                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                             ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(2);
    if (!open) return;

    // Heading in the 24px bold font (the modal has no title bar of its own)
    ImFont* headingFont = nox::editor::GetHeadingFont();
    ImFont* largeFont   = nox::editor::GetLargeFont();
    if (headingFont) ImGui::PushFont(headingFont);
    const ImVec2 headingPos    = ImGui::GetCursorScreenPos();
    const float  headingHeight = ImGui::GetTextLineHeight();
    ImGui::TextUnformatted(kPopup);
    if (headingFont) ImGui::PopFont();

    // Close cross in the top-right corner, level with the heading: same as Cancel
    const bool closeClicked = DrawCloseButton(headingPos.y, headingHeight);
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 4.0f * dpi));

    // Body text and buttons in the 18px font
    if (largeFont) ImGui::PushFont(largeFont);

    const std::string          name           = m_document ? m_document->DisplayName() : "The scene";
    const bool                 sceneUnsaved   = m_document && m_document->HasUnsavedChanges();
    const std::vector<AssetID> dirtyMaterials = materialEditor.Dirty();
    ImGui::PushTextWrapPos(0.0f);
    if (sceneUnsaved) ImGui::Text("'%s' has unsaved changes.", name.c_str());
    if (!dirtyMaterials.empty()) {
        ImGui::Text("%zu material%s with unsaved changes:", dirtyMaterials.size(),
                    dirtyMaterials.size() == 1 ? "" : "s");
        constexpr size_t kShown = 5;
        for (size_t i = 0; i < dirtyMaterials.size() && i < kShown; ++i) {
            const AssetRecord* record = m_assetDatabase.Find(dirtyMaterials[i]);
            ImGui::BulletText("%s", record ? AssetDatabase::DisplayName(*record).c_str() : "(deleted)");
        }
        if (dirtyMaterials.size() > kShown) ImGui::TextDisabled("... and %zu more", dirtyMaterials.size() - kShown);
    }
    if (ProjectSettingsDirty()) ImGui::Text("The project settings have unsaved changes.");
    ImGui::TextDisabled("Do you want to save them before continuing? Discarded changes are lost.");
    ImGui::PopTextWrapPos();

    ImGui::Dummy(ImVec2(0.0f, 12.0f * dpi));

    auto finish = [this](const bool perform) {
        const SceneAction action = m_pendingAction;
        const std::string path   = m_pendingPath;
        m_pendingAction = SceneAction::None;
        m_pendingPath.clear();
        ImGui::CloseCurrentPopup();
        if (perform) PerformSceneAction(action, path);
    };

    // Close cross / Escape: cancel, nothing happens
    if (closeClicked || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) finish(false);

    // Buttons right-aligned: Discard, Save (primary, accent-coloured)
    const ImGuiStyle& style  = ImGui::GetStyle();
    const float       row    = buttonWidth * 2.0f + style.ItemSpacing.x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - row);

    const ImVec2 buttonSize(buttonWidth, buttonHeight);
    if (ImGui::Button("Discard", buttonSize)) {
        materialEditor.RevertAll(); // back to what is on disk, before the action replaces anything
        if (ProjectSettingsDirty()) RevertProjectSettings();
        finish(true);
    }
    ImGui::SameLine();

    ImGui::PushStyleColor(ImGuiCol_Button,        style.Colors[ImGuiCol_SliderGrab]);        // accent
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, style.Colors[ImGuiCol_SeparatorHovered]);  // accent, lighter
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  style.Colors[ImGuiCol_SliderGrabActive]);  // accent, darker
    const bool save = ImGui::Button("Save", buttonSize) ||
                      ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    ImGui::PopStyleColor(3);
    // Only continue if the save really happened (not cancelled, not failed)
    if (save && SaveUnsaved()) finish(true);

    if (largeFont) ImGui::PopFont();
    ImGui::EndPopup();
}

void EditorUI::HandleFileShortcuts() {
    if (!m_document || !IsEditing()) return;
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.KeyCtrl) return;

    // Undo / redo. A focused text field handles Ctrl+Z itself.
    if (!io.WantTextInput) {
        const bool redo = ImGui::IsKeyPressed(ImGuiKey_Y, true) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, true));
        const bool undo = !redo && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, true);
        if (undo || redo) {
            UndoRedo(undo);
            return;
        }
    }

    if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        if (io.KeyShift) SaveAs();
        else Save();
    } else if (ImGui::IsKeyPressed(ImGuiKey_O, false)) {
        RequestSceneAction(SceneAction::Open);
    } else if (ImGui::IsKeyPressed(ImGuiKey_N, false)) {
        RequestSceneAction(SceneAction::New);
    }
}

void EditorUI::ApplyUserSettings() {
    UserSettings::ApplyToCamera(settings, sceneView.camera);
    const auto& gizmo              = settings.Get<EditorGizmoSettings>();
    sceneView.gizmo.translateSnap  = gizmo.translateSnap;
    sceneView.gizmo.rotateSnap     = gizmo.rotateSnap;
    sceneView.gizmo.scaleSnap      = gizmo.scaleSnap;
    sceneView.outlineStyle         = UserSettings::OutlineFrom(settings);

    if (m_userAutosave.Update(settings, ImGui::GetIO().DeltaTime)) SaveUserSettings();
}

void EditorUI::SaveUserSettings() {
    if (m_userSettingsPath.empty()) return;
    if (SettingsFile::Save(m_userSettingsPath.c_str(), settings, SettingsScope::User))
        m_userAutosave.MarkSaved(settings);
    else
        notifications.Push(ToastType::Error, "Could not save preferences", m_userSettingsPath);
}

std::string EditorUI::ProjectStartupScene() const {
    return ProjectSettings::StartupScenePath(settings, NOX_ASSET_SOURCE_DIR);
}

bool EditorUI::SaveProjectSettings() {
    if (!SettingsFile::Save(m_projectSettingsPath.c_str(), settings, SettingsScope::Project)) {
        notifications.Push(ToastType::Error, "Project settings not saved", m_projectSettingsPath);
        return false;
    }
    m_projectSaved.MarkSaved(settings);
    notifications.Push(ToastType::Success, "Project settings saved");
    return true;
}

void EditorUI::RevertProjectSettings() {
    SettingsFile::Load(m_projectSettingsPath.c_str(), settings, SettingsScope::Project);
    m_projectSaved.MarkSaved(settings);
}

std::string EditorUI::StartupScene(const std::string& fallback) const {
    return EditorState::StartupScene(settings, fallback, [](const std::string& path) {
        std::error_code error;
        return std::filesystem::is_regular_file(path, error);
    });
}

void EditorUI::TrackEditorState() {
    // The open scene changed (Open, New, Save As, a move in the Content
    // Browser): the camera's pose so far belongs to the old scene, and the
    // new one gets back where it was left
    const std::string current =
        m_document && m_document->HasPath() ? EditorState::NormalizePath(m_document->Path()) : std::string();
    if (!m_trackingStarted || current != m_trackedScene) {
        if (m_trackingStarted && !m_trackedScene.empty())
            EditorState::RememberCamera(settings, m_trackedScene, EditorState::PoseOf(sceneView.camera));
        if (EditorState::CameraPose pose; EditorState::FindCamera(settings, current, &pose))
            EditorState::Apply(pose, sceneView.camera);
        m_trackedScene    = current;
        m_trackingStarted = true;
        EditorState::SetLastScene(settings, current);
    }

    // Kept current every frame, so the periodic save has it after a crash
    if (!m_trackedScene.empty())
        EditorState::RememberCamera(settings, m_trackedScene, EditorState::PoseOf(sceneView.camera));
    settings.Get<EditorSessionState>().tileSize      = contentBrowser.TileSize();
    settings.Get<EditorSessionState>().sceneViewMode = static_cast<uint32_t>(sceneView.viewMode);
    settings.Get<EditorSessionState>().gameViewMode  = static_cast<uint32_t>(gameView.viewMode);
    EditorState::SetContentFolder(settings, contentBrowser.CurrentFolder());

    if (m_stateAutosave.Update(settings, ImGui::GetIO().DeltaTime)) SaveEditorState();
}

void EditorUI::SaveEditorState() {
    if (m_editorStatePath.empty()) return;
    // No toast on failure: it is logged, and losing where the camera was is harmless
    if (SettingsFile::Save(m_editorStatePath.c_str(), settings, SettingsScope::EditorState))
        m_stateAutosave.MarkSaved(settings);
}

void EditorUI::UndoRedo(const bool undo) {
    if (!IsEditing()) return;
    const UndoStack::Result result = undo ? commands.Undo() : commands.Redo();
    if (result.status == UndoStack::Status::Failed)
        notifications.Push(ToastType::Warning, undo ? "Could not undo" : "Could not redo",
                           result.label + " - what it changed no longer exists; the step was dropped");

    // An undone create (or redone delete) can take selected entities with it:
    // drop them now, before the panels draw (the Scene Tree's Tick also does)
    sceneTree.GetSelection().Prune(m_scene);
}

bool EditorUI::HasUnsavedWork() const {
    return (m_document && m_document->HasUnsavedChanges()) || materialEditor.DirtyCount() > 0 ||
           ProjectSettingsDirty();
}

bool EditorUI::SaveUnsaved() {
    materialEditor.SaveAll(); // queued on the watcher; each '*' clears when its write is confirmed
    if (ProjectSettingsDirty() && !SaveProjectSettings()) return false;
    if (m_document && m_document->HasUnsavedChanges()) return Save();
    return true;
}

void EditorUI::InitMaterialEditor() {
    // Without the asset pipeline there is nowhere to save materials: the editor
    // stays uninitialised and refuses every edit
    if (!m_watcherRunning || !m_eventBus || !m_materials) return;
    materialEditor.isEditing = [this] { return IsEditing(); };
    materialEditor.onWarning = [this](const char* title, const std::string& message) {
        notifications.Push(ToastType::Warning, title, message);
    };
    materialEditor.Init(m_materials, &m_assetWatcher, &m_assetDatabase, m_eventBus, m_assetWatcher.SourceRoot());
    materials.SetMaterialEditor(&materialEditor);
    commands.SetMaterialEditor(&materialEditor, m_materials); // material edits are undo steps too
    materials.SetCommands(&commands);
}

bool EditorUI::Save() {
    if (!m_document) return false;
    materialEditor.SaveAll(); // Ctrl+S saves everything that has unsaved edits
    if (ProjectSettingsDirty()) SaveProjectSettings();
    if (!m_document->HasPath()) return SaveAs();
    const SceneResult result = m_document->Save(); // also logs its own result
    NotifySceneResult(notifications, result, "Scene saved", "Save failed", m_document->DisplayName());
    return result.ok;
}

bool EditorUI::SaveAs() {
    if (!m_document) return false;
    const std::string path = ShowSaveDialog();
    if (path.empty()) return false; // cancelled
    materialEditor.SaveAll();
    const SceneResult result = m_document->SaveAs(path.c_str());
    NotifySceneResult(notifications, result, "Scene saved", "Save failed", m_document->DisplayName());
    return result.ok;
}

// ── Scene checks ───────────────────────────────────────────────────────────
void EditorUI::NotifySceneOpened(const SceneResult& result) {
    const std::string name = m_document ? m_document->DisplayName() : std::string();
    NotifySceneResult(notifications, result, "Scene loaded", "Load failed", name);
    if (!result.ok) return;
    // Before the migration: the materials it creates aren't in the asset
    // database yet and would be reported as missing
    ReportMissingAssets(name);
    MigrateLegacyMaterials();
}

void EditorUI::CheckLighting() {
    if (!m_scene) return;

    // The same lookup the renderer does (cheap: it only visits the light
    // components); the lighting itself is thrown away
    SceneLighting                      lighting;
    const RenderSystem::LightingCounts counts  = RenderSystem::CollectLighting(m_scene, &m_lightingScratch, &lighting);
    const uint32_t                     started = m_lightingWarnings.Update(counts);

    if (started & RenderSystem::kSeveralDirectionalLights)
        notifications.Push(ToastType::Warning, "Several directional lights",
                           SeveralDirectionalMessage(counts.directionalLights));
    if (started & RenderSystem::kSeveralEnvironments)
        notifications.Push(ToastType::Warning, "Several environments",
                           SeveralEnvironmentsMessage(counts.environments));
}

void EditorUI::MigrateLegacyMaterials() {
    if (!m_document || !m_scene || !m_document->HasLegacyMaterials()) return;
    const SceneSerializer::LegacyMaterials& legacy = m_document->LegacyMaterials();

    if (!m_watcherRunning) {
        notifications.Push(ToastType::Warning, "Old-style materials",
                           "This scene's materials can't be migrated to assets without the asset pipeline. "
                           "They draw white, and the scene can't be saved.");
        return;
    }

    // The material assets there already, for reuse: read from their sources
    // (read-only — writes go through the watcher)
    const std::string&            root = m_assetWatcher.SourceRoot();
    std::vector<ExistingMaterial> existing;
    m_assetDatabase.ForEach(AssetType::Material, [&](const AssetRecord& record) {
        std::string    text;
        MaterialSource data;
        if (ReadWholeFile((root + "/" + record.sourcePath).c_str(), &text, 64 * 1024) &&
            ParseMaterialSource(text, &data, nullptr))
            existing.push_back({record.id, record.sourcePath, data});
    });
    const auto isTaken = [&](const std::string& relative) {
        std::error_code error;
        return std::filesystem::exists(std::filesystem::path(root) / relative, error);
    };

    const MaterialMigrationPlan plan = PlanMaterialMigration(legacy, existing, "materials", isTaken);

    // The UUIDs are chosen now, so the references are right before the files exist
    for (const MaterialMigrationPlan::NewMaterial& material : plan.create)
        m_assetWatcher.RequestCreateMaterial(material.path, material.data, material.id);
    const uint32_t filled = ApplyMaterialMigration(m_scene, legacy, plan);
    if (m_materials)
        for (const AssetID& id : plan.assetForEntry) m_materials->Request(id); // load once cooked

    const size_t tableSize = legacy.materials.size();
    m_document->ClearLegacyMaterials(); // `legacy` dangles from here on

    Log::Info("Scene: migrated {} old-style material(s): {} new asset(s), {} reused, {} reference(s) updated",
              tableSize, plan.create.size(), plan.reused, filled);
    char message[256];
    std::snprintf(message, sizeof(message),
                  "%zu old material%s became %zu new asset%s in materials/ (%u reused). "
                  "Save the scene to keep the change.",
                  tableSize, tableSize == 1 ? "" : "s", plan.create.size(), plan.create.size() == 1 ? "" : "s",
                  plan.reused);
    notifications.Push(ToastType::Info, "Materials migrated", message);
}

void EditorUI::ReportMissingAssets(const std::string& sceneName) {
    if (!m_scene || m_assetDatabase.Count() == 0) return; // no database: can't tell what's missing

    std::vector<AssetID> missing; // unique IDs, so 10 entities sharing one mesh count once
    const auto note = [&](const AssetID id) {
        if (!id.IsValid() || m_assetDatabase.Find(id)) return;
        if (std::find(missing.begin(), missing.end(), id) == missing.end()) missing.push_back(id);
    };

    std::vector<EntityID> entities(m_scene->GetAllEntities(nullptr, 0)); // null buffer: total count
    const uint32_t count = m_scene->GetAllEntities(entities.data(), static_cast<uint32_t>(entities.size()));

    for (uint32_t i = 0; i < count; ++i) {
        AssetID mesh;
        if (m_scene->GetMesh(entities[i], &mesh)) note(mesh);

        AssetID  material;
        uint32_t tint = 0;
        m_scene->GetMaterial(entities[i], &material, &tint);
        note(material); // the material asset itself
        if (const MaterialData* data = m_materials ? m_materials->Get(material) : nullptr) note(data->texture);
    }

    if (missing.empty()) return;
    char message[160];
    std::snprintf(message, sizeof(message), "%s references %zu asset%s that no longer exist%s. "
                  "Select entities in the Inspector to see which.",
                  sceneName.c_str(), missing.size(), missing.size() == 1 ? "" : "s",
                  missing.size() == 1 ? "s" : "");
    notifications.Push(ToastType::Warning, "Missing assets", message);
}

// ── Notification sources ───────────────────────────────────────────────────
// All asset callbacks run on the main thread: AssetWatcher::FlushEvents in
// BeginFrame dispatches them. Identical toasts merge into one with a counter.

void EditorUI::OnAssetUpdated(const void* /*data*/, void* user) {
    static_cast<EditorUI*>(user)->notifications.Push(ToastType::Info, "Asset updated");
}

void EditorUI::OnAssetAdded(const void* data, void* user) {
    const auto* event = static_cast<const AssetAddedEvent*>(data);
    static_cast<EditorUI*>(user)->notifications.Push(ToastType::Info, "Asset added", event->sourcePath);
}

void EditorUI::OnAssetRemoved(const void* data, void* user) {
    // Warning: scene references to it now point at nothing
    const auto* event = static_cast<const AssetRemovedEvent*>(data);
    static_cast<EditorUI*>(user)->notifications.Push(ToastType::Warning, "Asset removed", event->sourcePath);
}

void EditorUI::OnAssetMoved(const void* data, void* user) {
    const auto* event = static_cast<const AssetMovedEvent*>(data);
    static_cast<EditorUI*>(user)->notifications.Push(ToastType::Info, "Asset moved", event->newSourcePath);
}

void EditorUI::OnAssetCookFailed(const void* data, void* user) {
    const auto* event = static_cast<const AssetCookFailedEvent*>(data);
    static_cast<EditorUI*>(user)->notifications.Push(
        ToastType::Error, "Cook failed",
        std::string(event->sourcePath) + " - fix and save the file to retry. See the Console for details.");
}

void EditorUI::HandleDroppedFiles(const std::vector<std::string>& files, const float clientX,
                                  const float clientY) {
    if (files.empty()) return;
    // Client → ImGui coordinates: the main viewport's position is the client
    // area's screen position with multi-viewports on, and 0,0 without
    const ImVec2 origin = ImGui::GetMainViewport()->Pos;
    if (contentBrowser.ImportDroppedFiles(files, origin.x + clientX, origin.y + clientY)) return;

    notifications.Push(ToastType::Warning, "Import",
                       contentBrowser.IsOpen() ? "Drop files onto the Content Browser to import them."
                                               : "Open the Content Browser (Window menu) and drop the files onto it.");
}

void EditorUI::OnAssetFileOp(const void* data, void* user) {
    // Only failures: a success is visible in the Content Browser, and asset
    // files already toast through ADDED / MOVED / REMOVED
    const auto* event = static_cast<const AssetFileOpEvent*>(data);
    if (event->succeeded) return;

    static constexpr const char* k_titles[] = {"Move failed",          "Delete failed",
                                           "Create folder failed", "Import failed",
                                           "Create scene failed",  "Create material failed",
                                           "Save material failed", "Extract materials failed",
                                           "Use embedded material failed"};
    static_cast<EditorUI*>(user)->notifications.Push(
        ToastType::Error, k_titles[static_cast<uint8_t>(event->op)],
        std::string(event->path) + " - " + event->reason);
}

void EditorUI::OnGameBeforeUnload(void* user) {
    auto* ui = static_cast<EditorUI*>(user);
    if (ui->m_scene) SceneSerializer::SnapshotComponents(ui->m_scene, ComponentOwner::Game, &ui->m_reloadSnapshot);
}

void EditorUI::RestoreReloadSnapshot() {
    if (!m_scene || m_reloadSnapshot.entries.empty()) return;

    const SceneSerializer::RestoreResult result = SceneSerializer::RestoreComponents(m_scene, m_reloadSnapshot);
    m_reloadSnapshot.entries.clear();

    if (result.skippedFields > 0 || result.unresolved > 0) {
        char detail[160];
        snprintf(detail, sizeof(detail), "%u field(s) no longer exist, %u component(s) kept as stored data. "
                                         "Details in the Console.", result.skippedFields, result.unresolved);
        notifications.Push(ToastType::Warning, "Hot reload changed game components", detail);
    }
}

void EditorUI::OnGameReloaded(void* user) {
    auto* ui = static_cast<EditorUI*>(user);
    // The components the old game.dll had, into the new layouts (Step 6)...
    ui->RestoreReloadSnapshot();
    // ...and any type the scene only had as unresolved JSON (Phase 17)
    if (ui->m_scene) SceneSerializer::ResolveUnresolvedComponents(ui->m_scene);
    ui->notifications.Push(ToastType::Success, "Game module reloaded", "game.dll");
}

void EditorUI::OnGameReloadFailed(void* user, const char* reason) {
    auto* ui = static_cast<EditorUI*>(user);
    // If the old game was already unloaded, its components come back as
    // unresolved data until a build registers them again (empty otherwise)
    ui->RestoreReloadSnapshot();
    ui->notifications.Push(ToastType::Error, "Game module reload failed", reason ? reason : "");
}

void EditorUI::UpdateWindowTitle() {
    if (!m_hwnd || !m_document) return;

    std::string title = "Nox Editor - " + m_document->DisplayName();
    if (m_document->IsMarkedDirty() || materialEditor.DirtyCount() > 0 || ProjectSettingsDirty()) title += "*";
    if (m_play && !m_play->IsEditing()) title += "  [Playing]";

    if (title != m_windowTitle) { // only touch the window when it changes
        SetWindowTextA(static_cast<HWND>(m_hwnd), title.c_str());
        m_windowTitle = std::move(title);
    }
}

namespace {
    constexpr char kSceneFilter[] = "Nox scene (*.noxscene)\0*.noxscene\0All files (*.*)\0*.*\0";

    // Restores the working directory when it goes out of scope. The Open
    // dialog changes it to wherever the user browsed — OFN_NOCHANGEDIR is
    // documented as ineffective for GetOpenFileName — and the shader is
    // still loaded relative to it.
    struct WorkingDirectoryGuard {
        char saved[MAX_PATH] = {};
        WorkingDirectoryGuard() { GetCurrentDirectoryA(MAX_PATH, saved); }
        ~WorkingDirectoryGuard() { if (saved[0]) SetCurrentDirectoryA(saved); }
        WorkingDirectoryGuard(const WorkingDirectoryGuard&)            = delete;
        WorkingDirectoryGuard& operator=(const WorkingDirectoryGuard&) = delete;
    };

    // The dialogs want an absolute, backslashed folder to start in
    std::string DialogFolder(const std::string& folder) {
        std::error_code error;
        std::filesystem::path path = std::filesystem::absolute(folder, error);
        if (error) return {};
        path.make_preferred();
        return path.string();
    }
}

std::string EditorUI::ShowOpenDialog() const {
    const WorkingDirectoryGuard keepWorkingDirectory;
    char file[MAX_PATH] = {};
    const std::string folder = DialogFolder(m_sceneDirectory);

    OPENFILENAMEA ofn   = {};
    ofn.lStructSize     = sizeof(ofn);
    ofn.hwndOwner       = static_cast<HWND>(m_hwnd);
    ofn.lpstrFilter     = kSceneFilter;
    ofn.lpstrFile       = file;
    ofn.nMaxFile        = sizeof(file);
    ofn.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
    ofn.lpstrTitle      = "Open Scene";
    ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    return GetOpenFileNameA(&ofn) ? std::string(file) : std::string();
}

std::string EditorUI::ShowSaveDialog() const {
    const WorkingDirectoryGuard keepWorkingDirectory;
    char file[MAX_PATH] = {};
    if (m_document && m_document->HasPath())
        snprintf(file, sizeof(file), "%s", m_document->Path().c_str());
    const std::string folder = DialogFolder(m_sceneDirectory);

    OPENFILENAMEA ofn   = {};
    ofn.lStructSize     = sizeof(ofn);
    ofn.hwndOwner       = static_cast<HWND>(m_hwnd);
    ofn.lpstrFilter     = kSceneFilter;
    ofn.lpstrFile       = file;
    ofn.nMaxFile        = sizeof(file);
    ofn.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
    ofn.lpstrTitle      = "Save Scene As";
    ofn.lpstrDefExt     = "noxscene";
    // OFN_NOCHANGEDIR works for the save dialog (not the open one); the guard
    // above covers both
    ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    return GetSaveFileNameA(&ofn) ? std::string(file) : std::string();
}