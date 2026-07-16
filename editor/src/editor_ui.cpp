#include "editor_ui.hpp"
#include <imgui_internal.h>

bool EditorUI::Init(void* hwnd, ID3D12Device* device, const int frame_count, const DXGI_FORMAT rtv_format,
                    ID3D12DescriptorHeap* srv_heap, const D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu,
                    const D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu, EventBus* eventBus, const char* assetSourceDir,
                    const char* assetOutputDir, TextureRegistry* textureRegistry) {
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
        m_eventBus = eventBus;
        m_assetWatcher.Init(assetSourceDir, assetOutputDir, eventBus);
        assets.SetWatcher(&m_assetWatcher);
        assets.SetAssetDir(assetOutputDir); // panel lists cooked .noxmesh files
    }

    // Register panels in draw order
    m_panels = {&sceneTree, &inspector, &viewport, &performance, &assets};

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

        // Split the right column: Performance on top, Inspector below
        ImGuiID dock_right_bottom;
        const ImGuiID dock_right_top = ImGui::DockBuilderSplitNode(dock_right, ImGuiDir_Up, 0.3f, nullptr,
                                                                   &dock_right_bottom);

        // Split the left column: Scene Tree on top, Assets below
        ImGuiID dock_left_bottom;
        const ImGuiID dock_left_top = ImGui::DockBuilderSplitNode(dock_left, ImGuiDir_Up, 0.6f, nullptr,
                                                                  &dock_left_bottom);

        ImGui::DockBuilderDockWindow("Scene Tree", dock_left_top);
        ImGui::DockBuilderDockWindow("Assets", dock_left_bottom);
        ImGui::DockBuilderDockWindow("Performance", dock_right_top);
        ImGui::DockBuilderDockWindow("Inspector", dock_right_bottom);
        ImGui::DockBuilderDockWindow("Viewport", dockspace_id);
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
            if (ImGui::MenuItem("Crash")) {
                int* p = nullptr;
                *p = 42; // deliberate null dereference
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            ImGui::MenuItem("Scene Tree");
            ImGui::MenuItem("Inspector");
            ImGui::MenuItem("Viewport");
            ImGui::MenuItem("Performance");
            ImGui::MenuItem("Assets");
            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }
}
