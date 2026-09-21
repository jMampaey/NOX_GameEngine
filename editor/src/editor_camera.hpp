#pragma once

#include "i_platform.hpp"
#include "i_renderer.hpp"
#include "math.hpp"

// ── EditorCamera ───────────────────────────────────────────────────────────
// A free-flying camera controlled by keyboard + right-mouse-drag.
// Lives entirely in the editor — game code never sees it.
//
// Controls (while right-click is held over the viewport):
//   WASD       — fly forward / left / back / right
//   Q / E      — fly down / up
//   Shift      — move faster
//   Mouse drag — look (yaw + pitch)

class EditorCamera {
public:
    // Initial position and orientation
    vec3 position = {0.f, 5.f, 15.f};
    float yaw = 0.f;
    float pitch = 0.f;

    // Tuning
    float moveSpeed = 5.f; // units per second
    float fastSpeed = 15.f; // units per second with Shift
    float mouseSensitivity = 0.2f; // degrees per pixel

    // Call once per frame when the viewport is hovered and right-click is held.
    // active  = viewport is hovered AND right mouse button is down.
    // mouseDx / mouseDy = pixel delta since last frame — supply zero when not active.
    //   Compute these in the viewport panel (e.g. via ImGui::GetIO().MouseDelta) so
    //   the camera never reads absolute screen coordinates, which avoids the first-frame
    //   jump when RMB is first pressed.
    void Update(IPlatform* platform, float deltaTime, bool active, float mouseDx, float mouseDy);

    // Returns view and projection matrices ready to pass to IRenderer::SetCamera.
    [[nodiscard]] mat4 GetViewMatrix() const;
    [[nodiscard]] static mat4 GetProjMatrix(float aspectRatio, float fovYDeg = 60.f, float nearPlane = 0.1f,
                                            float farPlane = 1000.f);

private:
    bool m_spaceWasDown = false;
};