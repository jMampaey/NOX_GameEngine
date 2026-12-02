#include "stats_overlay.hpp"

#include <algorithm>
#include <cstdio>

void StatsOverlay::Push(const FrameStats& frame) {
    m_window.push_back(frame);
    m_windowMs += frame.cpuMs;
    // Keep at least the newest frame, even one longer than the window
    while (m_window.size() > 1 && m_windowMs - m_window.front().cpuMs >= kWindowSeconds * 1000.f) {
        m_windowMs -= m_window.front().cpuMs;
        m_window.pop_front();
    }

    m_sinceUpdate += frame.cpuMs;
    if (!m_hasText || m_sinceUpdate >= kRefreshSeconds * 1000.f) Refresh();
}

void StatsOverlay::Reset() {
    m_window.clear();
    m_windowMs    = 0.f;
    m_sinceUpdate = 0.f;
    m_hasText     = false;
    m_shown       = {};
    for (auto& line : m_lines) line[0] = '\0';
}

const char* StatsOverlay::Line(const uint32_t index) const { return index < kLineCount ? m_lines[index] : ""; }

void StatsOverlay::Refresh() {
    m_sinceUpdate = 0.f;
    m_hasText     = true;

    Summary  s;
    float    gpuSum = 0.f, physicsSum = 0.f;
    uint32_t steps  = 0;
    for (const FrameStats& f : m_window) {
        s.cpuWorstMs     = std::max(s.cpuWorstMs, f.cpuMs);
        s.gpuWorstMs     = std::max(s.gpuWorstMs, f.gpuMs);
        s.physicsWorstMs = std::max(s.physicsWorstMs, f.physicsMs);
        gpuSum += f.gpuMs;
        physicsSum += f.physicsMs;
        steps += f.physicsSteps;
    }
    s.frames = static_cast<uint32_t>(m_window.size());
    if (s.frames > 0) {
        const auto n    = static_cast<float>(s.frames);
        s.cpuMs         = m_windowMs / n;
        s.gpuMs         = gpuSum / n;
        s.physicsMs     = physicsSum / n;
        s.stepsPerFrame = static_cast<float>(steps) / n;
        s.fps           = m_windowMs > 0.f ? n * 1000.f / m_windowMs : 0.f;
        s.newest        = m_window.back();
    }
    m_shown = s;

    // Each line fits debug text's 63 characters with room to spare
    std::snprintf(m_lines[0], kLineSize, "FPS %.0f   CPU %.2f ms (worst %.2f)", s.fps, s.cpuMs, s.cpuWorstMs);
    if (s.gpuMs > 0.f) std::snprintf(m_lines[1], kLineSize, "GPU %.2f ms (worst %.2f)", s.gpuMs, s.gpuWorstMs);
    else std::snprintf(m_lines[1], kLineSize, "GPU -");
    std::snprintf(m_lines[2], kLineSize, "Physics %.2f ms (worst %.2f), %.1f steps/frame", s.physicsMs,
                  s.physicsWorstMs, s.stepsPerFrame);
    std::snprintf(m_lines[3], kLineSize, "Draws %u   Meshes %u / %u (%u culled)", s.newest.drawCalls,
                  s.newest.culling.drawn, s.newest.culling.submitted, s.newest.culling.culled);
    std::snprintf(m_lines[4], kLineSize, "Entities %u   Bodies %u", s.newest.entities, s.newest.bodies);
}