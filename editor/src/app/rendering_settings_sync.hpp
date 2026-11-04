#pragma once

#include "i_renderer.hpp"
#include "project_settings.hpp"

// ── RenderingSettingsSync (roadmap: Depth prepass, step 3) ─────────────────
// Keeps the renderer in step with settings.Project.Rendering in the editor.
// The settings window edits the project setting live, so it is applied the
// first time and then whenever its value CHANGES, not every frame: the
// Performance panel's checkbox switches the renderer directly for an A/B
// comparison, and that override must survive until the setting itself is
// edited (or reverted, or the project reloaded). Nothing here is saved.
// No ImGui, so engine.tests checks it with RecordingRenderer.

class RenderingSettingsSync {
public:
    /// Call once per frame (outside or inside the frame: SetDepthPrepass may
    /// be called at any time).
    void Tick(const ProjectRenderingSettings& settings, IRenderer* renderer) {
        if (!renderer) return;
        if (m_applied && settings.depthPrepass == m_depthPrepass) return;
        ProjectSettings::ApplyRendering(settings, renderer);
        m_depthPrepass = settings.depthPrepass;
        m_applied      = true;
    }

    /// The next Tick applies the setting again, whatever the renderer has now.
    void Reset() { m_applied = false; }

private:
    bool m_applied      = false;
    bool m_depthPrepass = true;
};