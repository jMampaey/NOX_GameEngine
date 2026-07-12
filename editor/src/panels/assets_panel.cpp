#include "assets_panel.hpp"

#include <imgui.h>
#include <cstdio>
#include <cstring>

void AssetsPanel::SetAssetDir(const char* dir) {
    strncpy_s(m_assetDir, sizeof(m_assetDir), dir, sizeof(m_assetDir) - 1);
}

void AssetsPanel::Draw() {
    if (!ImGui::Begin("Assets")) {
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

    char searchPath[MAX_PATH];
    snprintf(searchPath, sizeof(searchPath), "%s\\*.noxmesh", m_assetDir);

    WIN32_FIND_DATAA findData = {};
    const HANDLE hFind = FindFirstFileA(searchPath, &findData);

    if (hFind == INVALID_HANDLE_VALUE) {
        ImGui::TextDisabled("No cooked assets found.");
        ImGui::End();
        return;
    }

    ImGui::BeginTable("assets_table", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV);
    ImGui::TableSetupColumn("File", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Last Cooked", ImGuiTableColumnFlags_WidthFixed, 160.f);
    ImGui::TableHeadersRow();

    do {
        if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;

        ImGui::TableNextRow();

        // File name
        ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(findData.cFileName);

        // Last write time — convert FILETIME to local SYSTEMTIME for display
        ImGui::TableSetColumnIndex(1);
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
    ImGui::EndTable();

    ImGui::End();
}
