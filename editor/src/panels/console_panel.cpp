#include "console_panel.hpp"

#include <cstdio>
#include <iterator>
#include <string>

namespace {
    const ImVec4 kDebugColor   = {0.55f, 0.75f, 1.00f, 1.f}; // light blue
    const ImVec4 kWarningColor = {1.00f, 0.80f, 0.30f, 1.f};
    const ImVec4 kErrorColor   = {1.00f, 0.40f, 0.40f, 1.f};

    // How each level appears in the toolbar and the line list. Indexed by
    // LogLevel, so the rows must stay in enum order.
    struct LevelStyle {
        const char* label;   // toolbar checkbox text
        const char* id;      // stable ImGui id, so the changing count doesn't reset state
        ImVec4      color;
        bool        colored; // false = default text color
    };

    constexpr size_t kLevelCount = static_cast<size_t>(LogLevel::Count);

    const LevelStyle kLevelStyles[] = {
        {"Debug",    "debug",    kDebugColor,   true},
        {"Info",     "info",     {},            false},
        {"Warnings", "warnings", kWarningColor, true},
        {"Errors",   "errors",   kErrorColor,   true},
    };
    static_assert(std::size(kLevelStyles) == kLevelCount, "kLevelStyles needs one row per LogLevel");

    size_t LevelIndex(const LogLevel level) { return static_cast<size_t>(level); }

    // Fixed-width local time "HH:MM:SS.mmm" — zero-padded so every line lines up
    void FormatTimestamp(const LogTime& time, char* out, const size_t size) {
        snprintf(out, size, "[%02u:%02u:%02u.%03u]", static_cast<unsigned>(time.hour),
                 static_cast<unsigned>(time.minute), static_cast<unsigned>(time.second),
                 static_cast<unsigned>(time.millisecond));
    }
}

// ── Frame ──────────────────────────────────────────────────────────────────

void ConsolePanel::Draw() {
    // Drain before Begin so lines are collected even when the window is hidden
    DrainNewLines();

    if (!ImGui::Begin("Console")) {
        ImGui::End();
        return;
    }

    if (!m_capture || !m_capture->IsRunning())
        ImGui::TextColored(kWarningColor, "Log capture is not running - output only appears in the system console.");

    DrawToolbar();
    ImGui::Separator();
    DrawLines();

    ImGui::End();
}

void ConsolePanel::Clear() {
    m_lines.clear();
    m_visible.clear();
    m_levelCount.fill(0);
    m_scrollToBottom = true;
}

void ConsolePanel::DrainNewLines() {
    if (!m_capture) return;

    m_incoming.clear();
    m_capture->Drain(m_incoming);

    for (LogLine& line : m_incoming) {
        ++m_levelCount[LevelIndex(line.level)];
        m_lines.push_back(std::move(line));
    }

    // Keep history bounded; keep the counters in sync with what remains
    while (m_lines.size() > kMaxLines) {
        --m_levelCount[LevelIndex(m_lines.front().level)];
        m_lines.pop_front();
    }
}

// ── Toolbar ────────────────────────────────────────────────────────────────

void ConsolePanel::DrawToolbar() {
    if (ImGui::Button("Clear")) Clear();
    ImGui::SameLine();

    // Copies what is currently visible (after filters), timestamps included if shown
    if (ImGui::Button("Copy")) {
        std::string text;
        for (const int index : m_visible) {
            const LogLine& line = m_lines[static_cast<size_t>(index)];
            if (m_showTimestamps) {
                char stamp[32];
                FormatTimestamp(line.time, stamp, sizeof(stamp));
                text += stamp;
                text += ' ';
            }
            text += line.text;
            text += '\n';
        }
        ImGui::SetClipboardText(text.c_str());
    }

    ImGui::SameLine();
    ImGui::TextDisabled("|");

    // One checkbox per level, in its own color, with a live line count
    for (size_t i = 0; i < kLevelCount; ++i) {
        const LevelStyle& style = kLevelStyles[i];

        ImGui::SameLine();
        if (style.colored) ImGui::PushStyleColor(ImGuiCol_Text, style.color);

        char label[48];
        snprintf(label, sizeof(label), "%s (%u)###%s", style.label, m_levelCount[i], style.id);
        ImGui::Checkbox(label, &m_showLevel[i]);

        if (style.colored) ImGui::PopStyleColor();
    }

    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    ImGui::Checkbox("Timestamps", &m_showTimestamps);
    ImGui::SameLine();
    ImGui::Checkbox("Auto-scroll", &m_autoScroll);

    m_filter.Draw("Filter (inc,-exc)", 220.f);
}

// ── Log lines ──────────────────────────────────────────────────────────────

bool ConsolePanel::PassesFilters(const LogLine& line) const {
    if (!m_showLevel[LevelIndex(line.level)]) return false;
    return m_filter.PassFilter(line.text.c_str());
}

void ConsolePanel::DrawLines() {
    // Rebuild the visible index list every frame — cheap at 10k lines and keeps
    // filters, clearing and history trimming trivially consistent
    m_visible.clear();
    for (size_t i = 0; i < m_lines.size(); ++i)
        if (PassesFilters(m_lines[i])) m_visible.push_back(static_cast<int>(i));

    if (!ImGui::BeginChild("##console_lines", ImVec2(0.f, 0.f), ImGuiChildFlags_None,
                           ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGui::EndChild();
        return;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.f, 1.f)); // tight rows

    // Only the rows on screen are submitted, so long histories stay fast
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(m_visible.size()));
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const LogLine& line = m_lines[static_cast<size_t>(m_visible[static_cast<size_t>(row)])];

            if (m_showTimestamps) {
                char stamp[32];
                FormatTimestamp(line.time, stamp, sizeof(stamp));
                ImGui::TextDisabled("%s", stamp);
                ImGui::SameLine();
            }

            const LevelStyle& style = kLevelStyles[LevelIndex(line.level)];
            if (style.colored) ImGui::PushStyleColor(ImGuiCol_Text, style.color);
            ImGui::TextUnformatted(line.text.c_str(), line.text.c_str() + line.text.size());
            if (style.colored) ImGui::PopStyleColor();
        }
    }
    clipper.End();

    ImGui::PopStyleVar();

    // Follow new output only while already at the bottom, so scrolling up to
    // read older lines isn't interrupted
    if (m_scrollToBottom || (m_autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()))
        ImGui::SetScrollHereY(1.f);
    m_scrollToBottom = false;

    ImGui::EndChild();
}