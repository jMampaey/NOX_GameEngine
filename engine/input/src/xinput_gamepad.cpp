#include "xinput_gamepad.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <Xinput.h>

#include <cstdio>
#include <initializer_list>

namespace {

constexpr uint64_t kScanIntervalMs = 1000;

float Stick(const SHORT value) {
    // -32768..32767 -> -1..1 (the extra negative step clamps)
    const float v = static_cast<float>(value) / 32767.f;
    return v < -1.f ? -1.f : v;
}

float Trigger(const BYTE value) { return static_cast<float>(value) / 255.f; }

uint32_t Bit(const GamepadButton button) { return 1u << static_cast<uint32_t>(button); }

void Convert(const XINPUT_GAMEPAD& pad, GamepadState* out) {
    struct Mapping {
        WORD          xinput;
        GamepadButton button;
    };
    static constexpr Mapping kButtons[] = {
        {XINPUT_GAMEPAD_A, GamepadButton::A},
        {XINPUT_GAMEPAD_B, GamepadButton::B},
        {XINPUT_GAMEPAD_X, GamepadButton::X},
        {XINPUT_GAMEPAD_Y, GamepadButton::Y},
        {XINPUT_GAMEPAD_LEFT_SHOULDER, GamepadButton::LeftShoulder},
        {XINPUT_GAMEPAD_RIGHT_SHOULDER, GamepadButton::RightShoulder},
        {XINPUT_GAMEPAD_BACK, GamepadButton::Back},
        {XINPUT_GAMEPAD_START, GamepadButton::Start},
        {XINPUT_GAMEPAD_LEFT_THUMB, GamepadButton::LeftStickPress},
        {XINPUT_GAMEPAD_RIGHT_THUMB, GamepadButton::RightStickPress},
        {XINPUT_GAMEPAD_DPAD_UP, GamepadButton::DpadUp},
        {XINPUT_GAMEPAD_DPAD_DOWN, GamepadButton::DpadDown},
        {XINPUT_GAMEPAD_DPAD_LEFT, GamepadButton::DpadLeft},
        {XINPUT_GAMEPAD_DPAD_RIGHT, GamepadButton::DpadRight},
    };

    out->connected = true;
    out->buttons   = 0;
    for (const Mapping& m : kButtons)
        if (pad.wButtons & m.xinput) out->buttons |= Bit(m.button);

    out->leftStick    = {Stick(pad.sThumbLX), Stick(pad.sThumbLY)};
    out->rightStick   = {Stick(pad.sThumbRX), Stick(pad.sThumbRY)};
    out->leftTrigger  = Trigger(pad.bLeftTrigger);
    out->rightTrigger = Trigger(pad.bRightTrigger);
}

} // namespace

XInputGamepad::~XInputGamepad() {
    if (m_library) FreeLibrary(static_cast<HMODULE>(m_library));
}

bool XInputGamepad::Load() {
    if (m_loadTried) return m_getState != nullptr;
    m_loadTried = true;

    for (const char* dll : {"xinput1_4.dll", "xinput9_1_0.dll"}) {
        const HMODULE library = LoadLibraryA(dll);
        if (!library) continue;
        const auto getState = reinterpret_cast<GetStateFn>(GetProcAddress(library, "XInputGetState"));
        if (!getState) {
            FreeLibrary(library);
            continue;
        }
        m_library  = library;
        m_getState = getState;
        return true;
    }
    printf("Input: XInput not found - no gamepad support\n");
    return false;
}

void XInputGamepad::Poll(GamepadState* out) {
    *out = {};
    if (!Load()) return;

    XINPUT_STATE state = {};

    // The pad we have: read it every frame
    if (m_slot >= 0) {
        if (m_getState(static_cast<DWORD>(m_slot), &state) == ERROR_SUCCESS) {
            Convert(state.Gamepad, out);
            return;
        }
        printf("Input: gamepad %d disconnected\n", m_slot);
        m_slot       = -1;
        m_nextScanMs = 0; // look for another one right away
    }

    // No pad: scan the slots, but not every frame
    const uint64_t now = GetTickCount64();
    if (now < m_nextScanMs) return;
    m_nextScanMs = now + kScanIntervalMs;

    for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
        if (m_getState(slot, &state) != ERROR_SUCCESS) continue;
        m_slot = static_cast<int>(slot);
        printf("Input: gamepad %d connected\n", m_slot);
        Convert(state.Gamepad, out);
        return;
    }
}