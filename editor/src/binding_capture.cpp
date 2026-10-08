#include "binding_capture.hpp"

#include <cmath>

namespace {

float Length(const vec2& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

constexpr uint32_t kKeyCount       = static_cast<uint32_t>(KeyCode::Count);
constexpr uint32_t kButtonCount    = static_cast<uint32_t>(MouseButton::Count);
constexpr uint32_t kPadButtonCount = static_cast<uint32_t>(GamepadButton::Count);

} // namespace

void BindingCapture::Begin(const Kind kind) {
    m_kind   = kind;
    m_active = true;
    m_armed  = false;
}

bool BindingCapture::AnythingHeld(const Held& held) {
    for (const bool key : held.keys)
        if (key) return true;
    for (const bool button : held.buttons)
        if (button) return true;
    const GamepadState& pad = held.pad;
    if (pad.connected) {
        if (pad.buttons != 0) return true;
        if (Length(pad.leftStick) > kRestThreshold || Length(pad.rightStick) > kRestThreshold) return true;
        if (pad.leftTrigger > kRestThreshold || pad.rightTrigger > kRestThreshold) return true;
    }
    return false;
}

BindingCapture::Result BindingCapture::Update(const Held& held, uint32_t* code) {
    if (!m_active) return Result::Idle;

    // The click (or key) that started the capture is still down: wait
    if (!m_armed) {
        if (!AnythingHeld(held)) m_armed = true;
        return Result::Waiting;
    }

    if (held.keys[static_cast<uint32_t>(KeyCode::Escape)]) {
        m_active = false;
        return Result::Cancelled;
    }

    const auto captured = [&](const uint32_t value) {
        *code    = value;
        m_active = false;
        return Result::Captured;
    };

    switch (m_kind) {
        case Kind::Key:
            for (uint32_t i = 0; i < kKeyCount; ++i)
                if (held.keys[i]) return captured(i);
            break;
        case Kind::MouseButton:
            for (uint32_t i = 0; i < kButtonCount; ++i)
                if (held.buttons[i]) return captured(i);
            break;
        case Kind::PadButton: {
            if (!held.pad.connected) break;
            for (uint32_t i = 0; i < kPadButtonCount; ++i)
                if (held.pad.buttons & (1u << i)) return captured(i);
            // The trigger "buttons" come from the trigger values
            if (held.pad.leftTrigger > kAxisThreshold) return captured(static_cast<uint32_t>(GamepadButton::LeftTrigger));
            if (held.pad.rightTrigger > kAxisThreshold) return captured(static_cast<uint32_t>(GamepadButton::RightTrigger));
            break;
        }
        case Kind::PadAxis: {
            const GamepadState& pad = held.pad;
            if (!pad.connected) break;
            if (Length(pad.leftStick) > kAxisThreshold) return captured(static_cast<uint32_t>(GamepadAxis::LeftStick));
            if (Length(pad.rightStick) > kAxisThreshold) return captured(static_cast<uint32_t>(GamepadAxis::RightStick));
            if (pad.leftTrigger > kAxisThreshold) return captured(static_cast<uint32_t>(GamepadAxis::LeftTrigger));
            if (pad.rightTrigger > kAxisThreshold) return captured(static_cast<uint32_t>(GamepadAxis::RightTrigger));
            break;
        }
    }
    return Result::Waiting;
}