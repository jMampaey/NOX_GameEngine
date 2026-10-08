#include "settings_window.hpp"
#include "reflected_field_ui.hpp"
#include "editor_theme.hpp"
#include "user_settings.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstring>

namespace {
    const ImVec4 kError = {1.00f, 0.40f, 0.40f, 1.f};

    std::string Leaf(const std::string& category) {
        const size_t slash = category.rfind('/');
        return slash == std::string::npos ? category : category.substr(slash + 1);
    }

    // "settings.Editor.Camera" → "Camera"
    std::string TypeTitle(const char* name) {
        const char* dot = std::strrchr(name, '.');
        return dot ? dot + 1 : name;
    }
}

bool SettingsWindow::IsVisible(const SettingsEntry& entry) const { return UserSettings::ShowsInWindow(entry, m_scope); }

std::vector<std::string> SettingsWindow::Categories() const {
    return m_settings ? UserSettings::WindowCategories(*m_settings, m_scope) : std::vector<std::string>();
}

const SettingsWindow::CustomDrawer* SettingsWindow::FindCustomDrawer(const char* typeName) const {
    for (const auto& [name, drawer] : m_customDrawers)
        if (name == typeName) return &drawer;
    return nullptr;
}

void SettingsWindow::Draw() {
    const float dpi = nox::editor::GetDpiScale();
    ImGui::SetNextWindowSize({720.f * dpi, 460.f * dpi}, ImGuiCond_FirstUseEver);
    if (m_focusNext) {
        ImGui::SetNextWindowFocus(); // also brings a docked tab to the front
        m_focusNext = false;
    }

    const bool dirty = isDirty && isDirty();
    // '*' in the title, with a fixed ID so the window keeps its place and size
    const std::string title = std::string(GetName()) + (dirty ? " *" : "") + "###" + GetName();
    if (!ImGui::Begin(title.c_str(), OpenFlag())) {
        ImGui::End();
        return;
    }
    if (!m_settings) {
        ImGui::TextDisabled("No settings.");
        ImGui::End();
        return;
    }

    const std::vector<std::string> categories = Categories();
    if (m_selected.empty() && !categories.empty()) m_selected = categories.front();

    const bool  hasFooter = onSave || !footerActions.empty();
    const float footer    = hasFooter ? ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y : 0.f;

    ImGui::BeginChild("tree", {200.f * dpi, -footer}, ImGuiChildFlags_Borders);
    DrawTree(categories);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("fields", {0.f, -footer});
    DrawCategory(m_selected);
    ImGui::EndChild();

    if (hasFooter) ImGui::Separator();
    if (onSave) {
        ImGui::BeginDisabled(!dirty);
        if (ImGui::Button("Save")) onSave();
        ImGui::SameLine();
        if (ImGui::Button("Revert") && onRevert) onRevert();
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled(dirty ? "Unsaved changes (Ctrl+S saves)" : "Saved");
        if (dirty && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl &&
            ImGui::IsKeyPressed(ImGuiKey_S, false))
            onSave();
    }
    DrawFooterActions();
    ImGui::End();
}

void SettingsWindow::DrawFooterActions() {
    for (size_t i = 0; i < footerActions.size(); ++i) {
        const FooterAction& action = footerActions[i];
        if (i > 0 || onSave) ImGui::SameLine();
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Button(action.label)) {
            if (action.confirmation) {
                m_confirming = static_cast<int>(i);
                ImGui::OpenPopup("Confirm");
            } else if (action.run) {
                action.run();
            }
        }
        if (action.tooltip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", action.tooltip);

        if (m_confirming == static_cast<int>(i) &&
            ImGui::BeginPopupModal("Confirm", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(action.confirmation);
            ImGui::Spacing();
            if (ImGui::Button(action.label)) {
                if (action.run) action.run();
                m_confirming = -1;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                m_confirming = -1;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
}

void SettingsWindow::DrawTree(const std::vector<std::string>& categories) {
    // categories is sorted with parents first: walk it keeping the open path
    std::vector<std::string> open;
    for (const std::string& category : categories) {
        while (!open.empty() && category.rfind(open.back() + "/", 0) != 0) {
            ImGui::TreePop();
            open.pop_back();
        }
        const std::string parent = open.empty() ? std::string() : open.back();
        // Only a direct child of the open node is drawn; deeper ones under a closed node are skipped
        const std::string rest = parent.empty() ? category : category.substr(parent.size() + 1);
        if (rest.find('/') != std::string::npos) continue;

        const bool hasChildren = std::any_of(categories.begin(), categories.end(), [&](const std::string& c) {
            return c.rfind(category + "/", 0) == 0;
        });
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen |
                                   ImGuiTreeNodeFlags_SpanAvailWidth;
        if (!hasChildren) flags |= ImGuiTreeNodeFlags_Leaf;
        if (category == m_selected) flags |= ImGuiTreeNodeFlags_Selected;

        const bool nodeOpen = ImGui::TreeNodeEx(category.c_str(), flags, "%s", Leaf(category).c_str());
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) m_selected = category;
        if (nodeOpen) open.push_back(category);
    }
    while (!open.empty()) {
        ImGui::TreePop();
        open.pop_back();
    }
}

void SettingsWindow::DrawCategory(const std::string& category) {
    bool any = false;
    for (uint32_t i = 0; i < m_settings->Count(); ++i) {
        const SettingsEntry& entry = m_settings->At(i);
        if (!IsVisible(entry) || category != entry.category) continue;
        any = true;
        const ComponentInfo& info = *entry.info;
        ImGui::PushID(info.name);

        ImGui::SeparatorText(TypeTitle(info.name).c_str());

        // Edit a copy; only a value Validate accepts reaches the live settings
        m_scratch.assign(static_cast<const unsigned char*>(entry.value),
                         static_cast<const unsigned char*>(entry.value) + info.size);
        bool changed = false;
        if (const CustomDrawer* drawer = FindCustomDrawer(info.name)) {
            // A hand-written page (Phase 28: the bindings editor)
            changed = (*drawer)(m_scratch.data());
        } else {
            const ReflectedFieldUI::FieldContext context; // settings have no asset fields yet
            for (uint32_t f = 0; f < info.fieldCount; ++f) {
                const FieldInfo& field = info.fields[f];
                if ((field.flags & FieldFlags::Hidden) || !IsFieldActive(field, m_scratch.data())) continue;
                ImGui::PushID(static_cast<int>(f));
                changed |= ReflectedFieldUI::DrawField(field, FieldPtr(field, m_scratch.data()), context);
                ImGui::PopID();
            }
        }

        if (changed) {
            if (ValidationError error; ValidateComponent(info, m_scratch.data(), error)) {
                std::memcpy(entry.value, m_scratch.data(), info.size);
                if (m_rejectedType == info.name) m_rejectedType.clear();
            } else {
                m_rejectedType    = info.name;
                m_rejectedMessage = error.message;
            }
        }
        if (m_rejectedType == info.name) ImGui::TextColored(kError, "Not applied: %s", m_rejectedMessage.c_str());

        if (ImGui::SmallButton("Reset to defaults")) {
            info.construct(entry.value);
            if (m_rejectedType == info.name) m_rejectedType.clear();
        }
        ImGui::PopID();
    }
    if (!any) ImGui::TextDisabled("Pick a category on the left.");
}