#pragma once

#include "project_settings.hpp"

// ── CollisionMatrixEditor (Physics triggers and a first attack, D4) ─────────
// The Project Settings page for settings.Project.Collision: a grid with the
// collision layers along both edges and a checkbox where two layers meet,
// instead of fifteen loose checkboxes. Only one half of the grid is shown:
// the matrix is symmetric, so the other half would repeat it.
//
// Registered in main.cpp with SettingsWindow::SetCustomDrawer; edits a copy
// of the settings and returns true when it changed it, like every custom page.
namespace CollisionMatrixEditor {

    // True when a checkbox was clicked
    bool Draw(ProjectCollisionSettings& collision);

} // namespace CollisionMatrixEditor