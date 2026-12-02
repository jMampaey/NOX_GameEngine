#pragma once

#include "asset_scanner.hpp" // IsSafeRelativePath
#include "asset_watcher.hpp"
#include "editor_theme.hpp"

#include <imgui.h>

#include <cstdio>
#include <string>
#include <vector>

// ── Extract Materials dialog (glTF import, E4) ─────────────────────────────
//
// The modal both the Content Browser (a model's context menu, a material
// tile's) and the Materials panel (an embedded material's Extract button)
// open: which materials, from which model, into which folder. The folder
// starts as the model's own; "" is the source root. Extract queues
// AssetWatcher::RequestExtractMaterials — the watcher writes the files and
// the remap, and reports failures as EVENT_ASSET_FILE_OP toasts.
//
// Usage: Open(...) from anywhere in the frame, Draw(watcher) once per frame
// at window level (outside tables and child windows, like the other popups).

class ExtractMaterialsPopup {
public:
    // model: the model's source path; keys / names: its materials to extract
    // (parallel; names are what the dialog lists)
    void Open(const std::string& model, std::vector<std::string> keys, std::vector<std::string> names) {
        if (keys.empty()) return;
        m_model = model;
        m_keys  = std::move(keys);
        m_names = std::move(names);
        m_error.clear();
        const size_t slash = model.rfind('/');
        std::snprintf(m_folder, sizeof(m_folder), "%s",
                      slash == std::string::npos ? "" : model.substr(0, slash).c_str());
        m_openNext = true;
    }

    void Draw(AssetWatcher* watcher) {
        constexpr const char* kPopup = "Extract Materials###extract_materials";
        if (m_openNext) {
            ImGui::OpenPopup(kPopup);
            m_openNext = false;
        }
        ImGui::SetNextWindowSize({460.f * nox::editor::GetDpiScale(), 0.f}, ImGuiCond_Appearing);
        if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoResize)) return;

        const size_t      slash = m_model.rfind('/');
        const std::string file  = slash == std::string::npos ? m_model : m_model.substr(slash + 1);
        ImGui::PushTextWrapPos(0.f);
        ImGui::Text("Write %zu material%s from %s as .noxmat files you can edit.", m_keys.size(),
                    m_keys.size() == 1 ? "" : "s", file.c_str());
        ImGui::TextDisabled("The model then uses them; re-importing it never changes them. "
                            "Its textures stay in the model.");
        ImGui::PopTextWrapPos();
        ImGui::Separator();
        for (const std::string& name : m_names) ImGui::BulletText("%s", name.c_str());
        ImGui::Separator();

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ImGui::InputText("Folder", m_folder, sizeof(m_folder), ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Relative to the asset folder; empty = the asset folder itself");
        if (!m_error.empty()) ImGui::TextColored({1.00f, 0.40f, 0.40f, 1.f}, "%s", m_error.c_str());

        const float buttonWidth = 120.f * nox::editor::GetDpiScale();
        if (ImGui::Button("Extract", {buttonWidth, 0.f}) || enter) {
            std::string folder = m_folder;
            for (char& c : folder)
                if (c == '\\') c = '/';
            while (!folder.empty() && folder.back() == '/') folder.pop_back();
            if (!folder.empty() && !IsSafeRelativePath(folder)) {
                m_error = "Not a valid folder (no \"..\", drive letters or < > : \" | ? *).";
            } else {
                if (watcher) watcher->RequestExtractMaterials(m_model, folder, m_keys);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", {buttonWidth, 0.f}) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

private:
    std::string              m_model;
    std::vector<std::string> m_keys;
    std::vector<std::string> m_names;
    std::string              m_error;
    char                     m_folder[256] = {};
    bool                     m_openNext    = false;
};