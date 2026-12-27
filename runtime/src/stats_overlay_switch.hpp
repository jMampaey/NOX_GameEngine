#pragma once

#include "i_game_plugin.hpp"
#include "stats_overlay.hpp"

// ── StatsOverlaySwitch ─────────────────────────────────────────────────────
//
// Whether the stats overlay is on: one value for --stats, F3 and plugins, so
// they can't disagree. It also keeps the newest frame's numbers for plugins,
// whether or not the overlay is on. Nothing is saved. Main thread only.

class StatsOverlaySwitch final : public IStatsOverlayControls {
public:
    explicit StatsOverlaySwitch(StatsOverlay& overlay) : m_overlay(overlay) {}

    // Turning it on starts the averages fresh, not from before it was hidden.
    // Setting the value it already has changes nothing.
    void SetVisible(const bool visible) override {
        if (visible && !m_visible) m_overlay.Reset();
        m_visible = visible;
    }
    [[nodiscard]] bool IsVisible() const override { return m_visible; }

    // Once per frame with whether the key is down: switches on the press, not
    // again while it is held
    void UpdateKey(const bool down) {
        if (down && !m_keyWasDown) SetVisible(!m_visible);
        m_keyWasDown = down;
    }

    // Once per measured frame, whether or not the overlay is on
    void SetLastFrame(const FrameStats& frame) {
        ++m_lastFrame.frame;
        m_lastFrame.frameMs   = frame.cpuMs;
        m_lastFrame.gpuMs     = frame.gpuMs;
        m_lastFrame.physicsMs = frame.physicsMs;
        m_lastFrame.drawCalls = frame.drawCalls;
    }
    [[nodiscard]] GameFrameStats LastFrame() const override { return m_lastFrame; }

private:
    StatsOverlay&  m_overlay;
    GameFrameStats m_lastFrame;
    bool           m_visible    = false;
    bool           m_keyWasDown = false;
};