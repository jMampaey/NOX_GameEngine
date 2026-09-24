#include "editor_ui.hpp"
#include <imgui_internal.h>
#include <cstdio>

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
}

bool EditorUI::Init(void* hwnd, ID3D12Device* device, const int frame_count, const DXGI_FORMAT rtv_format,
                    ID3D12DescriptorHeap* srv_heap, const D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu,
                    const D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu,
                    EventBus* eventBus, const char* assetSourceDir, const char* assetOutputDir,
                    TextureRegistry* textureRegistry) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

    ImGui::StyleColorsDark();
    io.Fonts->Build();

    if (!ImGui_ImplWin32_Init(hwnd)) return false;
    if (!ImGui_ImplDX12_Init(device, frame_count, rtv_format, srv_heap, srv_cpu, srv_gpu)) return false;

    ImGui_ImplDX12_CreateDeviceObjects();

    // Wire the inspector to read selection from the scene tree
    inspector.SetSceneTree(&sceneTree);
    if (textureRegistry) inspector.SetTextureRegistry(textureRegistry);

    // ── Asset watcher ──────────────────────────────────────────────────────
    if (assetSourceDir && assetOutputDir && eventBus) {
        if (!m_assetWatcher.Init(assetSourceDir, assetOutputDir, eventBus))
            printf("EditorUI: AssetWatcher::Init failed — hot-reload unavailable\n");
        assets.SetWatcher(&m_assetWatcher);
        assets.SetAssetDir(assetOutputDir); // panel lists cooked assets
    }

    // Register panels in draw order
    m_panels = {&sceneTree, &inspector, &viewport, &performance, &assets, &console};

    return true;
}

void EditorUI::Shutdown() {
    m_assetWatcher.Shutdown();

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

    for (IPanel* panel: m_panels) panel->Draw();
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

        ImGui::DockBuilderDockWindow("Scene Tree",  dock_left_top);
        ImGui::DockBuilderDockWindow("Assets",      dock_left_bottom);
        ImGui::DockBuilderDockWindow("Performance", dock_right_top);
        ImGui::DockBuilderDockWindow("Inspector",   dock_right_bottom);
        ImGui::DockBuilderDockWindow("Console",     dock_bottom);
        ImGui::DockBuilderDockWindow("Viewport",    dockspace_id);
        ImGui::DockBuilderFinish(dockspace_id);
    }

    DrawMainMenuBar();
    ImGui::End();
}

void EditorUI::DrawMainMenuBar() {
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            ImGui::MenuItem("New Scene", "Ctrl+N");
            ImGui::MenuItem("Open Scene", "Ctrl+O");
            ImGui::MenuItem("Save Scene", "Ctrl+S");
            ImGui::Separator();
            ImGui::MenuItem("Exit", "Alt+F4");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            ImGui::MenuItem("Undo", "Ctrl+Z");
            ImGui::MenuItem("Redo", "Ctrl+Y");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            ImGui::MenuItem("Scene Tree");
            ImGui::MenuItem("Inspector");
            ImGui::MenuItem("Viewport");
            ImGui::MenuItem("Performance");
            ImGui::MenuItem("Assets");
            ImGui::MenuItem("Console");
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
    if (ImGui::MenuItem("Print Test Logs")) PrintTestLogs();
    ImGui::Separator();

    DebugDrawSettings* settings = m_debugDraw ? m_debugDraw->GetSettings() : nullptr;
    if (!settings) {
        ImGui::MenuItem("Debug draw unavailable", nullptr, false, false);
        return;
    }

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

    ImGui::Separator();
    if (ImGui::MenuItem("Clear Timed Shapes")) m_debugDraw->Clear();
}

void EditorUI::PrintTestLogs() {
    // Info — no level keywords
    printf("[Test] Info: plain message\n");
    printf("[Test] Info: formatted values int=%d float=%.2f string='%s'\n", 42, 3.14159f, "hello");

    // Warnings — detected by the word "warn" (any case)
    printf("[Test] Warning: texture 'missing.png' not found, using fallback\n");
    printf("[Test] WARN: upper-case keyword is also a warning\n");

    // Errors — detected by error / fail / fatal / exception / assert
    printf("[Test] Error: could not open 'broken.noxmesh'\n");
    printf("[Test] Physics: body creation failed (body limit reached?)\n");
    printf("[Test] Fatal: this is only a test, nothing is actually wrong\n");

    // stderr is always an error, whatever the text says
    fprintf(stderr, "[Test] stderr: always shown as an error\n");

    // Formatting edge cases
    printf("[Test] Partial line written by one printf... ");
    printf("and finished by a second one\n");
    printf("[Test] Multi-line message, line 1\n[Test] Multi-line message, line 2\n");
    printf("[Test] Long line for horizontal scrolling: "
           "Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt "
           "ut labore et dolore magna aliqua. Ut enim ad minim veniam, quis nostrud exercitation ullamco "
           "laboris nisi ut aliquip ex ea commodo consequat.\n");
}