#include "assets_panel.hpp"
#include "model_meta.hpp" // SourceFileOf, SplitSubAssetPath

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <shellapi.h>

namespace fs = std::filesystem;

namespace {
    constexpr const char* kRenamePopup = "Rename Asset";
    constexpr const char* kMovePopup   = "Move Asset to Folder";
    constexpr const char* kCleanPopup  = "Clean Orphaned Files";

    const ImVec4 kWarningColor = {1.00f, 0.80f, 0.30f, 1.f};
    const ImVec4 kErrorColor   = {1.00f, 0.40f, 0.40f, 1.f};

    // "props/crates/crate.obj" → "props/crates"; "" for the root. A
    // sub-asset ("props/crate.glb|mesh:Lid") is in its model's folder.
    std::string FolderOf(const std::string& relative) {
        const std::string file  = SourceFileOf(relative);
        const size_t      slash = file.find_last_of('/');
        return slash == std::string::npos ? std::string() : file.substr(0, slash);
    }

    // "props/crate.obj" → "crate.obj"
    std::string FileNameOf(const std::string& relative) {
        const size_t slash = relative.find_last_of('/');
        return slash == std::string::npos ? relative : relative.substr(slash + 1);
    }

    // "crate.obj" → ".obj"
    std::string ExtensionOf(const std::string& fileName) {
        const size_t dot = fileName.find_last_of('.');
        return dot == std::string::npos ? std::string() : fileName.substr(dot);
    }

    const char* TypeLabel(const AssetType type) {
        switch (type) {
            case AssetType::Mesh:     return "Mesh";
            case AssetType::Texture:  return "Texture";
            case AssetType::Material: return "Material";
            case AssetType::Model:    return "Model";
            case AssetType::Skeleton:      return "Skeleton";
            case AssetType::AnimationClip: return "Animation";
            case AssetType::Environment:   return "Environment";
        }
        return "?";
    }

    bool IsSubAsset(const AssetRecord& record) { return SplitSubAssetPath(record.sourcePath, nullptr, nullptr); }
}

// ── Frame ──────────────────────────────────────────────────────────────────

void AssetsPanel::RevealAsset(const AssetID id) {
    m_revealed         = id;
    m_focusNextDraw    = true;
    m_scrollToRevealed = true;
    m_filter.Clear(); // a filter could hide the row
    SetOpen(true);
}

void AssetsPanel::Draw() {
    if (m_focusNextDraw) {
        ImGui::SetNextWindowFocus(); // also brings a docked tab to the front
        m_focusNextDraw = false;
    }
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    if (!m_database || !m_watcher) {
        ImGui::TextDisabled("Asset pipeline not running.");
        ImGui::End();
        return;
    }

    DrawToolbar();
    DrawWarnings();
    DrawScenes();
    ImGui::Separator();
    DrawAssetTable();

    // Opened here, outside the table's ID scope, so BeginPopupModal finds them
    if (m_openRename) { ImGui::OpenPopup(kRenamePopup); m_openRename = false; }
    if (m_openMove)   { ImGui::OpenPopup(kMovePopup);   m_openMove   = false; }
    if (m_openClean)  { ImGui::OpenPopup(kCleanPopup);  m_openClean  = false; }

    DrawRenamePopup();
    DrawMovePopup();
    DrawCleanPopup();

    ImGui::End();
}

void AssetsPanel::DrawToolbar() {
    if (ImGui::Button("Recook All")) m_watcher->RecookAll();
    ImGui::SameLine();

    if (ImGui::Button("Clean Orphaned Files...")) {
        // A read-only snapshot for the confirmation; the watcher re-checks
        // every file before deleting it
        const AssetScanner scanner(m_watcher->SourceRoot(), m_watcher->CookedDir());
        m_orphans   = FindOrphanedFiles(scanner, m_database->Snapshot());
        m_openClean = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%u assets", m_database->Count());

    m_filter.Draw("Filter", -60.f);
}

void AssetsPanel::DrawWarnings() const {
    const std::vector<std::string> current = m_watcher->CurrentWarnings();

    // Startup notices that aren't current any more (e.g. a duplicate UUID that
    // was already resolved) — still worth seeing once in the panel
    std::vector<const std::string*> startup;
    for (const std::string& warning : m_database->Warnings())
        if (std::find(current.begin(), current.end(), warning) == current.end()) startup.push_back(&warning);

    if (current.empty() && startup.empty()) return;

    char header[64];
    snprintf(header, sizeof(header), "Warnings (%zu)###warnings", current.size() + startup.size());
    ImGui::PushStyleColor(ImGuiCol_Text, kWarningColor);
    const bool open = ImGui::CollapsingHeader(header, ImGuiTreeNodeFlags_DefaultOpen);
    ImGui::PopStyleColor();
    if (!open) return;

    ImGui::PushStyleColor(ImGuiCol_Text, kWarningColor);
    for (const std::string& warning : current) ImGui::TextWrapped("%s", warning.c_str());
    ImGui::PopStyleColor();

    if (!startup.empty()) {
        ImGui::TextDisabled("At startup:");
        for (const std::string* warning : startup) ImGui::TextWrapped("%s", warning->c_str());
    }
}

// ── Scenes ─────────────────────────────────────────────────────────────────

void AssetsPanel::DrawScenes() {
    if (m_sceneDirectory.empty()) return;

    // Re-scan at most once a second — a folder listing every frame is wasted work
    if (const double now = ImGui::GetTime(); m_sceneListTime < 0.0 || now - m_sceneListTime > 1.0) {
        m_sceneListTime = now;
        m_sceneFiles.clear();
        std::error_code error;
        for (auto it = fs::directory_iterator(m_sceneDirectory, error); !error && it != fs::directory_iterator();
             it.increment(error)) {
            if (it->path().extension() == ".noxscene") m_sceneFiles.push_back(it->path().generic_string());
        }
        std::sort(m_sceneFiles.begin(), m_sceneFiles.end());
    }

    char header[64];
    snprintf(header, sizeof(header), "Scenes (%zu)###scenes", m_sceneFiles.size());
    if (!ImGui::CollapsingHeader(header, ImGuiTreeNodeFlags_DefaultOpen)) return;

    if (m_sceneFiles.empty()) ImGui::TextDisabled("No .noxscene files in the scene folder.");

    for (size_t i = 0; i < m_sceneFiles.size(); ++i) {
        const std::string& path = m_sceneFiles[i];
        const std::string  name = fs::path(path).stem().string();

        ImGui::PushID(static_cast<int>(i));
        ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s\nDouble-click to open", path.c_str());
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && onOpenScene) onOpenScene(path);
        }
        ImGui::PopID();
    }
}

// ── Asset list ─────────────────────────────────────────────────────────────

void AssetsPanel::DrawAssetTable() {
    // Folder first, then name — assets in the same folder stay together (a
    // model's sub-assets after it, in its folder)
    std::vector<const AssetRecord*> rows;
    rows.reserve(m_database->Count());
    for (const AssetType type : {AssetType::Mesh, AssetType::Texture})
        m_database->ForEach(type, [&](const AssetRecord& record) {
            if (m_filter.PassFilter(record.sourcePath.c_str())) rows.push_back(&record);
        });
    std::sort(rows.begin(), rows.end(), [](const AssetRecord* a, const AssetRecord* b) {
        const std::string folderA = FolderOf(a->sourcePath), folderB = FolderOf(b->sourcePath);
        if (folderA != folderB) return folderA < folderB;
        return a->sourcePath < b->sourcePath;
    });

    if (rows.empty()) {
        ImGui::TextDisabled(m_database->Count() == 0 ? "No source assets." : "No assets match the filter.");
        return;
    }

    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                      ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("assets_table", 3, flags)) return;

    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name",   ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Type",   ImGuiTableColumnFlags_WidthFixed, 60.f);
    ImGui::TableSetupColumn("Folder", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();

    for (size_t i = 0; i < rows.size(); ++i) {
        const AssetRecord& record = *rows[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        const std::string name = AssetDatabase::DisplayName(record);
        const bool revealed = m_revealed.IsValid() && record.id == m_revealed;
        ImGui::Selectable(name.c_str(), revealed, ImGuiSelectableFlags_SpanAllColumns);
        if (revealed && m_scrollToRevealed) {
            ImGui::SetScrollHereY(0.5f);
            m_scrollToRevealed = false;
        }

        if (ImGui::IsItemHovered()) {
            char uuid[AssetID::kStringSize];
            record.id.ToString(uuid, sizeof(uuid));
            ImGui::SetTooltip("%s\n%s", record.sourcePath.c_str(), uuid);
        }
        if (ImGui::BeginPopupContextItem("asset_context")) {
            DrawContextMenu(record);
            ImGui::EndPopup();
        }

        ImGui::TableSetColumnIndex(1);
        ImGui::TextDisabled("%s", TypeLabel(record.type));

        ImGui::TableSetColumnIndex(2);
        const std::string folder = FolderOf(record.sourcePath);
        ImGui::TextUnformatted(folder.empty() ? "/" : folder.c_str());

        ImGui::PopID();
    }
    ImGui::EndTable();
}

void AssetsPanel::DrawContextMenu(const AssetRecord& record) {
    // A sub-asset belongs to its model file (glTF import, E3): the file is
    // what gets renamed or moved, from the Content Browser
    const bool sub = IsSubAsset(record);
    auto partOf = [&] {
        if (sub && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Part of %s - rename or move the file instead",
                              FileNameOf(SourceFileOf(record.sourcePath)).c_str());
    };

    if (ImGui::MenuItem("Rename...", nullptr, false, !sub)) {
        const std::string fileName = FileNameOf(record.sourcePath);
        const std::string stem     = fileName.substr(0, fileName.size() - ExtensionOf(fileName).size());
        snprintf(m_nameBuffer, sizeof(m_nameBuffer), "%s", stem.c_str());
        m_popupAsset = record.id;
        m_popupError.clear();
        m_openRename = true;
    }
    partOf();
    if (ImGui::MenuItem("Move to Folder...", nullptr, false, !sub)) {
        snprintf(m_folderBuffer, sizeof(m_folderBuffer), "%s", FolderOf(record.sourcePath).c_str());
        m_popupAsset = record.id;
        m_popupError.clear();
        m_openMove = true;
    }
    partOf();
    ImGui::Separator();
    if (ImGui::MenuItem("Copy UUID")) {
        char uuid[AssetID::kStringSize];
        record.id.ToString(uuid, sizeof(uuid));
        ImGui::SetClipboardText(uuid);
    }
    if (ImGui::MenuItem("Reveal Source in Explorer")) RevealInExplorer(record);
}

// ── Rename / Move ──────────────────────────────────────────────────────────

bool AssetsPanel::SubmitMove(const AssetRecord& record, const std::string& newRelative) {
    if (IsSubAsset(record)) { // the menu doesn't offer it; a stale popup might
        m_popupError = "This is part of a model file - rename or move the file instead.";
        return false;
    }
    if (!IsSafeRelativePath(newRelative)) {
        m_popupError = "Not a valid name or folder (no \"..\", drive letters or < > : \" | ? *).";
        return false;
    }
    if (newRelative == record.sourcePath) return true; // nothing to do

    std::error_code error;
    const std::string target = m_watcher->SourceRoot() + "/" + newRelative;
    if (fs::exists(target, error) || fs::exists(target + ".meta", error)) {
        m_popupError = "A file with that name already exists.";
        return false;
    }

    m_watcher->RequestMove(record.sourcePath, newRelative);
    return true;
}

void AssetsPanel::DrawRenamePopup() {
    if (!ImGui::BeginPopupModal(kRenamePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    const AssetRecord* record = m_database->Find(m_popupAsset);
    if (!record) { // removed while the popup was open
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    const std::string fileName  = FileNameOf(record->sourcePath);
    const std::string extension = ExtensionOf(fileName);
    const std::string folder    = FolderOf(record->sourcePath);

    ImGui::Text("Rename '%s'", record->sourcePath.c_str());
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##name", m_nameBuffer, sizeof(m_nameBuffer),
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    ImGui::TextUnformatted(extension.c_str()); // the type can't change

    if (!m_popupError.empty()) ImGui::TextColored(kErrorColor, "%s", m_popupError.c_str());

    if (ImGui::Button("Rename") || enter) {
        const std::string newName = std::string(m_nameBuffer) + extension;
        const std::string newRelative = folder.empty() ? newName : folder + "/" + newName;
        if (std::string(m_nameBuffer).find_first_of("/\\") != std::string::npos)
            m_popupError = "Use Move to Folder to change the folder.";
        else if (SubmitMove(*record, newRelative))
            ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();

    ImGui::EndPopup();
}

void AssetsPanel::DrawMovePopup() {
    if (!ImGui::BeginPopupModal(kMovePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    const AssetRecord* record = m_database->Find(m_popupAsset);
    if (!record) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    ImGui::Text("Move '%s' to folder:", record->sourcePath.c_str());
    ImGui::TextDisabled("Relative to the source root; empty = the root. New folders are created.");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##folder", m_folderBuffer, sizeof(m_folderBuffer),
                                        ImGuiInputTextFlags_EnterReturnsTrue);

    if (!m_popupError.empty()) ImGui::TextColored(kErrorColor, "%s", m_popupError.c_str());

    if (ImGui::Button("Move") || enter) {
        std::string folder = m_folderBuffer;
        std::replace(folder.begin(), folder.end(), '\\', '/');
        while (!folder.empty() && folder.back() == '/') folder.pop_back();

        const std::string fileName    = FileNameOf(record->sourcePath);
        const std::string newRelative = folder.empty() ? fileName : folder + "/" + fileName;
        if (SubmitMove(*record, newRelative)) ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();

    ImGui::EndPopup();
}

// ── Clean up ───────────────────────────────────────────────────────────────

void AssetsPanel::DrawCleanPopup() {
    ImGui::SetNextWindowSize(ImVec2(560.f, 0.f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(kCleanPopup, nullptr)) return;

    if (m_orphans.Empty()) {
        ImGui::TextUnformatted("Nothing to clean up - every cooked file and .meta is in use.");
        if (ImGui::Button("OK") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    ImGui::TextWrapped("These files are not used by any source asset and will be deleted. "
                       "Files that are used again by the time the clean-up runs are kept.");

    ImGui::BeginChild("orphan_list", ImVec2(0.f, 220.f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    if (!m_orphans.cookedFiles.empty()) {
        ImGui::TextDisabled("Cooked files (%zu)", m_orphans.cookedFiles.size());
        for (const std::string& path : m_orphans.cookedFiles) ImGui::TextUnformatted(path.c_str());
    }
    if (!m_orphans.metaFiles.empty()) {
        if (!m_orphans.cookedFiles.empty()) ImGui::Spacing();
        ImGui::TextDisabled(".meta files without a source (%zu)", m_orphans.metaFiles.size());
        for (const std::string& path : m_orphans.metaFiles) ImGui::TextUnformatted(path.c_str());
    }
    ImGui::EndChild();

    char deleteLabel[48];
    snprintf(deleteLabel, sizeof(deleteLabel), "Delete %zu file(s)", m_orphans.Count());
    ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
    const bool confirmed = ImGui::Button(deleteLabel);
    ImGui::PopStyleColor();
    if (confirmed) {
        std::vector<std::string> paths = m_orphans.cookedFiles;
        paths.insert(paths.end(), m_orphans.metaFiles.begin(), m_orphans.metaFiles.end());
        m_watcher->RequestCleanOrphans(std::move(paths));
        m_orphans = {};
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();

    ImGui::EndPopup();
}

// ── Explorer ───────────────────────────────────────────────────────────────

void AssetsPanel::RevealInExplorer(const AssetRecord& record) const {
    std::error_code error;
    // A sub-asset: its model's file
    fs::path path = fs::absolute(m_watcher->SourceRoot() + "/" + SourceFileOf(record.sourcePath), error);
    if (error) return;
    path.make_preferred(); // Explorer needs backslashes

    // "explorer.exe /select,<path>" opens the folder with the file selected
    const std::string arguments = "/select,\"" + path.string() + "\"";
    ShellExecuteA(nullptr, "open", "explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
}