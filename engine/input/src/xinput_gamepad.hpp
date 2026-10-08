#pragma once

#include "i_input.hpp"

#include <cstdint>

// ── XInputGamepad ──────────────────────────────────────────────────────────
// Reads the first connected XInput controller. XInput is loaded at runtime
// (xinput1_4.dll, else xinput9_1_0.dll): a machine without it just has no
// gamepad, it doesn't fail to start.
//
// Polling a disconnected slot is slow (XInputGetState can take milliseconds),
// so while no pad is connected the four slots are scanned at most once a
// second. Main thread only.
class XInputGamepad {
public:
    XInputGamepad() = default;
    ~XInputGamepad();

    XInputGamepad(const XInputGamepad&)            = delete;
    XInputGamepad& operator=(const XInputGamepad&) = delete;

    // Fills *out (connected = false when there is no pad)
    void Poll(GamepadState* out);

private:
    using GetStateFn = unsigned long(__stdcall*)(unsigned long, void*);

    void*      m_library  = nullptr;
    GetStateFn m_getState = nullptr;
    bool       m_loadTried = false;

    int      m_slot       = -1; // connected slot, -1 = none
    uint64_t m_nextScanMs = 0;  // when to look for a pad again

    bool Load();
};