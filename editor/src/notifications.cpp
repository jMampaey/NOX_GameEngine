#include "notifications.hpp"
#include "editor_theme.hpp"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <imgui.h>

namespace {

// Sizes at 100% scaling; multiplied by the editor's DPI scale in Draw()
constexpr size_t kMaxToasts   = 5;
constexpr float  kWidth       = 440.0f;
constexpr float  kMargin      = 24.0f;  // distance from the window corner
constexpr float  kSpacing     = 12.0f;  // gap between stacked toasts
constexpr float  kStripeWidth = 6.0f;
constexpr float  kRounding    = 4.0f;
constexpr float  kFadeIn      = 0.15f;
constexpr float  kFadeOut     = 0.40f;

ImVec4 TypeColor(const ToastType type) {
    switch (type) {
        case ToastType::Success: return ImVec4(0.31f, 0.75f, 0.43f, 1.0f); // green
        case ToastType::Warning: return ImVec4(0.94f, 0.71f, 0.24f, 1.0f); // amber
        case ToastType::Error:   return ImVec4(0.92f, 0.33f, 0.33f, 1.0f); // red
        case ToastType::Info:
        default:                 return ImVec4(0.34f, 0.61f, 1.00f, 1.0f); // theme accent
    }
}

} // namespace

float Notifications::Lifetime(const ToastType type) {
    // Errors and warnings stay longer: the user has to actually read those
    switch (type) {
        case ToastType::Error:   return 8.0f;
        case ToastType::Warning: return 6.0f;
        default:                 return 3.5f;
    }
}

void Notifications::Push(const ToastType type, std::string title, std::string message) {
    // Merge with the newest toast if it's the same notification
    if (!m_toasts.empty()) {
        Toast& last = m_toasts.back();
        if (last.type == type && last.title == title && last.message == message) {
            ++last.count;
            last.age = std::min(last.age, kFadeIn); // restart the timer, no second fade-in
            return;
        }
    }

    Toast toast;
    toast.id      = m_nextId++;
    toast.type    = type;
    toast.title   = std::move(title);
    toast.message = std::move(message);
    m_toasts.push_back(std::move(toast));

    while (m_toasts.size() > kMaxToasts) m_toasts.pop_front();
}

void Notifications::Draw() {
    if (m_toasts.empty()) return;

    const float          dt       = ImGui::GetIO().DeltaTime;
    const float          scale    = nox::editor::GetDpiScale();
    ImFont*              titleFont = nox::editor::GetTitleFont();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();

    const float width    = kWidth * scale;
    const float margin   = kMargin * scale;
    const float spacing  = kSpacing * scale;
    const float stripe   = kStripeWidth * scale;
    const float rounding = kRounding * scale;

    const ImVec2 corner(viewport->WorkPos.x + viewport->WorkSize.x - margin,
                        viewport->WorkPos.y + viewport->WorkSize.y - margin);

    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove;

    float y = corner.y;

    // Newest at the bottom, older ones stack upwards
    for (auto it = m_toasts.rbegin(); it != m_toasts.rend(); ++it) {
        Toast&      toast    = *it;
        const float lifetime = Lifetime(toast.type);

        // Fade in, hold, fade out
        float alpha = 1.0f;
        if (toast.age < kFadeIn) alpha = toast.age / kFadeIn;
        else if (toast.age > lifetime - kFadeOut) alpha = (lifetime - toast.age) / kFadeOut;
        alpha = std::clamp(alpha, 0.0f, 1.0f);

        char windowName[32];
        std::snprintf(windowName, sizeof(windowName), "##toast%u", toast.id);

        ImGui::SetNextWindowPos(ImVec2(corner.x, y), ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, FLT_MAX));

        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * scale + stripe, 18.0f * scale));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, rounding);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));

        bool hovered = false;
        if (ImGui::Begin(windowName, nullptr, flags)) {
            const ImVec4 color = TypeColor(toast.type);

            // Title: bold 20px font in the type colour, with a merge counter if needed
            if (titleFont) ImGui::PushFont(titleFont);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            if (toast.count > 1) ImGui::Text("%s  x%d", toast.title.c_str(), toast.count);
            else                 ImGui::TextUnformatted(toast.title.c_str());
            ImGui::PopStyleColor();
            if (titleFont) ImGui::PopFont();

            if (!toast.message.empty()) {
                ImGui::Dummy(ImVec2(0.0f, 4.0f * scale)); // gap between title and message
                ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.82f, 0.82f, 0.86f, 1.0f)); // readable, not disabled-grey
                ImGui::TextUnformatted(toast.message.c_str());
                ImGui::PopStyleColor();
                ImGui::PopTextWrapPos();
            }

            // Coloured stripe on the left edge
            const ImVec2 pos  = ImGui::GetWindowPos();
            const ImVec2 size = ImGui::GetWindowSize();
            ImGui::GetWindowDrawList()->AddRectFilled(
                pos, ImVec2(pos.x + stripe, pos.y + size.y),
                ImGui::GetColorU32(color), rounding, ImDrawFlags_RoundCornersLeft);

            // Click to dismiss
            hovered = ImGui::IsWindowHovered();
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                toast.age = std::max(toast.age, lifetime - kFadeOut);

            y -= size.y + spacing;
        }
        ImGui::End();

        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);

        // Hover pauses the timer (but never during the fade-out after a click)
        if (!hovered || toast.age > lifetime - kFadeOut) toast.age += dt;
    }

    // Drop expired toasts
    std::erase_if(m_toasts, [](const Toast& t) { return t.age >= Lifetime(t.type); });
}