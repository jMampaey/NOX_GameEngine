#include "scene_manager.hpp"
#include "reflection.hpp"

// ── engine_components.cpp ──────────────────────────────────────────────────
//
// Reflection for the engine's own components (Phase 17, Step 5, Decision B):
// the NOX_COMPONENT declarations of nox.Transform, nox.Mesh, nox.Material,
// nox.RigidBody, nox.Camera and nox.DebugShowcase live here, next to the EnTT
// types they describe (scene_manager.hpp).
//
// Only engine.scene compiles this file, so the components land in
// engine.scene.dll's component list — never in game.dll's. They are
// registered by SceneManager::RegisterComponents, which runs inside
// engine.scene.dll and therefore registers that DLL's list. (engine.tests and
// engine.soak link engine.scene.objects too, so their lists contain them as
// well; tests never count the whole list.)
//
// Components are added here one at a time in Step 5b.