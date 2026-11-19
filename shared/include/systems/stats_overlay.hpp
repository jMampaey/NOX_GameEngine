#pragma once

#include "culling_stats.hpp"

#include <cstdint>
#include <deque>

/// @file
/// The numbers of nox_game.exe's stats overlay (--stats, F3), without a GPU.

/// What one frame measured, for StatsOverlay::Push.
struct FrameStats {
    float        cpuMs        = 0.f; ///< The frame's wall-clock time, start to start.
    float        gpuMs        = 0.f; ///< GPU time (IRenderer::GetLastGPUFrameTimeMs); 0 if unknown.
    float        physicsMs    = 0.f; ///< CPU time in physics steps (PlaySession::LastPhysicsMs).
    uint32_t     physicsSteps = 0;   ///< Physics steps run (PlaySession::LastPhysicsSteps).
    uint32_t     drawCalls    = 0;   ///< IRenderer::GetDrawCallCount.
    CullingStats culling;            ///< IRenderer::GetCullingStats.
    uint32_t     entities     = 0;   ///< Entities in the scene.
    uint32_t     bodies       = 0;   ///< Physics bodies in the session (PlaySession::BodyCount).
};

/// Turns per-frame measurements into a few lines that are readable on screen
/// and in a screenshot.
///
/// - Times are averaged over the last #kWindowSeconds of frames; "worst" is
///   the slowest frame in that window, so a stutter shows.
/// - The text only changes every #kRefreshSeconds, so the digits can be read.
/// - Counts (draw calls, meshes, entities, bodies) are the newest frame's.
///
/// The window and the refresh run on the pushed cpuMs, not a clock, so it
/// behaves the same in tests. The first push shows at once. Part of
/// engine.systems.objects; nox_game.exe draws the lines with
/// IRenderer::DrawScreenText.
class StatsOverlay {
public:
    static constexpr float    kWindowSeconds  = 0.5f;  ///< Averaging window.
    static constexpr float    kRefreshSeconds = 0.25f; ///< How often the text changes.
    static constexpr uint32_t kLineCount      = 5;     ///< Lines of text.
    static constexpr uint32_t kLineSize       = 64;    ///< Characters per line, with the NUL (debug text's limit).

    /// What the text shows, as numbers.
    struct Summary {
        float    fps            = 0.f; ///< Frames per second over the window.
        float    cpuMs          = 0.f; ///< Average frame time.
        float    cpuWorstMs     = 0.f; ///< Slowest frame in the window.
        float    gpuMs          = 0.f; ///< Average GPU time; 0 when not measured.
        float    gpuWorstMs     = 0.f; ///< Slowest GPU frame in the window.
        float    physicsMs      = 0.f; ///< Average physics time per frame.
        float    physicsWorstMs = 0.f; ///< Slowest physics frame in the window.
        float    stepsPerFrame  = 0.f; ///< Average fixed steps per frame.
        uint32_t frames         = 0;   ///< Frames in the window.
        FrameStats newest;             ///< Counts are read from here.
    };

    /// Adds a frame. Updates the text when #kRefreshSeconds have passed since
    /// the last update (or on the first frame).
    /// @param frame This frame's numbers.
    void Push(const FrameStats& frame);

    /// Forgets every frame (e.g. after the overlay was off for a while).
    void Reset();

    /// @return The numbers the text currently shows.
    [[nodiscard]] const Summary& Shown() const { return m_shown; }

    /// @param index 0 .. kLineCount - 1. @return The line; empty before the first Push.
    [[nodiscard]] const char* Line(uint32_t index) const;

private:
    void Refresh();

    std::deque<FrameStats> m_window;
    float                  m_windowMs    = 0.f; // sum of the window's cpuMs
    float                  m_sinceUpdate = 0.f; // ms since the text changed
    bool                   m_hasText     = false;
    Summary                m_shown;
    char                   m_lines[kLineCount][kLineSize] = {};
};