#include "editor_ui.hpp"
#include <imgui_internal.h>
#include <cstdio>
#include <thread>
#include <vector>

#include "log.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <commdlg.h>
#include <filesystem>

#include "editor_theme.hpp"

// ── Debug menu helpers ─────────────────────────────────────────────────────
namespace {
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
                    EventBus* eventBus, const char* assetSourceDir, const char* assetOutputDir,
                    TextureRegistry* textureRegistry) {
    m_hwnd = hwnd;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

    nox::editor::ApplyEditorTheme();
    io.Fonts->Build();

    if (!ImGui_ImplWin32_Init(hwnd)) return false;
    if (!ImGui_ImplDX12_Init(device, frame_count, rtv_format, srv_heap, srv_cpu, srv_gpu)) return false;

    ImGui_ImplDX12_CreateDeviceObjects();

    // Wire the inspector to read selection from the scene tree
    inspector.SetSceneTree(&sceneTree);

    // The Materials panel's texture picker lists what's loaded in the registry,
    // named through the asset database
    if (textureRegistry) materials.SetTextureRegistry(textureRegistry);
    materials.SetAssetDatabase(&m_assetDatabase);
    inspector.SetAssetDatabase(&m_assetDatabase); // mesh picker, missing-asset warnings

    // ── Asset pipeline ─────────────────────────────────────────────────────
    // BeginFrame drains the watcher's queue into this bus every frame, so it
    // must be stored before anything can queue an event.
    m_eventBus = eventBus;

    if (assetSourceDir && assetOutputDir && eventBus) {
        // 1. Startup scan on the main thread: creates missing .meta files and
        //    resolves duplicate UUIDs, before the watcher thread exists
        if (!m_assetDatabase.Scan(assetSourceDir, assetOutputDir))
            Log::Error("EditorUI: asset scan of '{}' failed", assetSourceDir);
        Log::Info("EditorUI: {} assets in '{}' ({} warnings)", m_assetDatabase.Count(), assetSourceDir,
                  m_assetDatabase.Warnings().size());

        // 2. The database follows the watcher's events from here on
        m_assetDatabase.Subscribe(eventBus);

        // 3. The watcher takes over the table (Decision 7); its first poll cooks
        //    everything stale synchronously, before the game loads any asset
        //    (warnings the startup scan already logged aren't logged again)
        if (!m_assetWatcher.Init(assetSourceDir, assetOutputDir, m_assetDatabase.Snapshot(), 500, true,
                                 m_assetDatabase.Warnings()))
            Log::Error("EditorUI: AssetWatcher::Init failed - asset hot-reload unavailable");

        assets.SetWatcher(&m_assetWatcher);
        assets.SetAssetDatabase(&m_assetDatabase);
    } else {
        Log::Warning("EditorUI: asset pipeline not started (missing event bus or asset directories) "
                     "- asset hot-reload unavailable");
    }

    // Register panels in draw order — also the order of the Window menu
    m_panels = {&sceneTree, &inspector, &materials, &viewport, &performance, &assets, &console};

    return true;
}

void EditorUI::Shutdown() {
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

    SetupDockspace();
    HandleFileShortcuts();

    for (IPanel* panel : m_panels) {
        panel->Tick();                       // always — e.g. Console keeps draining logs
        if (panel->IsOpen()) panel->Draw();  // only open panels submit a window
    }

    DrawUnsavedChangesPopup();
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
                                            ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_MenuBar;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("##DockspaceHost", nullptr, host_flags);
    ImGui::PopStyleVar(2);

    ImGui::DockSpace(ImGui::GetID("MainDockspace"), ImVec2(0, 0), ImGuiDockNodeFlags_PassthruCentralNode);

    static auto first_time = true;
    if (first_time) {
        first_time = false;

        ImGuiID dockspace_id = ImGui::GetID("MainDockspace");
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
        ImGui::DockBuilderDockWindow(viewport.GetName(),    dockspace_id);
        ImGui::DockBuilderFinish(dockspace_id);
    }

    DrawMainMenuBar();
    ImGui::End();
}

void EditorUI::DrawMainMenuBar() {
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            // Scene files can't change while playing: Stop restores the
            // snapshot and would silently throw a newly opened scene away
            ImGui::BeginDisabled(!m_document || !IsEditing());
            if (ImGui::MenuItem("New Scene", "Ctrl+N"))          RequestSceneAction(SceneAction::New);
            if (ImGui::MenuItem("Open Scene...", "Ctrl+O"))      RequestSceneAction(SceneAction::Open);
            ImGui::Separator();
            if (ImGui::MenuItem("Save Scene", "Ctrl+S"))         Save();
            if (ImGui::MenuItem("Save Scene As...", "Ctrl+Shift+S")) SaveAs();
            ImGui::EndDisabled();
            ImGui::Separator();
            if (ImGui::MenuItem("Exit", "Alt+F4")) RequestExit();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            ImGui::MenuItem("Undo", "Ctrl+Z");
            ImGui::MenuItem("Redo", "Ctrl+Y");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            // One item per registered panel. Passing the panel's open flag makes
            // ImGui show a checkmark and toggle it on click.
            for (IPanel* panel : m_panels)
                ImGui::MenuItem(panel->GetName(), nullptr, panel->OpenFlag());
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
    ImGui::Separator();

    DebugDrawSettings* settings = m_debugDraw ? m_debugDraw->GetSettings() : nullptr;
    if (!settings) {
        ImGui::MenuItem("Debug draw unavailable", nullptr, false, false);
        return;
    }

    // Master switch for every debug shape and label. The toggles below keep
    // their state while it is off, so turning it back on restores the view.
    ImGui::MenuItem("Show Debug Drawing", nullptr, &settings->enabled);
    ImGui::Separator();

    ImGui::BeginDisabled(!settings->enabled);

    // Passing a bool* makes ImGui draw a checkmark and flip the value on click.
    ImGui::MenuItem("Physics", nullptr, &settings->physics);

    // Per-type filters are greyed out while the master toggle is off,
    // but keep their state so turning Physics back on restores them.
    ImGui::BeginDisabled(!settings->physics);
    ImGui::Indent();
    ImGui::MenuItem("Dynamic",   nullptr, &settings->physicsDynamic);
    ImGui::MenuItem("Static",    nullptr, &settings->physicsStatic);
    ImGui::MenuItem("Kinematic", nullptr, &settings->physicsKinematic);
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
    ImGui::MenuItem("Custom Shapes", nullptr, &settings->customShapes);
    ImGui::BeginDisabled(!settings->customShapes);
    ImGui::Indent();
    ImGui::MenuItem("X-Ray (ignore depth)", nullptr, &settings->customXRay);
    ImGui::Unindent();
    ImGui::EndDisabled();

    ImGui::MenuItem("Labels", nullptr, &settings->labels);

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
    m_sceneDirectory = sceneDirectory ? sceneDirectory : "";

    inspector.SetSceneDocument(document);
    sceneTree.SetSceneDocument(document);
    materials.SetSceneDocument(document);
    assets.SetSceneDirectory(m_sceneDirectory.c_str());
    assets.onOpenScene = [this](const std::string& path) {
        if (IsEditing()) RequestSceneAction(SceneAction::OpenPath, path);
    };

    if (document) {
        // Play-time edits are discarded by Stop, so they don't make the scene dirty
        document->isEditing       = [this] { return IsEditing(); };
        document->onSceneReplaced = [this] { sceneTree.SetSelected(INVALID_ENTITY); };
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
    // can't lose work, and an edit undone by hand doesn't prompt
    if (m_document && m_document->HasUnsavedChanges()) {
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
            if (m_document) m_document->New();
            break;
        case SceneAction::Open:
            if (const std::string chosen = ShowOpenDialog(); !chosen.empty() && m_document)
                m_document->Open(chosen.c_str()); // logs its own result
            break;
        case SceneAction::OpenPath:
            if (m_document) m_document->Open(path.c_str());
            break;
        case SceneAction::Exit:
            m_exitApproved = true;
            break;
    }
}

void EditorUI::DrawUnsavedChangesPopup() {
    constexpr const char* kPopup = "Unsaved Changes";
    if (m_openUnsavedPopup) {
        ImGui::OpenPopup(kPopup);
        m_openUnsavedPopup = false;
    }
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    const std::string name = m_document ? m_document->DisplayName() : "The scene";
    ImGui::Text("'%s' has unsaved changes.", name.c_str());
    ImGui::TextDisabled("Save them before continuing?");
    ImGui::Spacing();

    auto finish = [this](const bool perform) {
        const SceneAction action = m_pendingAction;
        const std::string path   = m_pendingPath;
        m_pendingAction = SceneAction::None;
        m_pendingPath.clear();
        ImGui::CloseCurrentPopup();
        if (perform) PerformSceneAction(action, path);
    };

    if (ImGui::Button("Save")) {
        // Only continue if the save really happened (not cancelled, not failed)
        if (Save()) finish(true);
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard")) finish(true);
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) finish(false);

    ImGui::EndPopup();
}

void EditorUI::HandleFileShortcuts() {
    if (!m_document || !IsEditing()) return;
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.KeyCtrl) return;

    if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        if (io.KeyShift) SaveAs();
        else Save();
    } else if (ImGui::IsKeyPressed(ImGuiKey_O, false)) {
        RequestSceneAction(SceneAction::Open);
    } else if (ImGui::IsKeyPressed(ImGuiKey_N, false)) {
        RequestSceneAction(SceneAction::New);
    }
}

bool EditorUI::Save() {
    if (!m_document) return false;
    if (!m_document->HasPath()) return SaveAs();
    return m_document->Save().ok; // logs its own result
}

bool EditorUI::SaveAs() {
    if (!m_document) return false;
    const std::string path = ShowSaveDialog();
    if (path.empty()) return false; // cancelled
    return m_document->SaveAs(path.c_str()).ok;
}

void EditorUI::UpdateWindowTitle() {
    if (!m_hwnd || !m_document) return;

    std::string title = "Nox Editor - " + m_document->DisplayName();
    if (m_document->IsMarkedDirty()) title += "*";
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
