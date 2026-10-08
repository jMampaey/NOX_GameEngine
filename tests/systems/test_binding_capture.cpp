#include <doctest/doctest.h>
#include "binding_capture.hpp"

// ── BindingCapture (Phase 28, Step 5) ──────────────────────────────────────
// "Press a key to bind", without ImGui or a keyboard: each Update gets what
// is held that frame.

namespace {

using Held   = BindingCapture::Held;
using Kind   = BindingCapture::Kind;
using Result = BindingCapture::Result;

Held Nothing() { return {}; }

Held Key(const KeyCode key) {
    Held held;
    held.keys[static_cast<uint32_t>(key)] = true;
    return held;
}

Held Button(const MouseButton button) {
    Held held;
    held.buttons[static_cast<uint32_t>(button)] = true;
    return held;
}

Held Pad(const uint32_t buttons, const vec2 left = {}, const vec2 right = {}, const float lt = 0.f,
         const float rt = 0.f) {
    Held held;
    held.pad.connected    = true;
    held.pad.buttons      = buttons;
    held.pad.leftStick    = left;
    held.pad.rightStick   = right;
    held.pad.leftTrigger  = lt;
    held.pad.rightTrigger = rt;
    return held;
}

uint32_t Bit(const GamepadButton b) { return 1u << static_cast<uint32_t>(b); }

} // namespace

TEST_SUITE("BindingCapture") {
    TEST_CASE("Idle until Begin") {
        BindingCapture capture;
        uint32_t       code = 0;
        CHECK_FALSE(capture.IsActive());
        CHECK(capture.Update(Key(KeyCode::J), &code) == Result::Idle);
    }

    TEST_CASE("Waits for the starting click to be released, then takes the next key") {
        BindingCapture capture;
        uint32_t       code = 0;
        capture.Begin(Kind::Key);

        // The click on the slot button is still held
        CHECK(capture.Update(Button(MouseButton::Left), &code) == Result::Waiting);
        CHECK(capture.Update(Nothing(), &code) == Result::Waiting); // armed now
        CHECK(capture.Update(Key(KeyCode::J), &code) == Result::Captured);
        CHECK(code == static_cast<uint32_t>(KeyCode::J));
        CHECK_FALSE(capture.IsActive());
    }

    TEST_CASE("A key held when the capture starts is not taken") {
        BindingCapture capture;
        uint32_t       code = 0;
        capture.Begin(Kind::Key);
        CHECK(capture.Update(Key(KeyCode::W), &code) == Result::Waiting);
        CHECK(capture.Update(Key(KeyCode::W), &code) == Result::Waiting); // still held: never armed
        CHECK(capture.Update(Nothing(), &code) == Result::Waiting);
        CHECK(capture.Update(Key(KeyCode::D), &code) == Result::Captured);
        CHECK(code == static_cast<uint32_t>(KeyCode::D));
    }

    TEST_CASE("Escape cancels") {
        BindingCapture capture;
        uint32_t       code = 0;
        capture.Begin(Kind::Key);
        capture.Update(Nothing(), &code);
        CHECK(capture.Update(Key(KeyCode::Escape), &code) == Result::Cancelled);
        CHECK_FALSE(capture.IsActive());
    }

    TEST_CASE("Only inputs of the slot's kind are taken") {
        BindingCapture capture;
        uint32_t       code = 0;
        capture.Begin(Kind::MouseButton);
        capture.Update(Nothing(), &code);
        CHECK(capture.Update(Key(KeyCode::J), &code) == Result::Waiting); // a key: ignored
        CHECK(capture.Update(Button(MouseButton::Right), &code) == Result::Captured);
        CHECK(code == static_cast<uint32_t>(MouseButton::Right));
    }

    TEST_CASE("Gamepad button, trigger as a button") {
        BindingCapture capture;
        uint32_t       code = 0;
        capture.Begin(Kind::PadButton);
        capture.Update(Nothing(), &code);
        CHECK(capture.Update(Pad(Bit(GamepadButton::X)), &code) == Result::Captured);
        CHECK(code == static_cast<uint32_t>(GamepadButton::X));

        capture.Begin(Kind::PadButton);
        capture.Update(Pad(0), &code);
        CHECK(capture.Update(Pad(0, {}, {}, 0.f, 0.9f), &code) == Result::Captured);
        CHECK(code == static_cast<uint32_t>(GamepadButton::RightTrigger));
    }

    TEST_CASE("Gamepad axis - a resting or drifting stick is not taken, a pushed one is") {
        BindingCapture capture;
        uint32_t       code = 0;
        capture.Begin(Kind::PadAxis);
        CHECK(capture.Update(Pad(0, {0.1f, 0.1f}), &code) == Result::Waiting); // drift: still arms
        CHECK(capture.Update(Pad(0, {0.2f, 0.f}), &code) == Result::Waiting);
        CHECK(capture.Update(Pad(0, {}, {0.f, -0.8f}), &code) == Result::Captured);
        CHECK(code == static_cast<uint32_t>(GamepadAxis::RightStick));
    }

    TEST_CASE("No pad - pad slots keep waiting") {
        BindingCapture capture;
        uint32_t       code = 0;
        capture.Begin(Kind::PadButton);
        capture.Update(Nothing(), &code);
        Held disconnected;
        disconnected.pad.buttons = Bit(GamepadButton::A); // ignored: not connected
        CHECK(capture.Update(disconnected, &code) == Result::Waiting);
    }

    TEST_CASE("Cancel stops listening") {
        BindingCapture capture;
        uint32_t       code = 0;
        capture.Begin(Kind::Key);
        capture.Cancel();
        CHECK(capture.Update(Key(KeyCode::J), &code) == Result::Idle);
    }
}