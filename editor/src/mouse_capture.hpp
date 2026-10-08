#pragma once

// ── MouseCapture ───────────────────────────────────────────────────────────
// Locks and hides the OS cursor while the editor camera flies (RMB held in the
// viewport), and turns mouse movement into unlimited deltas:
//
//   Begin()        — remember where the cursor is, hide it, keep it inside the window
//   ConsumeDelta() — how far the mouse moved since the last call, then warp the
//                    cursor back to where it started, so it never hits a screen edge
//   End()          — show the cursor again, at the position where Begin() was called
//
// Win32 only; the Windows headers stay in the .cpp. Main thread only.
class MouseCapture {
public:
    MouseCapture() = default;
    ~MouseCapture() { End(); }

    MouseCapture(const MouseCapture&)            = delete;
    MouseCapture& operator=(const MouseCapture&) = delete;

    // hwnd: the editor window (HWND). No-op if already active.
    void Begin(void* hwnd);

    // Pixels moved since Begin() or the previous call. Zero when not active.
    void ConsumeDelta(float& outDx, float& outDy);

    // Safe to call when not active (e.g. every frame, or from the destructor).
    void End();

    [[nodiscard]] bool IsActive() const { return m_active; }

    // True if hwnd is the foreground window — capture must stop on Alt+Tab etc.
    [[nodiscard]] static bool HasFocus(void* hwnd);

private:
    void* m_hwnd    = nullptr;
    bool  m_active  = false;
    bool  m_setImGuiFlag = false; // we added NoMouseCursorChange, so we remove it again
    long  m_anchorX = 0;          // screen coordinates of the cursor at Begin()
    long  m_anchorY = 0;
};