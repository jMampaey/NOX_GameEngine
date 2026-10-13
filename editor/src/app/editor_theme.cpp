#include "editor_theme.hpp"
#include "editor_icons.hpp"
#include "log.hpp"

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>
#include <imgui.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h> // GetModuleFileNameW: editor resources sit next to the exe

namespace nox::editor {
namespace {

ImFont* g_titleFont     = nullptr;
ImFont* g_largeFont     = nullptr;
ImFont* g_headingFont   = nullptr;
// Icon-only fonts for large icons, one per size in kIconFontSizes
ImFont* g_iconFonts[8]  = {};
float   g_iconFontSizes[8] = {};
int     g_iconFontCount = 0;
bool    g_iconsLoaded   = false;
float   g_dpiScale  = 1.0f;

// Inline icons are merged at the UI font's size. Large icons (Content
// Browser tiles, drag preview) are baked at several sizes and drawn at
// exactly one of them: a glyph scaled in the atlas is resampled bilinearly
// without mipmaps and comes out soft, so snapping the size is what keeps it
// sharp. Sizes at 100% scaling; DPI applies on top. Tiles are 48..160 px
// with the icon at ~62%, so 24..96 covers them.
constexpr float kUiFontSize      = 16.0f;
constexpr float kIconFontSizes[] = {24.0f, 32.0f, 40.0f, 48.0f, 64.0f, 80.0f, 96.0f};

constexpr ImVec4 Rgb(int r, int g, int b, float a = 1.0f) {
    return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

// First existing path in the list, or nullptr
template <size_t N>
const char* FirstExisting(const char* (&paths)[N]) {
    for (const char* path : paths)
        if (std::filesystem::exists(path)) return path;
    return nullptr;
}

// Editor resources (editor/resources/, copied next to the exe by a post-build
// step) are found relative to the exe, not the working directory: asset paths
// are working-directory relative, editor resources aren't
std::filesystem::path ExecutableDirectory() {
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return std::filesystem::path(buffer).parent_path();
}

// The icon font's path as UTF-8 (what ImGui's file functions take), or empty
// when it's missing
std::string IconFontPath() {
    const std::filesystem::path path = ExecutableDirectory() / "resources" / "fonts" / "lucide.ttf";
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return {};
    const std::u8string utf8 = path.u8string();
    return {reinterpret_cast<const char*>(utf8.data()), utf8.size()};
}

// Zero-terminated ImGui glyph ranges covering exactly the editor's icons
// (EditorIcons::Codepoints), so the atlas holds those glyphs and not the
// whole font. Static: ImFontConfig keeps the pointer until the atlas is built.
const ImWchar* IconGlyphRanges() {
    static const std::vector<ImWchar> ranges = [] {
        const std::vector<uint32_t> codepoints = EditorIcons::Codepoints(); // sorted, unique
        std::vector<ImWchar> out;
        for (size_t i = 0; i < codepoints.size();) {
            size_t end = i; // one [first, last] pair per run of consecutive codepoints
            while (end + 1 < codepoints.size() && codepoints[end + 1] == codepoints[end] + 1) ++end;
            out.push_back(static_cast<ImWchar>(codepoints[i]));
            out.push_back(static_cast<ImWchar>(codepoints[end]));
            i = end + 1;
        }
        out.push_back(0);
        return out;
    }();
    return ranges.data();
}

// Merges the icon glyphs into the font added just before this call, so a
// label like ICON " Play" draws from one font
bool MergeIconFont(const std::string& path, const float dpiScale) {
    ImFontConfig cfg;
    cfg.MergeMode        = true;
    cfg.PixelSnapH       = true;
    cfg.OversampleH      = 2;
    cfg.OversampleV      = 2;
    cfg.GlyphMinAdvanceX = kUiFontSize * dpiScale;        // icons line up in columns (menus, tree rows)
    cfg.GlyphOffset      = ImVec2(0.0f, 2.0f * dpiScale); // sit on Segoe UI's baseline, not above it
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), kUiFontSize * dpiScale, &cfg,
                                                    IconGlyphRanges()) != nullptr;
}

// Icon-only fonts for large icons, baked at every size in kIconFontSizes.
// Always baked, whatever the ImGui version: ImGui 1.92 only rasterises at
// the size drawn when the renderer backend supports dynamic textures
// (ImGuiBackendFlags_RendererHasTextures); otherwise it falls back to
// scaling the baked glyphs, which is exactly the blur this avoids.
void AddLargeIconFonts(const std::string& path, const float dpiScale) {
    g_iconFontCount = 0;
    for (const float size : kIconFontSizes) {
        ImFontConfig cfg;
        cfg.OversampleH = 1; // drawn at exactly this size, so no sub-pixel oversampling needed
        cfg.OversampleV = 1;
        cfg.PixelSnapH  = true;
        const float pixels = std::round(size * dpiScale);
        if (ImFont* font = ImGui::GetIO().Fonts->AddFontFromFileTTF(path.c_str(), pixels, &cfg, IconGlyphRanges())) {
            g_iconFonts[g_iconFontCount]     = font;
            g_iconFontSizes[g_iconFontCount] = pixels;
            ++g_iconFontCount;
        }
    }
}

void LoadFonts(float dpiScale) {
    ImGuiIO& io = ImGui::GetIO();

    // Segoe UI ships with every Windows install, so there's no asset to manage.
    // Swap these for fonts in your repo (e.g. Inter) if you want it portable.
    const char* regular[] = { "C:/Windows/Fonts/segoeui.ttf" };
    const char* bold[]    = { "C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/segoeui.ttf" };

    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;

    // The first font added is ImGui's default for the whole UI
    if (const char* path = FirstExisting(regular))
        io.Fonts->AddFontFromFileTTF(path, kUiFontSize * dpiScale, &cfg);
    else
        io.Fonts->AddFontDefault(); // fallback: ProggyClean

    // Icons merge into the default font, so they must come right after it.
    // Without the file the editor still starts; icons fall back to text labels.
    const std::string iconPath = IconFontPath();
    g_iconsLoaded   = !iconPath.empty() && MergeIconFont(iconPath, dpiScale);
    g_iconFontCount = 0;
    if (!g_iconsLoaded) {
        static bool warned = false; // once, not on every font rebuild
        if (!warned) Log::Warning("Editor icons: resources/fonts/lucide.ttf not found next to the editor - using text labels");
        warned = true;
    }

    // Dialog body text
    if (const char* path = FirstExisting(regular))
        g_largeFont = io.Fonts->AddFontFromFileTTF(path, 18.0f * dpiScale, &cfg);

    // Toast titles
    if (const char* path = FirstExisting(bold))
        g_titleFont = io.Fonts->AddFontFromFileTTF(path, 20.0f * dpiScale, &cfg);

    // Dialog headings
    if (const char* path = FirstExisting(bold))
        g_headingFont = io.Fonts->AddFontFromFileTTF(path, 24.0f * dpiScale, &cfg);

    // Content Browser tiles and the drag preview
    if (g_iconsLoaded) {
        AddLargeIconFonts(iconPath, dpiScale);
        Log::Info("Editor icons: ImGui {}, icon font baked at {} sizes", IMGUI_VERSION, g_iconFontCount);
    }
}

void ApplyMetrics(ImGuiStyle& s) {
    s.WindowPadding     = ImVec2(10, 10);
    s.FramePadding      = ImVec2(8, 5);
    s.CellPadding       = ImVec2(6, 4);
    s.ItemSpacing       = ImVec2(8, 6);
    s.ItemInnerSpacing  = ImVec2(6, 4);
    s.IndentSpacing     = 16.0f;
    s.ScrollbarSize     = 12.0f;
    s.GrabMinSize       = 10.0f;

    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.PopupBorderSize   = 1.0f;
    s.FrameBorderSize   = 0.0f;

    // Tabs in the Unreal style: flat, no accent line on top. The selected tab
    // takes the panel colour so it reads as part of the panel below it; the
    // tab bar has a thin line under the unselected tabs.
    s.TabBorderSize      = 0.0f;
    s.TabBarBorderSize   = 1.0f;
    s.TabBarOverlineSize = 0.0f; // the highlight line above the selected tab

    s.WindowRounding    = 6.0f;
    s.ChildRounding     = 4.0f;
    s.FrameRounding     = 4.0f;
    s.PopupRounding     = 4.0f;
    s.ScrollbarRounding = 6.0f;
    s.GrabRounding      = 4.0f;
    s.TabRounding       = 3.0f; // slight top rounding, like Unreal

    s.WindowTitleAlign         = ImVec2(0.0f, 0.5f);
    s.WindowMenuButtonPosition = ImGuiDir_None; // hides the little dock triangle
    s.SeparatorTextBorderSize  = 1.0f;
}

void ApplyColors(ImGuiStyle& s) {
    // Wider spacing between layers for clearer separation
    const ImVec4 bg0    = Rgb(16, 16, 18);    // deepest: docking bg, title bars, tab strip
    const ImVec4 bg1    = Rgb(30, 30, 34);    // window bg
    const ImVec4 bg2    = Rgb(48, 48, 55);    // frames / inputs / buttons
    const ImVec4 bg3    = Rgb(64, 64, 74);    // hovered
    const ImVec4 bg4    = Rgb(80, 80, 92);    // active / pressed
    const ImVec4 border = Rgb(60, 60, 68);    // clearly visible against bg1
    const ImVec4 text   = Rgb(240, 240, 244);
    const ImVec4 textDim= Rgb(140, 140, 150);
    const ImVec4 accent = Rgb(86, 156, 255);
    const ImVec4 accentHover  = Rgb(110, 172, 255);
    const ImVec4 accentActive = Rgb(64, 132, 235);
    const ImVec4 accentSoft   = Rgb(86, 156, 255, 0.40f);

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                 = text;
    c[ImGuiCol_TextDisabled]         = textDim;
    c[ImGuiCol_WindowBg]             = bg1;
    c[ImGuiCol_ChildBg]              = bg1;
    c[ImGuiCol_PopupBg]              = Rgb(38, 38, 43, 0.99f);
    c[ImGuiCol_Border]               = border;
    c[ImGuiCol_BorderShadow]         = ImVec4(0, 0, 0, 0);

    c[ImGuiCol_FrameBg]              = bg2;
    c[ImGuiCol_FrameBgHovered]       = bg3;
    c[ImGuiCol_FrameBgActive]        = bg4;

    c[ImGuiCol_TitleBg]              = bg0;
    c[ImGuiCol_TitleBgActive]        = bg0;
    c[ImGuiCol_TitleBgCollapsed]     = bg0;
    c[ImGuiCol_MenuBarBg]            = bg0;

    c[ImGuiCol_ScrollbarBg]          = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab]        = bg3;
    c[ImGuiCol_ScrollbarGrabHovered] = bg4;
    c[ImGuiCol_ScrollbarGrabActive]  = accentActive;

    c[ImGuiCol_CheckMark]            = accent;
    c[ImGuiCol_SliderGrab]           = accent;
    c[ImGuiCol_SliderGrabActive]     = accentActive;

    c[ImGuiCol_Button]               = bg2;
    c[ImGuiCol_ButtonHovered]        = bg3;
    c[ImGuiCol_ButtonActive]         = accentActive;

    c[ImGuiCol_Header]               = accentSoft;                 // selected tree/list items
    c[ImGuiCol_HeaderHovered]        = Rgb(86, 156, 255, 0.25f);
    c[ImGuiCol_HeaderActive]         = Rgb(86, 156, 255, 0.55f);

    c[ImGuiCol_Separator]            = border;
    c[ImGuiCol_SeparatorHovered]     = accentHover;
    c[ImGuiCol_SeparatorActive]      = accent;

    c[ImGuiCol_ResizeGrip]           = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ResizeGripHovered]    = accentSoft;
    c[ImGuiCol_ResizeGripActive]     = accent;

    // Tabs: unselected tabs sit in the dark tab bar, the selected tab is the
    // panel colour. No overline in any state.
    c[ImGuiCol_Tab]                  = bg0;
    c[ImGuiCol_TabHovered]           = Rgb(40, 40, 46);
    c[ImGuiCol_TabSelected]          = bg1;                 // focused panel
    c[ImGuiCol_TabSelectedOverline]  = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TabDimmed]            = bg0;
    c[ImGuiCol_TabDimmedSelected]    = bg1;                 // unfocused panel: same, so tabs don't flicker on focus
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0, 0, 0, 0);

    c[ImGuiCol_DockingPreview]       = Rgb(86, 156, 255, 0.4f);
    c[ImGuiCol_DockingEmptyBg]       = bg0;

    c[ImGuiCol_TableHeaderBg]        = bg2;
    c[ImGuiCol_TableBorderStrong]    = border;
    c[ImGuiCol_TableBorderLight]     = Rgb(44, 44, 50);
    c[ImGuiCol_TableRowBg]           = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt]        = Rgb(255, 255, 255, 0.05f); // alternating rows (Scene Tree, tables)

    c[ImGuiCol_TextSelectedBg]       = accentSoft;
    c[ImGuiCol_DragDropTarget]       = accent;
    c[ImGuiCol_NavCursor]            = accent;
    c[ImGuiCol_ModalWindowDimBg]     = Rgb(0, 0, 0, 0.6f);
}

} // namespace

void ApplyEditorTheme(float dpiScale) {
    g_dpiScale = dpiScale > 0.0f ? dpiScale : 1.0f;
    LoadFonts(g_dpiScale);

    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();          // start from clean defaults
    ImGui::StyleColorsDark(&style);
    ApplyMetrics(style);
    ApplyColors(style);
    style.ScaleAllSizes(g_dpiScale);
}

ImFont* GetTitleFont()     { return g_titleFont; }
ImFont* GetLargeFont()     { return g_largeFont; }
ImFont* GetHeadingFont()   { return g_headingFont; }
float   GetDpiScale()      { return g_dpiScale; }
bool    IconsLoaded()      { return g_iconsLoaded; }
ImFont* GetIconFont(const float pixelSize, float* outSize) {
    // No baked sizes (the icon font failed to load): the default font
    if (g_iconFontCount == 0) {
        if (outSize) *outSize = pixelSize;
        return ImGui::GetFont();
    }
    // The largest baked size that fits, or the smallest one
    int best = 0;
    for (int i = 0; i < g_iconFontCount; ++i)
        if (g_iconFontSizes[i] <= pixelSize) best = i;
    if (outSize) *outSize = g_iconFontSizes[best];
    return g_iconFonts[best];
}

} // namespace nox::editor