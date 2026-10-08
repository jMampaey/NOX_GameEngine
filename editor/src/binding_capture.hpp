#pragma once

#include "i_input.hpp"

#include <cstdint>

// ── BindingCapture (Phase 28, Step 5) ──────────────────────────────────────
// "Press a key to bind": waits for the next key, mouse button, gamepad button
// or gamepad axis, depending on what the binding slot holds. No ImGui, no
// Win32: the bindings editor feeds it what is held each frame, so it is
// tested on its own.
//
//   capture.Begin(BindingCapture::Kind::Key);
//   each frame: switch (capture.Update(held, &code)) { Captured: use code ... }
//
// It first waits until everything is released — the click on the slot that
// started the capture must not bind the left mouse button — then takes the
// first input that goes down. Escape cancels (bind Escape by typing it in
// the text view).
class BindingCapture {
public:
    enum class Kind : uint8_t { Key, MouseButton, PadButton, PadAxis };
    enum class Result : uint8_t { Idle, Waiting, Captured, Cancelled };

    // What is held this frame
    struct Held {
        bool         keys[static_cast<uint32_t>(KeyCode::Count)]        = {};
        bool         buttons[static_cast<uint32_t>(MouseButton::Count)] = {};
        GamepadState pad;
    };

    // A stick counts past this length, at rest below kRestThreshold
    static constexpr float kAxisThreshold = 0.5f;
    static constexpr float kRestThreshold = 0.3f;

    void Begin(Kind kind);
    void Cancel() { m_active = false; }
    [[nodiscard]] bool IsActive() const { return m_active; }
    [[nodiscard]] Kind CurrentKind() const { return m_kind; }

    // Idle when not active. Captured: *code is a KeyCode, MouseButton,
    // GamepadButton or GamepadAxis value (by kind) and the capture ends.
    Result Update(const Held& held, uint32_t* code);

private:
    Kind m_kind   = Kind::Key;
    bool m_active = false;
    bool m_armed  = false; // everything was released since Begin

    [[nodiscard]] static bool AnythingHeld(const Held& held);
};