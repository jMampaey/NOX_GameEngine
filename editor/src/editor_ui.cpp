#include "editor_ui.hpp"
#include <imgui_internal.h>
#include "math.hpp"

// ── Physics debug colours ──────────────────────────────────────────────────
// Hue identifies the shape, brightness identifies the motion type, so both
// can be read at a glance from a single wireframe colour.
namespace {
    vec3 ShapeColor(const ShapeType shape) {
        switch (shape) {
            case ShapeType::Box:     return {0.20f, 1.00f, 0.30f}; // green
            case ShapeType::Sphere:  return {0.25f, 0.65f, 1.00f}; // blue
            case ShapeType::Capsule: return {1.00f, 0.55f, 0.10f}; // orange
            default:                 return {1.00f, 0.20f, 1.00f}; // magenta = unknown
        }
    }

    float MotionBrightness(const MotionType motion) {
        switch (motion) {
            case MotionType::Dynamic:   return 1.00f;
            case MotionType::Kinematic: return 0.65f;
            case MotionType::Static:    return 0.35f;
            default:                    return 1.00f;
        }
    }

    vec3 DebugBodyColor(const DebugBodyInfo& body) {
        const vec3  c = ShapeColor(body.shape);
        const float b = MotionBrightness(body.motionType);
        return {c.x * b, c.y * b, c.z * b};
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
    m_panels = {&sceneTree, &inspector, &viewport, &performance, &assets};

    m_debugBodies.resize(kMaxDebugBodies);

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

        ImGui::DockBuilderDockWindow("Scene Tree",  dock_left_top);
        ImGui::DockBuilderDockWindow("Assets",      dock_left_bottom);
        ImGui::DockBuilderDockWindow("Performance", dock_right_top);
        ImGui::DockBuilderDockWindow("Inspector",   dock_right_bottom);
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
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Debug")) {
            // Passing a bool* makes ImGui draw a checkmark and flip the value on click.
            ImGui::MenuItem("Physics", nullptr, &m_debugDrawPhysics);

            // Per-type filters are greyed out while the master toggle is off,
            // but keep their state so turning Physics back on restores them.
            ImGui::BeginDisabled(!m_debugDrawPhysics);
            ImGui::Indent();
            ImGui::MenuItem("Dynamic",   nullptr, &m_debugDrawDynamic);
            ImGui::MenuItem("Static",    nullptr, &m_debugDrawStatic);
            ImGui::MenuItem("Kinematic", nullptr, &m_debugDrawKinematic);
            ImGui::Unindent();

            if (ImGui::BeginMenu("Legend")) {
                ImGui::SeparatorText("Shape");
                LegendRow("Box",     ShapeColor(ShapeType::Box));
                LegendRow("Sphere",  ShapeColor(ShapeType::Sphere));
                LegendRow("Capsule", ShapeColor(ShapeType::Capsule));

                ImGui::SeparatorText("Brightness (Box shown)");
                const vec3 box = ShapeColor(ShapeType::Box);
                auto scaled = [&](const MotionType m) {
                    const float b = MotionBrightness(m);
                    return vec3{box.x * b, box.y * b, box.z * b};
                };
                LegendRow("Dynamic",   scaled(MotionType::Dynamic));
                LegendRow("Kinematic", scaled(MotionType::Kinematic));
                LegendRow("Static",    scaled(MotionType::Static));
                ImGui::EndMenu();
            }
            ImGui::EndDisabled();

            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }
}

void EditorUI::DrawPhysicsDebug(IPhysics* physics, IRenderer* renderer) {
    if (!m_debugDrawPhysics || !physics || !renderer) return;
    if (!m_debugDrawDynamic && !m_debugDrawStatic && !m_debugDrawKinematic) return;

    const uint32_t count = physics->GetDebugBodies(m_debugBodies.data(),
                                                   static_cast<uint32_t>(m_debugBodies.size()));

    for (uint32_t i = 0; i < count; ++i) {
        const DebugBodyInfo& body = m_debugBodies[i];

        bool visible = true;
        switch (body.motionType) {
            case MotionType::Dynamic:   visible = m_debugDrawDynamic;   break;
            case MotionType::Static:    visible = m_debugDrawStatic;    break;
            case MotionType::Kinematic: visible = m_debugDrawKinematic; break;
        }
        if (!visible) continue;

        // The debug box is a unit cube (±1 per axis), so half-extents are the scale
        const mat4 world = Math::TRS(body.position, body.eulerDegrees, body.halfExtents);
        renderer->DrawDebugBox(world, DebugBodyColor(body));
    }
}