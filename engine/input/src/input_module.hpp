#pragma once

#include "i_input.hpp"
#include "xinput_gamepad.hpp"

#include <unordered_map>
#include <vector>

// ── InputModule ────────────────────────────────────────────────────────────
// Turns platform input events into action state, once per frame.
//
// Raw state (which keys / buttons are held, mouse delta and wheel this frame)
// is built from the events alone, so it is identical in the editor, the
// runtime and the tests. Actions are then evaluated from the raw state and
// the active contexts.

class InputModule : public IInput {
public:
    // IModule
    void Shutdown() override;

    // IInput
    bool Init() override;

    ActionId  DefineAction(const char* name, ActionType type) override;
    ContextId DefineContext(const char* name) override;
    bool      AddBinding(ContextId context, ActionId action, const InputBinding& binding) override;
    void      ClearBindings() override;

    bool PushContext(ContextId context) override;
    void PopContext(ContextId context) override;
    bool IsContextActive(ContextId context) const override;

    void Update(const InputEvent* events, uint32_t count) override;
    void SetEnabled(bool enabled) override;
    bool IsEnabled() const override { return m_enabled; }

    void InjectGamepad(const GamepadState* state) override;
    bool IsGamepadConnected() const override { return m_padConnected; }
    GamepadState GamepadReading() const override { return m_pad; }

    bool  Pressed(ActionId action) const override;
    bool  Held(ActionId action) const override;
    bool  Released(ActionId action) const override;
    float Axis1D(ActionId action) const override;
    vec2  Axis2D(ActionId action) const override;

    // Past this length an analog value counts as a held button
    static constexpr float kPressThreshold = 0.5f;
    // A trigger counts as its button past this (XINPUT_GAMEPAD_TRIGGER_THRESHOLD, 30 / 255)
    static constexpr float kTriggerThreshold = 30.f / 255.f;

private:
    static constexpr uint32_t kKeyCount    = static_cast<uint32_t>(KeyCode::Count);
    static constexpr uint32_t kButtonCount = static_cast<uint32_t>(MouseButton::Count);
    static constexpr uint32_t kPadButtonCount = static_cast<uint32_t>(GamepadButton::Count);
    static constexpr uint32_t kPadAxisCount   = static_cast<uint32_t>(GamepadAxis::Count);

    // ── Raw device state ───────────────────────────────────────────────────
    // "Stale": held since before the last enable, ignored until released
    struct DigitalState {
        bool held      = false;
        bool downEvent = false; // went down this frame (even if it also went up)
        bool upEvent   = false; // went up this frame
        bool stale     = false;
    };

    DigitalState m_keys[kKeyCount];
    DigitalState m_buttons[kButtonCount];
    DigitalState m_padButtons[kPadButtonCount]; // edges from comparing two polls
    vec2         m_mouseDelta;
    vec2         m_wheel; // x = vertical, y = horizontal (matches BindingSource::MouseWheel)

    // ── Actions and contexts ───────────────────────────────────────────────
    struct ActionState {
        vec2 value;
        bool held     = false;
        bool pressed  = false;
        bool released = false;
    };

    struct Action {
        char        name[64] = {};
        ActionType  type     = ActionType::Button;
        ActionState state;

        // Gathered over the bindings during EvaluateActions
        vec2  frameValue;
        float frameLength = 0.f;
        bool  frameDown   = false;
        bool  frameUp     = false;
    };

    struct Binding {
        ActionId     action = INVALID_ACTION;
        InputBinding binding;
    };

    struct Context {
        char                 name[64] = {};
        std::vector<Binding> bindings;
    };

    // Which raw inputs a context's bindings use — for hiding them from the
    // contexts below it
    struct InputMask {
        bool keys[kKeyCount]          = {};
        bool buttons[kButtonCount]    = {};
        bool padButtons[kPadButtonCount] = {};
        bool padAxes[kPadAxisCount]   = {};
        bool mouseDelta            = false;
        bool wheel                 = false;
    };

    std::unordered_map<ActionId, Action>   m_actions;
    std::unordered_map<ContextId, Context> m_contexts;
    std::vector<ContextId>                 m_stack; // back() is on top

    bool m_enabled        = true;
    bool m_releasePending = false; // the Released from SetEnabled(false) not yet seen by an Update

    // ── Gamepad ────────────────────────────────────────────────────────────
    XInputGamepad m_xinput;
    GamepadState  m_pad;              // this frame's reading (zeroed without focus)
    bool          m_padConnected = false; // plugged in, focus or not
    GamepadState  m_injected;
    bool          m_useInjected = false;
    bool          m_hasFocus    = true;  // from FocusLost / FocusGained events
    bool          m_padStaleOnFocus = false; // focus just came back: buttons already down are stale

    // ── Helpers ────────────────────────────────────────────────────────────
    void BeginFrame();
    void ApplyEvent(const InputEvent& event);
    void EvaluateActions();
    void ApplyGamepad(const GamepadState& state);
    void MarkHeldStale();

    // The binding's value and whether one of its keys / buttons went down or
    // up this frame. Inputs set in `hidden` read as nothing.
    vec2 Evaluate(const InputBinding& binding, const InputMask& hidden, bool* anyDown, bool* anyUp) const;
    bool Digital(BindingSource source, uint32_t code, const InputMask& hidden, bool* anyDown, bool* anyUp) const;
    vec2 PadAxis(uint32_t axis, const InputMask& hidden) const;
    static void AddToMask(const InputBinding& binding, InputMask& mask);

    const Action* Find(ActionId action) const;
    void ReleaseAllActions(); // held actions report Released once, values go to 0
};