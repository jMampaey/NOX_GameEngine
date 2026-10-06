#include "content_browser_panel.hpp"
#include "editor_theme.hpp"
#include "panel_utils.hpp"
#include "cooker.hpp" // AssetTypeFromSourcePath

#include <imgui.h>
#include <imgui_internal.h> // ImGuiSettingsHandler (tile size in imgui.ini)

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <commdlg.h>
#include <shellapi.h>

namespace fs = std::filesystem;

namespace {
    constexpr const char* kDeletePopup      = "Delete###content_browser_delete";
    constexpr const char* kTileContextMenu  = "content_browser_tile_context";
    constexpr const char* kGridContextMenu  = "content_browser_grid_context";
    constexpr const char* kNewMenu          = "content_browser_new_menu";
    constexpr const char* kSettingsTypeName = "NoxContentBrowser";

    constexpr float kMinTileSize = 48.f;
    constexpr float kMaxTileSize = 160.f;

    // Fallback refresh for changes that send no event (folders and scenes
    // made in Explorer)
    constexpr auto kRefreshInterval = std::chrono::seconds(2);

    // Status colours — the toast colours (engine_design.md, Editor UI)
    const ImVec4 kWarningColor = {1.00f, 0.80f, 0.30f, 1.f};
    const ImVec4 kErrorColor   = {1.00f, 0.40f, 0.40f, 1.f};

    std::string ParentOf(const std::string& path) {
        const size_t slash = path.rfind('/');
        return slash == std::string::npos ? std::string() : path.substr(0, slash);
    }

    // text cut to width with "..." — tile labels are one line
    std::string FitText(const std::string& text, const float width) {
        if (ImGui::CalcTextSize(text.c_str()).x <= width) return text;
        const float dots = ImGui::CalcTextSize("...").x;
        size_t      n    = text.size();
        while (n > 0 && ImGui::CalcTextSize(text.c_str(), text.c_str() + n).x + dots > width) --n;
        return text.substr(0, n) + "...";
    }

    // After SameLine: moves the cursor so an item of this width ends at the
    // right edge (or stays put if there isn't room)
    void RightAlign(const float width) {
        const float free = ImGui::GetContentRegionAvail().x - width;
        if (free > 0.f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + free);
    }

    const char* KindLabel(const BrowserItemKind kind) {
        switch (kind) {
            case BrowserItemKind::Folder:  return "Folder";
            case BrowserItemKind::Mesh:    return "Mesh";
            case BrowserItemKind::Texture: return "Texture";
            case BrowserItemKind::Scene:    return "Scene";
            case BrowserItemKind::Material: return "Material";
        }
        return "";
    }

    // ── Type icons, drawn with shapes (no icon assets yet) ─────────────────
    // Theme colours only, so a palette change reaches them too.
    void DrawTypeIcon(ImDrawList* draw, const BrowserItemKind kind, const ImVec2 min, const float size) {
        const float  pad   = size * 0.18f;
        const ImVec2 a     = {min.x + pad, min.y + pad};
        const ImVec2 b     = {min.x + size - pad, min.y + size - pad};
        const float  w     = b.x - a.x;
        const float  h     = b.y - a.y;
        const float  line  = std::max(1.f, size / 40.f);
        const ImU32  text  = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32  muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        const ImU32  acc   = ImGui::GetColorU32(ImGuiCol_CheckMark);
        const ImU32  fill  = ImGui::GetColorU32(ImGuiCol_FrameBgHovered);

        switch (kind) {
            case BrowserItemKind::Folder: {
                // Tab on top-left, then the body
                const float tabH = h * 0.16f;
                draw->AddRectFilled({a.x, a.y + h * 0.10f}, {a.x + w * 0.42f, a.y + h * 0.10f + tabH * 2.f},
                                    acc, size * 0.04f);
                draw->AddRectFilled({a.x, a.y + h * 0.10f + tabH}, b, acc, size * 0.05f);
                draw->AddRectFilled({a.x, a.y + h * 0.10f + tabH * 2.f}, b, fill, size * 0.05f);
                draw->AddRect({a.x, a.y + h * 0.10f + tabH}, b, muted, size * 0.05f, 0, line);
                break;
            }
            case BrowserItemKind::Mesh: {
                // Wireframe cube: front face, back face, connecting edges
                const float  d  = w * 0.28f;
                const ImVec2 f0 = {a.x, a.y + d}, f1 = {b.x - d, b.y};
                const ImVec2 k0 = {a.x + d, a.y}, k1 = {b.x, b.y - d};
                draw->AddRectFilled(f0, f1, fill);
                draw->AddRect(k0, k1, muted, 0.f, 0, line);
                draw->AddRect(f0, f1, acc, 0.f, 0, line * 1.5f);
                draw->AddLine(f0, k0, acc, line * 1.5f);
                draw->AddLine({f1.x, f0.y}, {k1.x, k0.y}, acc, line * 1.5f);
                draw->AddLine(f1, k1, acc, line * 1.5f);
                draw->AddLine({f0.x, f1.y}, {k0.x, k1.y}, muted, line);
                break;
            }
            case BrowserItemKind::Texture: {
                // A picture frame with a mountain and a sun
                draw->AddRectFilled(a, b, fill, size * 0.04f);
                draw->AddRect(a, b, muted, size * 0.04f, 0, line);
                draw->AddTriangleFilled({a.x + w * 0.08f, b.y - h * 0.10f}, {a.x + w * 0.40f, a.y + h * 0.40f},
                                        {a.x + w * 0.70f, b.y - h * 0.10f}, acc);
                draw->AddTriangleFilled({a.x + w * 0.45f, b.y - h * 0.10f}, {a.x + w * 0.68f, a.y + h * 0.55f},
                                        {b.x - w * 0.08f, b.y - h * 0.10f}, text);
                draw->AddCircleFilled({a.x + w * 0.76f, a.y + h * 0.26f}, w * 0.09f, text);
                break;
            }
            case BrowserItemKind::Scene: {
                // A globe: circle, equator, meridian ellipse
                const ImVec2 c = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
                const float  r = std::min(w, h) * 0.5f;
                draw->AddCircleFilled(c, r, fill, 32);
                draw->AddCircle(c, r, acc, 32, line * 1.5f);
                draw->AddLine({c.x - r, c.y}, {c.x + r, c.y}, acc, line);
                // Meridian: an ellipse as a polyline (AddEllipse needs ImGui 1.90+)
                ImVec2 points[33];
                for (int i = 0; i <= 32; ++i) {
                    const float t = static_cast<float>(i) / 32.f * 6.2831853f;
                    points[i]     = {c.x + std::cos(t) * r * 0.45f, c.y + std::sin(t) * r};
                }
                draw->AddPolyline(points, 33, acc, ImDrawFlags_None, line);
                break;
            }
            case BrowserItemKind::Material: {
                // A shaded sphere: base, a darker lower-right crescent, a highlight
                const ImVec2 c = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
                const float  r = std::min(w, h) * 0.5f;
                draw->AddCircleFilled(c, r, acc, 40);
                draw->AddCircleFilled({c.x + r * 0.18f, c.y + r * 0.18f}, r * 0.80f, fill, 40);
                draw->AddCircleFilled({c.x - r * 0.08f, c.y - r * 0.08f}, r * 0.78f, acc, 40);
                draw->AddCircleFilled({c.x - r * 0.38f, c.y - r * 0.38f}, r * 0.16f, text, 20);
                draw->AddCircle(c, r, muted, 40, line);
                break;
            }
        }
    }

    // Keeps GetOpenFileName from changing the working directory, which asset
    // and shader paths are relative to (same as EditorUI's dialogs)
    struct WorkingDirectoryGuard {
        char saved[MAX_PATH] = {};
        WorkingDirectoryGuard() { GetCurrentDirectoryA(MAX_PATH, saved); }
        ~WorkingDirectoryGuard() { if (saved[0]) SetCurrentDirectoryA(saved); }
        WorkingDirectoryGuard(const WorkingDirectoryGuard&)            = delete;
        WorkingDirectoryGuard& operator=(const WorkingDirectoryGuard&) = delete;
    };
}

// ── Lifetime ───────────────────────────────────────────────────────────────

void ContentBrowserPanel::Init(AssetWatcher* watcher, const AssetDatabase* database, EventBus* bus) {
    Shutdown();
    m_watcher  = watcher;
    m_database = database;
    m_bus      = bus;
    m_dirty    = true;
    if (!m_bus) return;
    m_bus->Subscribe(EVENT_ASSET_ADDED,   &ContentBrowserPanel::OnAssetEvent, this);
    m_bus->Subscribe(EVENT_ASSET_MOVED,   &ContentBrowserPanel::OnAssetEvent, this);
    m_bus->Subscribe(EVENT_ASSET_REMOVED, &ContentBrowserPanel::OnAssetEvent, this);
    m_bus->Subscribe(EVENT_ASSET_FILE_OP, &ContentBrowserPanel::OnFileOp,     this);
}

void ContentBrowserPanel::Shutdown() {
    if (!m_bus) return;
    m_bus->Unsubscribe(EVENT_ASSET_ADDED,   &ContentBrowserPanel::OnAssetEvent);
    m_bus->Unsubscribe(EVENT_ASSET_MOVED,   &ContentBrowserPanel::OnAssetEvent);
    m_bus->Unsubscribe(EVENT_ASSET_REMOVED, &ContentBrowserPanel::OnAssetEvent);
    m_bus->Unsubscribe(EVENT_ASSET_FILE_OP, &ContentBrowserPanel::OnFileOp);
    m_bus = nullptr;
}

void ContentBrowserPanel::RegisterSettingsHandler() {
    ImGuiSettingsHandler handler;
    handler.TypeName   = kSettingsTypeName;
    handler.TypeHash   = ImHashStr(kSettingsTypeName);
    handler.UserData   = this;
    handler.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler*, const char*) -> void* {
        return reinterpret_cast<void*>(1); // one [Settings] entry; any non-null token works
    };
    handler.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler* self, void*, const char* line) {
        constexpr const char* key = "TileSize=";
        if (std::strncmp(line, key, std::strlen(key)) != 0) return;
        const float value = std::strtof(line + std::strlen(key), nullptr);
        if (value > 0.f)
            static_cast<ContentBrowserPanel*>(self->UserData)->m_tileSize =
                std::clamp(value, kMinTileSize, kMaxTileSize);
    };
    handler.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* self, ImGuiTextBuffer* out) {
        out->appendf("[%s][Settings]\nTileSize=%d\n\n", self->TypeName,
                     static_cast<int>(static_cast<ContentBrowserPanel*>(self->UserData)->m_tileSize));
    };
    ImGui::AddSettingsHandler(&handler); // ImGui copies the struct
}

// ── Events (main thread, from AssetWatcher::FlushEvents) ───────────────────

void ContentBrowserPanel::OnAssetEvent(const void* /*data*/, void* user) {
    static_cast<ContentBrowserPanel*>(user)->m_dirty = true;
}

void ContentBrowserPanel::OnFileOp(const void* data, void* user) {
    auto*       self  = static_cast<ContentBrowserPanel*>(user);
    const auto* event = static_cast<const AssetFileOpEvent*>(data);
    const std::string path = event->path;
    self->m_dirty = true;

    if (!event->succeeded) {
        // Nothing to wait for any more
        if (path == self->m_selectAfterRebuild) self->m_selectAfterRebuild.clear();
        if (path == self->m_renameAfterCreate) self->m_renameAfterCreate.clear();
        if (event->op == AssetFileOp::Move)
            std::erase_if(self->m_pendingMoves, [&](const PendingMove& m) { return m.from == path; });
        return;
    }

    if (event->op != AssetFileOp::Move) return;

    // Did this move take the open scene with it?
    for (auto it = self->m_pendingMoves.begin(); it != self->m_pendingMoves.end(); ++it) {
        if (it->to != path) continue;
        std::string sceneRelative, moved;
        if (self->OpenSceneRelative(&sceneRelative) && RemapMovedPath(sceneRelative, it->from, it->to, &moved) &&
            self->onSceneFileMoved)
            self->onSceneFileMoved(self->FullPath(moved));
        self->m_pendingMoves.erase(it);
        break;
    }
}

void ContentBrowserPanel::Tick() {
    if (!m_watcher || !m_database) return;

    const auto now = std::chrono::steady_clock::now();
    if (!m_dirty && now - m_lastRebuild < kRefreshInterval) return;
    m_dirty       = false;
    m_lastRebuild = now;

    m_model.Rebuild(*m_database, ListSourceTree(m_watcher->SourceRoot()));

    if (!m_selectAfterRebuild.empty() && m_model.FindItem(m_selectAfterRebuild) >= 0) {
        m_model.Select(m_selectAfterRebuild);
        m_selectAfterRebuild.clear();
    }
    if (!m_renameAfterCreate.empty() && m_model.FindItem(m_renameAfterCreate) >= 0) {
        m_model.Select(m_renameAfterCreate);
        BeginRename(m_renameAfterCreate);
        m_renameAfterCreate.clear();
    }
    // A rename whose tile vanished (deleted in Explorer, moved by an event)
    if (!m_renamePath.empty() && m_model.FindItem(m_renamePath) < 0) m_renamePath.clear();
}

// ── Frame ──────────────────────────────────────────────────────────────────

void ContentBrowserPanel::Draw() {
    if (!ImGui::GetDragDropPayload()) m_dragPaths.clear(); // the last drag ended

    m_windowVisible = false; // until Begin says otherwise (a closed panel or hidden tab takes no drops)
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }
    m_windowVisible = true;
    const ImVec2 windowPos  = ImGui::GetWindowPos();
    const ImVec2 windowSize = ImGui::GetWindowSize();
    m_windowMin[0] = windowPos.x;
    m_windowMin[1] = windowPos.y;
    m_windowMax[0] = windowPos.x + windowSize.x;
    m_windowMax[1] = windowPos.y + windowSize.y;

    if (!m_watcher || !m_database) {
        ImGui::TextDisabled("Asset pipeline not running.");
        ImGui::End();
        return;
    }

    DrawToolbar();

    // The grid takes everything between the toolbar and the status line —
    // no folder tree: the breadcrumb (with its subfolder menus) and the
    // folder tiles cover navigation
    DrawGrid(ImGui::GetFrameHeightWithSpacing());

    DrawStatusBar();

    if (m_openDelete) { ImGui::OpenPopup(kDeletePopup); m_openDelete = false; }
    DrawDeletePopup();

    HandleHistoryInput();

    // Navigation last: it rebuilds the tile list the loops above walked
    ApplyNavigation();

    ImGui::End();
}

void ContentBrowserPanel::DrawToolbar() {
    if (ImGui::Button("+ New")) ImGui::OpenPopup(kNewMenu);
    if (ImGui::BeginPopup(kNewMenu)) {
        if (ImGui::MenuItem("Folder")) NewFolder(m_model.CurrentFolder());
        if (ImGui::MenuItem("Scene")) NewScene(m_model.CurrentFolder());
        if (ImGui::MenuItem("Material")) NewMaterial(m_model.CurrentFolder());
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Import...")) Import();
    ImGui::SameLine();
    ImGui::TextDisabled("|");

    ImGui::SameLine();
    DrawHistoryButtons();

    // The breadcrumb gets whatever the search box leaves
    const float searchWidth = 200.f * nox::editor::GetDpiScale();
    ImGui::SameLine();
    DrawBreadcrumb(ImGui::GetContentRegionAvail().x - searchWidth - ImGui::GetStyle().ItemSpacing.x);

    // Search, right-aligned
    ImGui::SameLine();
    RightAlign(searchWidth);
    ImGui::SetNextItemWidth(searchWidth);
    if (ImGui::InputTextWithHint("##search", "Search", m_searchBuffer, sizeof(m_searchBuffer)))
        m_model.SetSearch(m_searchBuffer); // safe here: the grid hasn't been drawn yet
}

// ── History and breadcrumb (Unreal-style) ──────────────────────────────────

void ContentBrowserPanel::Navigate(const std::string& folder, const NavKind kind) {
    m_navigatePending = true;
    m_navigateTo      = folder;
    m_navigateKind    = kind;
}

void ContentBrowserPanel::ApplyNavigation() {
    if (!m_navigatePending) return;
    m_navigatePending = false;

    const std::string from = m_model.CurrentFolder();
    if (m_navigateTo == from) return;

    // Going up selects the folder we came out of, like Explorer and Unreal
    const bool ok = (!from.empty() && m_navigateTo == ParentOf(from)) ? m_model.GoUp()
                                                                     : m_model.SetCurrentFolder(m_navigateTo);
    if (!ok) return; // a folder that no longer exists: its history entry is dropped

    constexpr size_t kMaxHistory = 64;
    auto push = [&](std::vector<std::string>& stack) {
        stack.push_back(from);
        if (stack.size() > kMaxHistory) stack.erase(stack.begin());
    };
    switch (m_navigateKind) {
        case NavKind::Normal:
            push(m_backHistory);
            m_forwardHistory.clear();
            break;
        case NavKind::Back:    push(m_forwardHistory); break;
        case NavKind::Forward: push(m_backHistory);    break;
    }

    m_searchBuffer[0] = '\0';
    m_renamePath.clear();
}

void ContentBrowserPanel::HandleHistoryInput() {
    // Mouse side buttons over the panel, or Alt+Left / Alt+Right while it has focus
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows);
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
                         !ImGui::GetIO().WantTextInput;
    const bool alt     = ImGui::GetIO().KeyAlt;

    const bool back    = (hovered && ImGui::IsMouseClicked(3)) || (focused && alt && ImGui::IsKeyPressed(ImGuiKey_LeftArrow));
    const bool forward = (hovered && ImGui::IsMouseClicked(4)) || (focused && alt && ImGui::IsKeyPressed(ImGuiKey_RightArrow));

    if (back && !m_backHistory.empty()) {
        Navigate(m_backHistory.back(), NavKind::Back);
        m_backHistory.pop_back();
    } else if (forward && !m_forwardHistory.empty()) {
        Navigate(m_forwardHistory.back(), NavKind::Forward);
        m_forwardHistory.pop_back();
    }
}

void ContentBrowserPanel::DrawHistoryButtons() {
    ImGui::BeginDisabled(m_backHistory.empty());
    if (ImGui::ArrowButton("##back", ImGuiDir_Left)) {
        Navigate(m_backHistory.back(), NavKind::Back);
        m_backHistory.pop_back();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Back (Alt+Left)");

    ImGui::SameLine(0.f, 2.f);
    ImGui::BeginDisabled(m_forwardHistory.empty());
    if (ImGui::ArrowButton("##forward", ImGuiDir_Right)) {
        Navigate(m_forwardHistory.back(), NavKind::Forward);
        m_forwardHistory.pop_back();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Forward (Alt+Right)");
}

void ContentBrowserPanel::DrawBreadcrumb(const float width) {
    const std::vector<BreadcrumbEntry> crumbs = m_model.Breadcrumb();
    const ImGuiStyle& style        = ImGui::GetStyle();
    const float       frameHeight  = ImGui::GetFrameHeight();
    const float       chevronWidth = frameHeight * 0.75f;

    auto childrenOf = [&](const std::string& path) -> const std::vector<uint32_t>* {
        const int32_t index = m_model.FindFolder(path);
        return index >= 0 ? &m_model.Folders()[static_cast<size_t>(index)].children : nullptr;
    };
    auto hasChildren = [&](const std::string& path) {
        const auto* children = childrenOf(path);
        return children && !children->empty();
    };

    // Fold leading segments into "..." until the rest fits (the current
    // folder always shows)
    std::vector<float> widths;
    for (const BreadcrumbEntry& crumb : crumbs)
        widths.push_back(ImGui::CalcTextSize(crumb.name.c_str()).x + style.FramePadding.x * 2.f +
                         (hasChildren(crumb.path) ? chevronWidth : 0.f));
    const float overflowWidth = ImGui::CalcTextSize("...").x + style.FramePadding.x * 2.f;
    size_t      first         = 0;
    auto shownWidth = [&] {
        float total = first > 0 ? overflowWidth : 0.f;
        for (size_t i = first; i < widths.size(); ++i) total += widths[i];
        return total;
    };
    while (first + 1 < crumbs.size() && shownWidth() > width) ++first;

    // Flat buttons: only hover shows a frame
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.f, 0.f, 0.f, 0.f));
    bool firstPart = true;
    auto nextPart  = [&] {
        if (!firstPart) ImGui::SameLine(0.f, 0.f);
        firstPart = false;
    };

    if (first > 0) {
        nextPart();
        if (ImGui::Button("...##crumb_overflow")) ImGui::OpenPopup("crumb_overflow");
        if (ImGui::BeginPopup("crumb_overflow")) {
            for (size_t i = 0; i < first; ++i)
                if (ImGui::MenuItem(crumbs[i].name.c_str())) Navigate(crumbs[i].path);
            ImGui::EndPopup();
        }
    }

    for (size_t i = first; i < crumbs.size(); ++i) {
        const BreadcrumbEntry& crumb   = crumbs[i];
        const bool             current = i + 1 == crumbs.size();
        ImGui::PushID(static_cast<int>(i));

        nextPart();
        if (current) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark)); // accent
        if (ImGui::Button(crumb.name.c_str()) && !current) Navigate(crumb.path);
        if (current) ImGui::PopStyleColor();
        FolderDropTarget(crumb.path);

        // The arrow after a segment: a menu of its subfolders, the one on the
        // current path checked
        if (const auto* children = childrenOf(crumb.path); children && !children->empty()) {
            nextPart();
            const bool   open  = ImGui::IsPopupOpen("crumb_children");
            const ImVec2 min   = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##chevron", {chevronWidth, frameHeight})) ImGui::OpenPopup("crumb_children");
            const bool hovered = ImGui::IsItemHovered();

            ImDrawList* draw = ImGui::GetWindowDrawList();
            if (hovered || open)
                draw->AddRectFilled(min, {min.x + chevronWidth, min.y + frameHeight},
                                    ImGui::GetColorU32(open ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered),
                                    style.FrameRounding);
            const float scale = 0.6f;
            const float arrow = ImGui::GetFontSize() * scale;
            ImGui::RenderArrow(draw, {min.x + (chevronWidth - arrow) * 0.5f, min.y + (frameHeight - arrow) * 0.5f},
                               ImGui::GetColorU32(hovered || open ? ImGuiCol_Text : ImGuiCol_TextDisabled),
                               open ? ImGuiDir_Down : ImGuiDir_Right, scale);

            if (ImGui::BeginPopup("crumb_children")) {
                const std::string onPath = current ? std::string() : crumbs[i + 1].path;
                for (const uint32_t child : *children) {
                    const BrowserFolder& folder = m_model.Folders()[child];
                    if (ImGui::MenuItem(folder.name.c_str(), nullptr, folder.path == onPath)) Navigate(folder.path);
                }
                ImGui::EndPopup();
            }
        }
        ImGui::PopID();
    }
    ImGui::PopStyleColor();
}

// ── Drag and drop ──────────────────────────────────────────────────────────

void ContentBrowserPanel::BeginTileDrag(const uint32_t index) {
    if (!ImGui::BeginDragDropSource()) return;

    // Dragging an unselected tile drags it alone
    if (!m_model.IsSelected(index)) m_model.Click(index);

    if (m_dragPaths.empty()) { // first frame of this drag: build the payload once
        m_dragPayload = AssetDragPayload{};
        for (const BrowserItem* item : m_model.SelectedItems()) {
            DraggedKind kind = DraggedKind::Folder;
            switch (item->kind) {
                case BrowserItemKind::Folder:  kind = DraggedKind::Folder;  break;
                case BrowserItemKind::Mesh:    kind = DraggedKind::Mesh;    break;
                case BrowserItemKind::Texture: kind = DraggedKind::Texture; break;
                case BrowserItemKind::Scene:    kind = DraggedKind::Scene;    break;
                case BrowserItemKind::Material: kind = DraggedKind::Material; break;
            }
            if (!AssetDragDrop::Add(m_dragPayload, kind, item->id, item->name.c_str())) break;
            m_dragPaths.push_back(item->path);
        }
    }
    ImGui::SetDragDropPayload(kAssetPayloadType, &m_dragPayload, sizeof(m_dragPayload), ImGuiCond_Once);

    // Preview: the first item's icon, its name or the count
    const float  icon = ImGui::GetFrameHeight() * 1.5f;
    const ImVec2 min  = ImGui::GetCursorScreenPos();
    ImGui::Dummy({icon, icon});
    if (m_dragPayload.count > 0) {
        const auto kind = static_cast<BrowserItemKind>(m_dragPayload.items[0].kind); // same order
        DrawTypeIcon(ImGui::GetWindowDrawList(), kind, min, icon);
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        if (m_dragPayload.count == 1) ImGui::TextUnformatted(m_dragPayload.items[0].name);
        else ImGui::Text("%u items", m_dragPayload.count);
    }
    ImGui::EndDragDropSource();
}

bool ContentBrowserPanel::CanMoveInto(const std::string& folder) const {
    if (m_dragPaths.empty()) return false; // not a drag from this browser
    bool anyMoves = false;
    for (const std::string& path : m_dragPaths) {
        std::string unused;
        if (RemapMovedPath(folder, path, path, &unused)) return false; // into itself or its own subfolder
        if (ParentOf(path) != folder) anyMoves = true;
    }
    return anyMoves; // dropping where everything already is would do nothing
}

void ContentBrowserPanel::MoveInto(const std::string& folder) {
    for (const std::string& path : m_dragPaths) {
        if (ParentOf(path) == folder) continue;
        const std::string name = path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1);
        RequestMove(path, folder.empty() ? name : folder + "/" + name);
    }
    m_dragPaths.clear();
}

void ContentBrowserPanel::FolderDropTarget(const std::string& folder) {
    // Moves use this browser's own list of dragged paths; the copy is unused
    if (AssetDragPayload unused;
        PanelUtils::AssetDropTarget([&](const AssetDragPayload&) { return CanMoveInto(folder); }, &unused))
        MoveInto(folder);
}

// ── Grid ───────────────────────────────────────────────────────────────────

void ContentBrowserPanel::DrawGrid(const float statusHeight) {
    ImGui::BeginChild("tile_grid", {0.f, -statusHeight});

    const std::vector<BrowserItem>& items = m_model.Items();
    if (items.empty()) {
        ImGui::TextDisabled(m_model.Search().empty() ? "This folder is empty." : "Nothing matches the search.");
    }

    const float tileSize    = m_tileSize * nox::editor::GetDpiScale();
    const float labelHeight = ImGui::GetTextLineHeightWithSpacing();
    const float spacing     = ImGui::GetStyle().ItemSpacing.x;
    const float available   = ImGui::GetContentRegionAvail().x;
    const int   columns     = std::max(1, static_cast<int>((available + spacing) / (tileSize + spacing)));

    for (uint32_t i = 0; i < items.size(); ++i) {
        if (i % static_cast<uint32_t>(columns) != 0) ImGui::SameLine();
        DrawTile(i, tileSize, labelHeight);
    }

    // Empty space: a click clears the selection, a right-click offers New / Import
    if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered()) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_model.ClearSelection();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) m_openGridContext = true;
    }

    HandleGridKeys();

    if (m_openTileContext) { ImGui::OpenPopup(kTileContextMenu); m_openTileContext = false; }
    if (m_openGridContext) { ImGui::OpenPopup(kGridContextMenu); m_openGridContext = false; }
    DrawTileContextMenu();
    DrawGridContextMenu();

    ImGui::EndChild();
}

void ContentBrowserPanel::DrawTile(const uint32_t index, const float tileSize, const float labelHeight) {
    const BrowserItem& item = m_model.Items()[index];
    ImGui::PushID(item.path.c_str());

    // ── Being renamed: icon + text field, no selectable ────────────────────
    if (item.path == m_renamePath) {
        ImGui::BeginGroup();
        const ImVec2 iconMin = ImGui::GetCursorScreenPos();
        ImGui::Dummy({tileSize, tileSize});
        DrawTypeIcon(ImGui::GetWindowDrawList(), item.kind, iconMin, tileSize);

        if (m_renameFocus) {
            ImGui::SetKeyboardFocusHere();
            m_renameFocus = false;
        }
        ImGui::SetNextItemWidth(tileSize);
        ImGui::InputText("##rename", m_renameBuffer, sizeof(m_renameBuffer), ImGuiInputTextFlags_AutoSelectAll);
        // Enter or clicking elsewhere commits (like Explorer); Escape cancels
        if (ImGui::IsItemDeactivated()) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) m_renamePath.clear();
            else CommitRename();
        }
        ImGui::EndGroup();
        ImGui::PopID();
        return;
    }

    // ── Normal tile ────────────────────────────────────────────────────────
    // A material with unsaved edits is marked, like a document tab's '*'
    const bool unsaved = item.kind == BrowserItemKind::Material && isMaterialDirty && isMaterialDirty(item.id);

    const bool   selected = m_model.IsSelected(index);
    const ImVec2 min      = ImGui::GetCursorScreenPos();
    const ImVec2 size     = {tileSize, tileSize + labelHeight};

    if (ImGui::Selectable("##tile", selected, ImGuiSelectableFlags_AllowDoubleClick, size)) {
        const ImGuiIO& io = ImGui::GetIO();
        m_model.Click(index, {io.KeyCtrl, io.KeyShift});
    }
    BeginTileDrag(index);
    if (item.kind == BrowserItemKind::Folder) FolderDropTarget(item.path);
    const bool hovered = ImGui::IsItemHovered();
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) Activate(item);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        if (!selected) m_model.Click(index); // right-click on an unselected tile acts on it alone
        m_openTileContext = true;
    }
    if (hovered && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s\n%s%s", item.path.c_str(), KindLabel(item.kind),
                          unsaved ? "\nUnsaved changes" : "");

    ImDrawList* draw = ImGui::GetWindowDrawList();
    DrawTypeIcon(draw, item.kind, min, tileSize);

    const std::string label = FitText(unsaved ? item.name + "*" : item.name, tileSize);
    const float       textWidth = ImGui::CalcTextSize(label.c_str()).x;
    draw->AddText({min.x + (tileSize - textWidth) * 0.5f, min.y + tileSize}, ImGui::GetColorU32(ImGuiCol_Text),
                  label.c_str());

    ImGui::PopID();
}

void ContentBrowserPanel::HandleGridKeys() {
    if (!ImGui::IsWindowFocused() || !m_renamePath.empty() || ImGui::GetIO().WantTextInput) return;

    const std::vector<const BrowserItem*> selection = m_model.SelectedItems();
    if (ImGui::IsKeyPressed(ImGuiKey_F2) && selection.size() == 1) BeginRename(selection[0]->path);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) && !selection.empty()) BeginDelete(m_model.SelectedPaths());
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) && selection.size() == 1) Activate(*selection[0]);
    if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !m_model.CurrentFolder().empty()) {
        Navigate(ParentOf(m_model.CurrentFolder()));
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A)) m_model.SelectAll();
}

void ContentBrowserPanel::DrawTileContextMenu() {
    if (!ImGui::BeginPopup(kTileContextMenu)) return;

    const std::vector<const BrowserItem*> selection = m_model.SelectedItems();
    const BrowserItem* single = selection.size() == 1 ? selection[0] : nullptr;

    if (single && (single->kind == BrowserItemKind::Folder || single->kind == BrowserItemKind::Scene ||
                   single->kind == BrowserItemKind::Material)) {
        // A scene can't be opened while playing (Stop would undo it); a folder or material can
        const bool canOpen = single->kind != BrowserItemKind::Scene || Editing();
        if (ImGui::MenuItem("Open", "Enter", false, canOpen)) Activate(*single);
        ImGui::Separator();
    }
    // Disabled unless exactly one tile is selected; the explicit check also lets
    // the compiler and static analysis see that `single` is valid when it is used
    if (ImGui::MenuItem("Rename", "F2", false, single != nullptr) && single) BeginRename(single->path);
    if (ImGui::MenuItem("Delete", "Del", false, !selection.empty())) BeginDelete(m_model.SelectedPaths());

    if (single) {
        ImGui::Separator();
        if (single->id.IsValid()) {
            if (ImGui::MenuItem("Copy UUID")) {
                char uuid[AssetID::kStringSize];
                single->id.ToString(uuid, sizeof(uuid));
                ImGui::SetClipboardText(uuid);
            }
            if (ImGui::MenuItem("Show in Assets panel") && onShowInAssets) onShowInAssets(single->id);
        }
        if (ImGui::MenuItem("Reveal in Explorer"))
            RevealInExplorer(single->path, single->kind == BrowserItemKind::Folder);
    }
    ImGui::EndPopup();
}

void ContentBrowserPanel::DrawGridContextMenu() {
    if (!ImGui::BeginPopup(kGridContextMenu)) return;
    if (ImGui::MenuItem("New Folder")) NewFolder(m_model.CurrentFolder());
    if (ImGui::MenuItem("New Scene")) NewScene(m_model.CurrentFolder());
    if (ImGui::MenuItem("New Material")) NewMaterial(m_model.CurrentFolder());
    if (ImGui::MenuItem("Import...")) Import();
    ImGui::Separator();
    if (ImGui::MenuItem("Reveal in Explorer")) RevealInExplorer(m_model.CurrentFolder(), true);
    ImGui::EndPopup();
}

void ContentBrowserPanel::DrawStatusBar() {
    const uint32_t count    = static_cast<uint32_t>(m_model.Items().size());
    const uint32_t selected = m_model.SelectedCount();
    ImGui::AlignTextToFramePadding();
    if (selected > 0) ImGui::TextDisabled("%u item%s - %u selected", count, count == 1 ? "" : "s", selected);
    else ImGui::TextDisabled("%u item%s", count, count == 1 ? "" : "s");

    const float sliderWidth = 120.f * nox::editor::GetDpiScale();
    ImGui::SameLine();
    RightAlign(sliderWidth);
    ImGui::SetNextItemWidth(sliderWidth);
    if (ImGui::SliderFloat("##tile_size", &m_tileSize, kMinTileSize, kMaxTileSize, "")) ImGui::MarkIniSettingsDirty();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tile size");
}

// ── Delete ─────────────────────────────────────────────────────────────────

void ContentBrowserPanel::BeginDelete(const std::vector<std::string>& paths) {
    if (paths.empty()) return;
    m_deletePlan = {};
    m_deletePlan.paths = paths;

    // The open scene can't go (Decision 6)
    std::string sceneRelative, unused;
    if (OpenSceneRelative(&sceneRelative))
        for (const std::string& path : paths)
            if (RemapMovedPath(sceneRelative, path, path, &unused)) m_deletePlan.blocked = true; // at or under path

    // One line per selected item; folders say what's in them
    for (const std::string& path : paths) {
        const int32_t folder = m_model.FindFolder(path);
        if (folder > 0) {
            const size_t assets = m_model.AssetsUnder({path}).size();
            const size_t scenes = m_model.ScenesUnder({path}).size();
            char         label[256];
            std::snprintf(label, sizeof(label), "%s/  (%zu asset%s, %zu scene%s)", path.c_str(), assets,
                          assets == 1 ? "" : "s", scenes, scenes == 1 ? "" : "s");
            m_deletePlan.entries.push_back({label, {}});
        } else {
            m_deletePlan.entries.push_back({path, {}});
        }
    }

    // Assets still used by the open scene (other scene files aren't scanned)
    const std::vector<const AssetRecord*> assets = m_model.AssetsUnder(paths);
    for (const AssetRecord* record : assets)
        if (record->type == AssetType::Material && isMaterialDirty && isMaterialDirty(record->id))
            m_deletePlan.unsaved.push_back(record->sourcePath);
    std::vector<AssetID>                  ids;
    for (const AssetRecord* record : assets) ids.push_back(record->id);
    const std::vector<uint32_t> counts = CountEntityReferences(m_scene, m_materials, ids);
    for (size_t i = 0; i < assets.size(); ++i) {
        if (counts[i] == 0) continue;
        char usage[96];
        std::snprintf(usage, sizeof(usage), "used by %u entit%s in the open scene", counts[i],
                      counts[i] == 1 ? "y" : "ies");
        m_deletePlan.entries.push_back({assets[i]->sourcePath, usage});
    }

    m_openDelete = true;
}

void ContentBrowserPanel::DrawDeletePopup() {
    const float dpi = nox::editor::GetDpiScale();
    ImGui::SetNextWindowSize({460.f * dpi, 0.f});
    if (!ImGui::BeginPopupModal(kDeletePopup, nullptr, ImGuiWindowFlags_NoResize)) return;

    const size_t count = m_deletePlan.paths.size();
    ImGui::Text("Delete %zu item%s?", count, count == 1 ? "" : "s");
    ImGui::TextDisabled("Files and their .meta go to the Recycle Bin.");
    ImGui::Separator();

    // Selected items first, then the in-use list (entries with a usage note)
    const float listHeight = std::min(220.f * dpi, ImGui::GetTextLineHeightWithSpacing() *
                                                       static_cast<float>(m_deletePlan.entries.size() + 2));
    ImGui::BeginChild("delete_list", {0.f, listHeight});
    bool inUseHeader = false;
    for (const DeleteEntry& entry : m_deletePlan.entries) {
        if (entry.inUse.empty()) {
            ImGui::BulletText("%s", entry.label.c_str());
            continue;
        }
        if (!inUseHeader) {
            ImGui::Spacing();
            ImGui::TextColored(kWarningColor, "Still referenced - these entities will show a missing asset:");
            inUseHeader = true;
        }
        ImGui::BulletText("%s", entry.label.c_str());
        ImGui::SameLine();
        ImGui::TextColored(kWarningColor, "%s", entry.inUse.c_str());
    }
    ImGui::EndChild();

    if (!m_deletePlan.unsaved.empty()) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextColored(kWarningColor, "Unsaved changes to %zu material%s will be lost.",
                           m_deletePlan.unsaved.size(), m_deletePlan.unsaved.size() == 1 ? "" : "s");
        ImGui::PopTextWrapPos();
    }

    if (m_deletePlan.blocked) {
        const std::string name = m_document ? m_document->DisplayName() : "the open scene";
        ImGui::TextColored(kErrorColor, "The open scene (%s) is part of this. Open another scene first.",
                           name.c_str());
    } else {
        ImGui::TextDisabled("Renames and moves keep references; a delete doesn't.");
    }

    ImGui::Separator();
    const float buttonWidth = 120.f * dpi;
    ImGui::BeginDisabled(m_deletePlan.blocked);
    if (ImGui::Button("Delete", {buttonWidth, 0.f})) {
        m_watcher->RequestDelete(m_deletePlan.paths);
        m_model.ClearSelection();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", {buttonWidth, 0.f}) || ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ── Actions ────────────────────────────────────────────────────────────────

void ContentBrowserPanel::Activate(const BrowserItem& item) {
    switch (item.kind) {
        case BrowserItemKind::Folder:
            Navigate(item.path);
            break;
        case BrowserItemKind::Scene:
            // Opening while playing would be thrown away by Stop
            if (Editing() && onOpenScene) onOpenScene(FullPath(item.path));
            break;
        case BrowserItemKind::Material:
            if (onOpenMaterial) onOpenMaterial(item.id); // the Materials panel, with it selected
            break;
        case BrowserItemKind::Mesh:
        case BrowserItemKind::Texture:
            if (onShowInAssets) onShowInAssets(item.id);
            break;
    }
}

void ContentBrowserPanel::NewFolder(const std::string& parent) {
    const std::string path = m_model.UniquePath(parent, "New Folder", "");
    m_watcher->RequestCreateFolder(path);
    m_renameAfterCreate = path;
    if (parent != m_model.CurrentFolder()) {
        Navigate(parent);
    }
}

void ContentBrowserPanel::NewScene(const std::string& folder) {
    const std::string path = m_model.UniquePath(folder, "New Scene", ".noxscene");
    m_watcher->RequestCreateScene(path);
    m_renameAfterCreate = path;
}

void ContentBrowserPanel::NewMaterial(const std::string& folder) {
    // The UUID is chosen here, not by the watcher: the file can be created and
    // renamed without waiting for a scan to tell us what its ID turned out to be
    const std::string path = m_model.UniquePath(folder, "New Material", NOXMAT_SOURCE_EXTENSION);
    m_watcher->RequestCreateMaterial(path, MaterialSource{}, AssetID::Generate()); // white, no texture
    m_renameAfterCreate = path;
}

void ContentBrowserPanel::Import() {
    const WorkingDirectoryGuard keepWorkingDirectory;

    // Multi-select result: "folder\0file1\0file2\0\0", or a single full path
    std::vector<char> buffer(32 * 1024, '\0');
    OPENFILENAMEA     ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = static_cast<HWND>(m_hwnd);
    ofn.lpstrFilter = "Assets (*.obj;*.png;*.jpg;*.jpeg;*.tga;*.noxmat)\0*.obj;*.png;*.jpg;*.jpeg;*.tga;*.noxmat\0";
    ofn.lpstrFile   = buffer.data();
    ofn.nMaxFile    = static_cast<DWORD>(buffer.size());
    ofn.lpstrTitle  = "Import Assets";
    ofn.Flags       = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&ofn)) return;

    std::vector<std::string> files;
    const std::string        first = buffer.data();
    const char*              next  = buffer.data() + first.size() + 1;
    if (*next == '\0') {
        files.push_back(first);
    } else {
        for (; *next != '\0'; next += std::strlen(next) + 1) files.push_back(first + "\\" + next);
    }
    m_watcher->RequestImport(std::move(files), m_model.CurrentFolder());
}

bool ContentBrowserPanel::ImportDroppedFiles(const std::vector<std::string>& files, const float x, const float y) {
    if (!m_watcher || !m_windowVisible) return false;
    if (x < m_windowMin[0] || y < m_windowMin[1] || x >= m_windowMax[0] || y >= m_windowMax[1]) return false;

    // Only asset sources (AssetTypeFromSourcePath — the same test the
    // watcher's import uses); folders and other types are skipped with one
    // toast instead of one "Import failed" per file
    std::vector<std::string> accepted;
    uint32_t                 skipped = 0;
    for (const std::string& file : files) {
        std::error_code error;
        AssetType       type;
        if (fs::is_regular_file(file, error) && AssetTypeFromSourcePath(file.c_str(), &type)) accepted.push_back(file);
        else ++skipped;
    }

    if (skipped > 0 && onRefused) {
        char message[128];
        std::snprintf(message, sizeof(message), "%u item%s skipped - only meshes, textures and materials can be imported",
                      skipped, skipped == 1 ? "" : "s");
        onRefused("Import skipped", message);
    }
    if (!accepted.empty()) m_watcher->RequestImport(std::move(accepted), m_model.CurrentFolder());
    return true;
}

void ContentBrowserPanel::BeginRename(const std::string& path) {
    const int32_t index = m_model.FindItem(path);
    if (index < 0) return;
    std::snprintf(m_renameBuffer, sizeof(m_renameBuffer), "%s",
                  m_model.Items()[static_cast<size_t>(index)].name.c_str());
    m_renamePath  = path;
    m_renameFocus = true;
}

void ContentBrowserPanel::CommitRename() {
    const std::string path = m_renamePath;
    m_renamePath.clear();

    const int32_t index = m_model.FindItem(path);
    if (index < 0) return;
    const BrowserItem item = m_model.Items()[static_cast<size_t>(index)];

    std::string target, error;
    if (!m_model.RenameTarget(item, m_renameBuffer, &target, &error)) {
        if (onRefused) onRefused("Rename refused", item.fileName + " - " + error);
        return;
    }
    if (target == item.path) return;
    RequestMove(item.path, target);
}

void ContentBrowserPanel::RequestMove(const std::string& from, const std::string& to) {
    std::string sceneRelative, moved;
    if (OpenSceneRelative(&sceneRelative) && RemapMovedPath(sceneRelative, from, to, &moved))
        m_pendingMoves.push_back({from, to});
    m_watcher->RequestMove(from, to);
    m_selectAfterRebuild = to;
}

void ContentBrowserPanel::RevealInExplorer(const std::string& relative, const bool isFolder) const {
    std::error_code error;
    fs::path path = fs::absolute(FullPath(relative), error);
    if (error) return;
    path.make_preferred(); // Explorer needs backslashes

    // A folder opens; a file opens its folder with the file selected
    const std::string arguments = (isFolder ? "\"" : "/select,\"") + path.string() + "\"";
    ShellExecuteA(nullptr, "open", "explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
}

std::string ContentBrowserPanel::FullPath(const std::string& relative) const {
    const std::string& root = m_watcher->SourceRoot();
    return relative.empty() ? root : root + "/" + relative;
}

bool ContentBrowserPanel::OpenSceneRelative(std::string* relative) const {
    return m_document && m_document->HasPath() && m_watcher &&
           RelativeToRoot(m_document->Path(), m_watcher->SourceRoot(), relative);
}