#pragma once

#include "editor_panel.hpp"
#include "log_capture.hpp"

#include <imgui.h>
#include <array>
#include <cstdint>
#include <deque>
#include <vector>

// ── ConsolePanel ───────────────────────────────────────────────────────────
// Shows everything the process prints (via LogCapture), with level filters,
// a text filter, timestamps, auto-scroll, clear and copy-to-clipboard.
//
// Lines are drained from LogCapture in Tick(), which runs every frame even
// while the panel is closed or a hidden tab, so nothing is missed. History
// is capped at kMaxLines.
//
// Per-level state (filter toggle, line count) lives in arrays indexed by
// LogLevel, and each level's label and color come from one table in the .cpp,
// so adding a level means one enum value and one table row.

class ConsolePanel : public EditorPanel {
public:
    ConsolePanel() : EditorPanel("Console") {}

    void SetLogCapture(LogCapture* capture) { m_capture = capture; }

    void Tick() override { DrainNewLines(); }
    void Draw() override;
    void Clear();

private:
    void DrainNewLines();
    void DrawToolbar();
    void DrawLines();
    [[nodiscard]] bool PassesFilters(const LogLine& line) const;

    static constexpr size_t kMaxLines   = 10000;
    static constexpr size_t kLevelCount = static_cast<size_t>(LogLevel::Count);

    LogCapture*          m_capture = nullptr;
    std::deque<LogLine>  m_lines;
    std::vector<LogLine> m_incoming; // drain scratch, reused every frame
    std::vector<int>     m_visible;  // indices into m_lines that pass the filters

    ImGuiTextFilter m_filter;

    // Every level starts visible
    std::array<bool, kLevelCount> m_showLevel = [] {
        std::array<bool, kLevelCount> show{};
        show.fill(true);
        return show;
    }();
    std::array<uint32_t, kLevelCount> m_levelCount{};

    bool m_showTimestamps = true;
    bool m_autoScroll     = true;
    bool m_scrollToBottom = false; // one-shot, e.g. after Clear
};