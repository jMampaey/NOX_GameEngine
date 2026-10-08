#include "mouse_capture.hpp"

#include <imgui.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

void MouseCapture::Begin(void* hwnd) {
    if (m_active || !hwnd) return;

    POINT cursor = {};
    if (!GetCursorPos(&cursor)) return;

    m_hwnd    = hwnd;
    m_anchorX = cursor.x;
    m_anchorY = cursor.y;
    m_active  = true;

    // Hidden: ShowCursor is a counter, so exactly one FALSE here and one TRUE in End()
    ShowCursor(FALSE);

    // Keep the cursor inside the window's client area, so a fast flick between
    // two frames can't reach another window or the taskbar before it's warped back
    RECT client = {};
    GetClientRect(static_cast<HWND>(hwnd), &client);
    POINT topLeft     = {client.left, client.top};
    POINT bottomRight = {client.right, client.bottom};
    ClientToScreen(static_cast<HWND>(hwnd), &topLeft);
    ClientToScreen(static_cast<HWND>(hwnd), &bottomRight);
    const RECT clip = {topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
    ClipCursor(&clip);

    // Stop ImGui from setting its own cursor shape while we fly
    if (ImGui::GetCurrentContext()) {
        ImGuiIO& io = ImGui::GetIO();
        if (!(io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange)) {
            io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
            m_setImGuiFlag = true;
        }
    }
}

void MouseCapture::ConsumeDelta(float& outDx, float& outDy) {
    outDx = 0.f;
    outDy = 0.f;
    if (!m_active) return;

    POINT cursor = {};
    if (!GetCursorPos(&cursor)) return;

    outDx = static_cast<float>(cursor.x - m_anchorX);
    outDy = static_cast<float>(cursor.y - m_anchorY);

    // Back to the anchor: the next frame measures from here again, so the
    // rotation never stops at the edge of the window or screen
    if (cursor.x != m_anchorX || cursor.y != m_anchorY) SetCursorPos(m_anchorX, m_anchorY);
}

void MouseCapture::End() {
    if (!m_active) return;
    m_active = false;

    ClipCursor(nullptr);
    SetCursorPos(m_anchorX, m_anchorY); // reappear exactly where the fly started
    ShowCursor(TRUE);

    if (m_setImGuiFlag && ImGui::GetCurrentContext()) {
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    }
    m_setImGuiFlag = false;
    m_hwnd         = nullptr;
}

bool MouseCapture::HasFocus(void* hwnd) {
    return hwnd && GetForegroundWindow() == static_cast<HWND>(hwnd);
}