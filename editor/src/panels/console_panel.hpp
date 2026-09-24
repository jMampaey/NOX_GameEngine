#pragma once

#include "i_panel.hpp"
#include "log_capture.hpp"

#include <imgui.h>
#include <deque>
#include <vector>

// ── ConsolePanel ───────────────────────────────────────────────────────────
// Shows everything the process prints (via LogCapture), with level filters,
// a text filter, timestamps, auto-scroll, clear and copy-to-clipboard.
//
// Lines are drained from LogCapture every frame, even while the window is
// hidden or collapsed, so nothing is missed. History is capped at kMaxLines.

class ConsolePanel : public IPanel {
public:
    void SetLogCapture(LogCapture* capture) { m_capture = capture; }

    void Draw() override;
    void Clear();

private:
    void DrainNewLines();
    void DrawToolbar();
    void DrawLines();
    [[nodiscard]] bool PassesFilters(const LogLine& line) const;

    static constexpr size_t kMaxLines = 10000;

    LogCapture*          m_capture = nullptr;
    std::deque<LogLine>  m_lines;
    std::vector<LogLine> m_incoming; // drain scratch, reused every frame
    std::vector<int>     m_visible;  // indices into m_lines that pass the filters

    ImGuiTextFilter m_filter;

    bool m_showInfo       = true;
    bool m_showWarnings   = true;
    bool m_showErrors     = true;
    bool m_showTimestamps = true;
    bool m_autoScroll     = true;
    bool m_scrollToBottom = false; // one-shot, e.g. after Clear

    uint32_t m_infoCount    = 0;
    uint32_t m_warningCount = 0;
    uint32_t m_errorCount   = 0;
};