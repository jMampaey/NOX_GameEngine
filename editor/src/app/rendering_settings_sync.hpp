#pragma once

#include "i_renderer.hpp"
#include "project_settings.hpp"

// ── RenderingSettingsSync (roadmap: Depth prepass, step 3; Shadows, step 2) ─
// Keeps the renderer in step with settings.Project.Rendering in the editor.
// The settings window edits the project setting live, so it is applied the
// first time and then whenever its value CHANGES, not every frame: the
// Performance panel switches the renderer directly for an A/B comparison
// (depth prepass now, shadows in step 5), and that override must survive
// until the setting itself is edited (or reverted, or the project reloaded).
//
// The depth prepass and the shadows are tracked separately: editing a shadow
// setting re-applies only the shadows, so a prepass override survives it,
// and the other way round. Nothing here is saved. No ImGui, so engine.tests
// checks it with RecordingRenderer.

class RenderingSettingsSync {
public:
    /// Call once per frame (outside or inside the frame: SetDepthPrepass and
    /// SetShadowSettings may be called at any time).
    void Tick(const ProjectRenderingSettings& settings, IRenderer* renderer) {
        if (!renderer) return;

        if (!m_applied || settings.depthPrepass != m_depthPrepass) {
            renderer->SetDepthPrepass(settings.depthPrepass);
            m_depthPrepass = settings.depthPrepass;
        }

        const ShadowSettings shadows = ProjectSettings::ShadowSettingsFrom(settings);
        if (!m_applied || shadows != m_shadows) {
            renderer->SetShadowSettings(shadows);
            m_shadows = shadows;
        }

        m_applied = true;
    }

    /// The next Tick applies every setting again, whatever the renderer has now.
    void Reset() { m_applied = false; }

private:
    bool           m_applied      = false;
    bool           m_depthPrepass = true;
    ShadowSettings m_shadows;
};