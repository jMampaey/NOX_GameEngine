#include "editor_theme.hpp"

#include <filesystem>
#include <imgui.h>

namespace nox::editor {
    namespace {
        ImFont* g_titleFont = nullptr;
        float g_dpiScale = 1.0f;

        constexpr ImVec4 Rgb(int r, int g, int b, float a = 1.0f) {
            return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a);
        }

        // First existing path in the list, or nullptr
        template<size_t N>
        const char* FirstExisting(const char* (&paths)[N]) {
            for (const char* path: paths) if (std::filesystem::exists(path)) return path;
            return nullptr;
        }

        void LoadFonts(float dpiScale) {
            ImGuiIO& io = ImGui::GetIO();

            // Segoe UI ships with every Windows install, so there's no asset to manage.
            // Swap these for fonts in your repo (e.g. Inter) if you want it portable.
            const char* regular[] = {"C:/Windows/Fonts/segoeui.ttf"};
            const char* bold[] = {"C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/segoeui.ttf"};

            ImFontConfig cfg;
            cfg.OversampleH = 2;
            cfg.OversampleV = 2;

            // The first font added is ImGui's default for the whole UI
            if (const char* path = FirstExisting(regular)) io.Fonts->AddFontFromFileTTF(path, 16.0f * dpiScale, &cfg);
            else io.Fonts->AddFontDefault(); // fallback: ProggyClean

            // Toast titles / headings
            if (const char* path = FirstExisting(bold)) g_titleFont = io.Fonts->AddFontFromFileTTF(
                                                            path, 20.0f * dpiScale, &cfg);
        }

        void ApplyMetrics(ImGuiStyle& s) {
            s.WindowPadding = ImVec2(10, 10);
            s.FramePadding = ImVec2(8, 5);
            s.CellPadding = ImVec2(6, 4);
            s.ItemSpacing = ImVec2(8, 6);
            s.ItemInnerSpacing = ImVec2(6, 4);
            s.IndentSpacing = 16.0f;
            s.ScrollbarSize = 12.0f;
            s.GrabMinSize = 10.0f;

            s.WindowBorderSize = 1.0f;
            s.ChildBorderSize = 1.0f;
            s.PopupBorderSize = 1.0f;
            s.FrameBorderSize = 0.0f;

            // Tabs in the Unreal style: flat, no accent line on top. The selected tab
            // takes the panel colour so it reads as part of the panel below it; the
            // tab bar has a thin line under the unselected tabs.
            s.TabBorderSize = 0.0f;
            s.TabBarBorderSize = 1.0f;
            s.TabBarOverlineSize = 0.0f; // the highlight line above the selected tab

            s.WindowRounding = 6.0f;
            s.ChildRounding = 4.0f;
            s.FrameRounding = 4.0f;
            s.PopupRounding = 4.0f;
            s.ScrollbarRounding = 6.0f;
            s.GrabRounding = 4.0f;
            s.TabRounding = 3.0f; // slight top rounding, like Unreal

            s.WindowTitleAlign = ImVec2(0.0f, 0.5f);
            s.WindowMenuButtonPosition = ImGuiDir_None; // hides the little dock triangle
            s.SeparatorTextBorderSize = 1.0f;
        }

        void ApplyColors(ImGuiStyle& s) {
            // Wider spacing between layers for clearer separation
            const ImVec4 bg0 = Rgb(16, 16, 18); // deepest: docking bg, title bars, tab strip
            const ImVec4 bg1 = Rgb(30, 30, 34); // window bg
            const ImVec4 bg2 = Rgb(48, 48, 55); // frames / inputs / buttons
            const ImVec4 bg3 = Rgb(64, 64, 74); // hovered
            const ImVec4 bg4 = Rgb(80, 80, 92); // active / pressed
            const ImVec4 border = Rgb(60, 60, 68); // clearly visible against bg1
            const ImVec4 text = Rgb(240, 240, 244);
            const ImVec4 textDim = Rgb(140, 140, 150);
            const ImVec4 accent = Rgb(86, 156, 255);
            const ImVec4 accentHover = Rgb(110, 172, 255);
            const ImVec4 accentActive = Rgb(64, 132, 235);
            const ImVec4 accentSoft = Rgb(86, 156, 255, 0.40f);

            ImVec4* c = s.Colors;
            c[ImGuiCol_Text] = text;
            c[ImGuiCol_TextDisabled] = textDim;
            c[ImGuiCol_WindowBg] = bg1;
            c[ImGuiCol_ChildBg] = bg1;
            c[ImGuiCol_PopupBg] = Rgb(38, 38, 43, 0.99f);
            c[ImGuiCol_Border] = border;
            c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);

            c[ImGuiCol_FrameBg] = bg2;
            c[ImGuiCol_FrameBgHovered] = bg3;
            c[ImGuiCol_FrameBgActive] = bg4;

            c[ImGuiCol_TitleBg] = bg0;
            c[ImGuiCol_TitleBgActive] = bg0;
            c[ImGuiCol_TitleBgCollapsed] = bg0;
            c[ImGuiCol_MenuBarBg] = bg0;

            c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
            c[ImGuiCol_ScrollbarGrab] = bg3;
            c[ImGuiCol_ScrollbarGrabHovered] = bg4;
            c[ImGuiCol_ScrollbarGrabActive] = accentActive;

            c[ImGuiCol_CheckMark] = accent;
            c[ImGuiCol_SliderGrab] = accent;
            c[ImGuiCol_SliderGrabActive] = accentActive;

            c[ImGuiCol_Button] = bg2;
            c[ImGuiCol_ButtonHovered] = bg3;
            c[ImGuiCol_ButtonActive] = accentActive;

            c[ImGuiCol_Header] = accentSoft; // selected tree/list items
            c[ImGuiCol_HeaderHovered] = Rgb(255, 255, 255, 0.08f); // hover: subtle neutral lift
            c[ImGuiCol_HeaderActive] = Rgb(255, 255, 255, 0.14f); // pressed: a bit stronger

            c[ImGuiCol_Separator] = border;
            c[ImGuiCol_SeparatorHovered] = accentHover;
            c[ImGuiCol_SeparatorActive] = accent;

            c[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0);
            c[ImGuiCol_ResizeGripHovered] = accentSoft;
            c[ImGuiCol_ResizeGripActive] = accent;

            // Tabs: unselected tabs sit in the dark tab bar, the selected tab is the
            // panel colour. No overline in any state.
            c[ImGuiCol_Tab] = bg0;
            c[ImGuiCol_TabHovered] = Rgb(40, 40, 46);
            c[ImGuiCol_TabSelected] = bg1; // focused panel
            c[ImGuiCol_TabSelectedOverline] = ImVec4(0, 0, 0, 0);
            c[ImGuiCol_TabDimmed] = bg0;
            c[ImGuiCol_TabDimmedSelected] = bg1; // unfocused panel: same, so tabs don't flicker on focus
            c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0, 0, 0, 0);

            c[ImGuiCol_DockingPreview] = Rgb(86, 156, 255, 0.4f);
            c[ImGuiCol_DockingEmptyBg] = bg0;

            c[ImGuiCol_TableHeaderBg] = bg2;
            c[ImGuiCol_TableBorderStrong] = border;
            c[ImGuiCol_TableBorderLight] = Rgb(44, 44, 50);
            c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
            c[ImGuiCol_TableRowBgAlt] = Rgb(255, 255, 255, 0.05f); // alternating rows (Scene Tree, tables)

            c[ImGuiCol_TextSelectedBg] = accentSoft;
            c[ImGuiCol_DragDropTarget] = accent;
            c[ImGuiCol_NavCursor] = accent;
            c[ImGuiCol_ModalWindowDimBg] = Rgb(0, 0, 0, 0.6f);
        }
    } // namespace

    void ApplyEditorTheme(float dpiScale) {
        g_dpiScale = dpiScale > 0.0f ? dpiScale : 1.0f;
        LoadFonts(g_dpiScale);

        ImGuiStyle& style = ImGui::GetStyle();
        style = ImGuiStyle(); // start from clean defaults
        ImGui::StyleColorsDark(&style);
        ApplyMetrics(style);
        ApplyColors(style);
        style.ScaleAllSizes(g_dpiScale);
    }

    ImFont* GetTitleFont() { return g_titleFont; }
    float GetDpiScale() { return g_dpiScale; }
} // namespace nox::editor
