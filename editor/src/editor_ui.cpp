#include "editor_ui.hpp"
#include <imgui_internal.h>

bool EditorUI::Init(void* hwnd, ID3D12Device* device, int frame_count, DXGI_FORMAT rtv_format,
                    ID3D12DescriptorHeap* srv_heap, D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu,
                    D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

    ImGui::StyleColorsDark();

    // Build the font atlas on the CPU before passing it to the GPU backend
    io.Fonts->Build();

    if (!ImGui_ImplWin32_Init(hwnd)) return false;
    if (!ImGui_ImplDX12_Init(device, frame_count, rtv_format, srv_heap, srv_cpu, srv_gpu)) return false;

    ImGui_ImplDX12_CreateDeviceObjects();

    return true;
}

void EditorUI::Shutdown() {
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
}

void EditorUI::BeginFrame() {
    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    // Push a fullscreen invisible window as the docking target
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::SetNextWindowViewport(vp->ID);

    ImGuiWindowFlags host_flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize
                                  | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_MenuBar;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("##DockspaceHost", nullptr, host_flags);
    ImGui::PopStyleVar(2);

    ImGui::DockSpace(ImGui::GetID("MainDockspace"), ImVec2(0, 0), ImGuiDockNodeFlags_PassthruCentralNode);

    // Set up the default docked layout on the first run
    static bool first_time = true;
    if (first_time)
    {
        first_time = false;

        ImGuiID dockspace_id = ImGui::GetID("MainDockspace");
        ImGui::DockBuilderRemoveNode(dockspace_id);
        ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_PassthruCentralNode);
        ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->Size);

        ImGuiID dock_left       = ImGui::DockBuilderSplitNode(dockspace_id, ImGuiDir_Left,  0.2f, nullptr, &dockspace_id);
        ImGuiID dock_right      = ImGui::DockBuilderSplitNode(dockspace_id, ImGuiDir_Right, 0.25f, nullptr, &dockspace_id);
        ImGuiID dock_center     = dockspace_id;

        ImGui::DockBuilderDockWindow("Scene Tree", dock_left);
        ImGui::DockBuilderDockWindow("Inspector",  dock_right);
        ImGui::DockBuilderDockWindow("Viewport",   dock_center);
        ImGui::DockBuilderFinish(dockspace_id);
    }

    DrawMainMenuBar();
    ImGui::End();

    // Draw the individual panels
    DrawViewport();
    DrawSceneTree();
    DrawInspector();
}

void EditorUI::EndFrame(ID3D12GraphicsCommandList* commandList) {
    ImGui::Render();
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), commandList);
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
            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }
}

void EditorUI::DrawViewport() {
    ImGui::Begin("Viewport");
    ImVec2 size = ImGui::GetContentRegionAvail();
    // Placeholder — Phase 4 renderer output will go here later
    ImGui::TextDisabled("%.0f x %.0f", size.x, size.y);
    ImGui::End();
}

void EditorUI::DrawSceneTree() {
    ImGui::Begin("Scene Tree");
    ImGui::TextDisabled("No entities");
    ImGui::End();
}

void EditorUI::DrawInspector() {
    ImGui::Begin("Inspector");
    ImGui::TextDisabled("Nothing selected");
    ImGui::End();
}
