#include "assets_panel.hpp"

#include <imgui.h>
#include <cstdio>
#include <cstring>

void AssetsPanel::SetAssetDir(const char* dir) {
    strncpy_s(m_assetDir, sizeof(m_assetDir), dir, sizeof(m_assetDir) - 1);
}

void AssetsPanel::Draw() {
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    // ── Toolbar ────────────────────────────────────────────────────────────
    if (m_watcher) {
        if (ImGui::Button("Recook All")) { m_watcher->RecookAll(); }
        ImGui::SameLine();
        ImGui::TextDisabled("(auto-cooks on change)");
    }

    ImGui::Separator();

    // ── Asset list ─────────────────────────────────────────────────────────
    if (m_assetDir[0] == '\0') {
        ImGui::TextDisabled("No asset directory set.");
        ImGui::End();
        return;
    }

    ImGui::BeginTable("assets_table", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV);
    ImGui::TableSetupColumn("File",       ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Type",       ImGuiTableColumnFlags_WidthFixed, 60.f);
    ImGui::TableSetupColumn("Last Cooked",ImGuiTableColumnFlags_WidthFixed, 160.f);
    ImGui::TableHeadersRow();

    // Show both cooked mesh and texture assets
    const char* patterns[] = { "*.noxmesh", "*.noxtex" };
    const char* typeLabels[] = { "Mesh", "Texture" };

    bool anyFound = false;

    for (int p = 0; p < 2; ++p) {
        char searchPath[MAX_PATH];
        snprintf(searchPath, sizeof(searchPath), "%s\\%s", m_assetDir, patterns[p]);

        WIN32_FIND_DATAA findData = {};
        const HANDLE hFind = FindFirstFileA(searchPath, &findData);
        if (hFind == INVALID_HANDLE_VALUE) continue;

        do {
            if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;

            anyFound = true;
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(findData.cFileName);

            ImGui::TableSetColumnIndex(1);
            ImGui::TextDisabled("%s", typeLabels[p]);

            ImGui::TableSetColumnIndex(2);
            SYSTEMTIME st = {};
            FILETIME localFt = {};
            FileTimeToLocalFileTime(&findData.ftLastWriteTime, &localFt);
            FileTimeToSystemTime(&localFt, &st);

            char timeBuf[32];
            snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
            ImGui::TextUnformatted(timeBuf);
        }
        while (FindNextFileA(hFind, &findData));

        FindClose(hFind);
    }

    ImGui::EndTable();

    if (!anyFound)
        ImGui::TextDisabled("No cooked assets found.");

    ImGui::End();
}