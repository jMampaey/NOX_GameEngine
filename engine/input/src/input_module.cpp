#include "input_module.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

// Copies a name into a fixed buffer. False when it doesn't fit (or is empty):
// a truncated name could collide with another one.
template <size_t N>
bool CopyName(char (&out)[N], const char* name) {
    if (!name || !*name) return false;
    const size_t length = std::strlen(name);
    if (length >= N) return false;
    std::memcpy(out, name, length + 1);
    return true;
}

float Length(const vec2& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

} // namespace

// ── IModule ────────────────────────────────────────────────────────────────

bool InputModule::Init() { return true; }

void InputModule::Shutdown() {
    m_actions.clear();
    m_contexts.clear();
    m_stack.clear();
    for (DigitalState& key : m_keys) key = {};
    for (DigitalState& button : m_buttons) button = {};
    for (DigitalState& button : m_padButtons) button = {};
    m_pad         = {};
    m_padConnected = false;
    m_injected    = {};
    m_useInjected = false;
    m_hasFocus    = true;
    m_padStaleOnFocus = false;
    m_mouseDelta  = {};
    m_wheel      = {};
    m_enabled        = true;
    m_releasePending = false;
}

// ── Setup ──────────────────────────────────────────────────────────────────

ActionId InputModule::DefineAction(const char* name, const ActionType type) {
    const ActionId id = InputAction(name);
    if (id == INVALID_ACTION) return INVALID_ACTION;

    if (const auto it = m_actions.find(id); it != m_actions.end()) {
        if (std::strcmp(it->second.name, name) != 0) {
            printf("Input: action '%s' has the same hash as '%s' - rename one of them\n", name, it->second.name);
            return INVALID_ACTION;
        }
        it->second.type  = type;
        it->second.state = {};
        return id;
    }

    Action action;
    if (!CopyName(action.name, name)) {
        printf("Input: action name '%s' is too long (max %zu characters)\n", name, sizeof(action.name) - 1);
        return INVALID_ACTION;
    }
    action.type = type;
    m_actions.emplace(id, action);
    return id;
}

ContextId InputModule::DefineContext(const char* name) {
    const ContextId id = InputContext(name);
    if (id == INVALID_CONTEXT) return INVALID_CONTEXT;

    if (const auto it = m_contexts.find(id); it != m_contexts.end()) {
        if (std::strcmp(it->second.name, name) != 0) {
            printf("Input: context '%s' has the same hash as '%s' - rename one of them\n", name, it->second.name);
            return INVALID_CONTEXT;
        }
        return id;
    }

    Context context;
    if (!CopyName(context.name, name)) {
        printf("Input: context name '%s' is too long (max %zu characters)\n", name, sizeof(context.name) - 1);
        return INVALID_CONTEXT;
    }
    m_contexts.emplace(id, std::move(context));
    return id;
}

bool InputModule::AddBinding(const ContextId context, const ActionId action, const InputBinding& binding) {
    const auto it = m_contexts.find(context);
    if (it == m_contexts.end() || !m_actions.contains(action)) return false;
    it->second.bindings.push_back({action, binding});
    return true;
}

void InputModule::ClearBindings() {
    m_actions.clear();
    m_contexts.clear();
    m_stack.clear();

    // A key held across a reload must not press the newly bound action
    MarkHeldStale();
}

void InputModule::MarkHeldStale() {
    for (DigitalState& key : m_keys) key.stale |= key.held;
    for (DigitalState& button : m_buttons) button.stale |= button.held;
    for (DigitalState& button : m_padButtons) button.stale |= button.held;
}

void InputModule::InjectGamepad(const GamepadState* state) {
    m_useInjected = state != nullptr;
    m_injected    = state ? *state : GamepadState{};
}

// ── Context stack ──────────────────────────────────────────────────────────

bool InputModule::PushContext(const ContextId context) {
    if (!m_contexts.contains(context) || IsContextActive(context)) return false;
    m_stack.push_back(context);
    return true;
}

void InputModule::PopContext(const ContextId context) {
    std::erase(m_stack, context);
}

bool InputModule::IsContextActive(const ContextId context) const {
    for (const ContextId active : m_stack)
        if (active == context) return true;
    return false;
}

// ── Per frame ──────────────────────────────────────────────────────────────

void InputModule::Update(const InputEvent* events, const uint32_t count) {
    BeginFrame();

    // Raw state follows the events even while disabled, so it is right
    // again the moment input is enabled
    if (events)
        for (uint32_t i = 0; i < count; ++i) ApplyEvent(events[i]);

    // The pad after the events, so this frame's focus change applies to it
    GamepadState pad;
    if (m_useInjected) pad = m_injected;
    else m_xinput.Poll(&pad);
    ApplyGamepad(pad);

    if (!m_enabled) {
        // SetEnabled(false) released every held action: that Released is
        // this frame's answer (the host disables, then updates, then the game
        // reads). From the next frame on, nothing.
        if (m_releasePending) {
            m_releasePending = false;
            return;
        }
        for (auto& action : m_actions) action.second.state = {};
        return;
    }
    EvaluateActions();
}

void InputModule::SetEnabled(const bool enabled) {
    if (enabled == m_enabled) return;
    m_enabled = enabled;

    if (!enabled) {
        ReleaseAllActions();
        m_releasePending = true;
    } else {
        m_releasePending = false;
        // Held while disabled (e.g. the click that focused the Game view):
        // ignored until released
        MarkHeldStale();
    }
}

void InputModule::BeginFrame() {
    for (DigitalState& key : m_keys) key.downEvent = key.upEvent = false;
    for (DigitalState& button : m_buttons) button.downEvent = button.upEvent = false;
    for (DigitalState& button : m_padButtons) button.downEvent = button.upEvent = false;
    m_mouseDelta = {};
    m_wheel      = {};
}

void InputModule::ApplyEvent(const InputEvent& event) {
    DigitalState* state = nullptr;
    switch (event.type) {
        case InputEventType::KeyDown:
        case InputEventType::KeyUp:
            if (event.code < kKeyCount) state = &m_keys[event.code];
            break;
        case InputEventType::MouseDown:
        case InputEventType::MouseUp:
            if (event.code < kButtonCount) state = &m_buttons[event.code];
            break;
        case InputEventType::MouseWheel:
            m_wheel.x += event.y; // vertical
            m_wheel.y += event.x; // horizontal
            return;
        case InputEventType::MouseDelta:
            m_mouseDelta.x += event.x;
            m_mouseDelta.y += event.y;
            return;
        case InputEventType::FocusLost: // the platform already released keys and buttons
            m_hasFocus = false;
            return;
        case InputEventType::FocusGained:
            if (!m_hasFocus) m_padStaleOnFocus = true;
            m_hasFocus = true;
            return;
        default:
            return;
    }
    if (!state) return;

    const bool down = event.type == InputEventType::KeyDown || event.type == InputEventType::MouseDown;
    if (down) {
        // A fresh press: whatever was stale about this key is over
        state->held      = true;
        state->downEvent = true;
        state->stale     = false;
    } else {
        state->held = false;
        if (state->stale) state->stale = false; // the release of a press we never reported
        else state->upEvent = true;
    }
}

void InputModule::ApplyGamepad(const GamepadState& state) {
    // Without focus the pad reads as disconnected, so whatever was held
    // releases (Released is reported, like keys on focus loss)
    GamepadState pad = (state.connected && m_hasFocus) ? state : GamepadState{};

    // Trigger buttons come from the trigger values
    constexpr uint32_t leftBit  = 1u << static_cast<uint32_t>(GamepadButton::LeftTrigger);
    constexpr uint32_t rightBit = 1u << static_cast<uint32_t>(GamepadButton::RightTrigger);
    pad.buttons &= ~(leftBit | rightBit);
    if (pad.leftTrigger > kTriggerThreshold) pad.buttons |= leftBit;
    if (pad.rightTrigger > kTriggerThreshold) pad.buttons |= rightBit;

    for (uint32_t i = 0; i < kPadButtonCount; ++i) {
        DigitalState& button = m_padButtons[i];
        const bool    down   = (pad.buttons & (1u << i)) != 0;
        if (down == button.held) continue;

        if (down) {
            button.held = true;
            // Still held from before focus came back: ignored until released,
            // like a key held while input was disabled
            if (m_padStaleOnFocus) button.stale = true;
            else {
                button.downEvent = true;
                button.stale     = false;
            }
        } else {
            button.held = false;
            if (button.stale) button.stale = false;
            else button.upEvent = true;
        }
    }
    m_padStaleOnFocus = false;
    m_pad             = pad;
    m_padConnected    = state.connected;
}

// ── Evaluation ─────────────────────────────────────────────────────────────

bool InputModule::Digital(const BindingSource source, const uint32_t code, const InputMask& hidden, bool* anyDown,
                          bool* anyUp) const {
    const DigitalState* state = nullptr;
    if (source == BindingSource::MouseButton) {
        if (code >= kButtonCount || hidden.buttons[code]) return false;
        state = &m_buttons[code];
    } else if (source == BindingSource::GamepadButton) {
        if (code >= kPadButtonCount || hidden.padButtons[code]) return false;
        state = &m_padButtons[code];
    } else {
        if (code >= kKeyCount || hidden.keys[code]) return false;
        state = &m_keys[code];
    }
    *anyDown |= state->downEvent;
    *anyUp |= state->upEvent;
    return state->held && !state->stale;
}

vec2 InputModule::PadAxis(const uint32_t axis, const InputMask& hidden) const {
    if (axis >= kPadAxisCount || hidden.padAxes[axis]) return {};
    switch (static_cast<GamepadAxis>(axis)) {
        case GamepadAxis::LeftStick:    return m_pad.leftStick;
        case GamepadAxis::RightStick:   return m_pad.rightStick;
        case GamepadAxis::LeftTrigger:  return {m_pad.leftTrigger, 0.f};
        case GamepadAxis::RightTrigger: return {m_pad.rightTrigger, 0.f};
        default:                        return {};
    }
}

vec2 InputModule::Evaluate(const InputBinding& binding, const InputMask& hidden, bool* anyDown, bool* anyUp) const {
    const auto key = [&](const uint32_t code) {
        return Digital(BindingSource::Key, code, hidden, anyDown, anyUp) ? 1.f : 0.f;
    };

    vec2 value;
    switch (binding.source) {
        case BindingSource::Key:
            value.x = key(binding.keys[0]);
            break;
        case BindingSource::MouseButton:
            value.x = Digital(BindingSource::MouseButton, binding.keys[0], hidden, anyDown, anyUp) ? 1.f : 0.f;
            break;
        case BindingSource::KeyAxis1D:
            value.x = key(binding.keys[1]) - key(binding.keys[0]);
            break;
        case BindingSource::KeyAxis2D: {
            const float up    = key(binding.keys[0]);
            const float down  = key(binding.keys[1]);
            const float left  = key(binding.keys[2]);
            const float right = key(binding.keys[3]);
            value = {right - left, up - down};
            break;
        }
        case BindingSource::MouseDelta:
            if (!hidden.mouseDelta) value = m_mouseDelta;
            break;
        case BindingSource::MouseWheel:
            if (!hidden.wheel) value = m_wheel;
            break;
        case BindingSource::GamepadButton:
            value.x = Digital(BindingSource::GamepadButton, binding.keys[0], hidden, anyDown, anyUp) ? 1.f : 0.f;
            break;
        case BindingSource::GamepadAxis:
            value = PadAxis(binding.keys[0], hidden);
            break;
        default:
            break;
    }

    // ── Modifiers: invert, scale, dead zone, normalize
    if (binding.flags & BindingFlag_InvertX) value.x = -value.x;
    if (binding.flags & BindingFlag_InvertY) value.y = -value.y;
    value *= binding.scale;

    if (binding.deadZone > 0.f) {
        const float length = Length(value);
        const float zone   = binding.deadZone < 0.999f ? binding.deadZone : 0.999f;
        if (length <= zone) {
            value = {};
        } else if (length < 1.f) {
            // Rescale so the output starts at 0 at the edge of the zone, not
            // jumping straight to `zone`
            value *= ((length - zone) / (1.f - zone)) / length;
        }
    }

    if (binding.flags & BindingFlag_Normalize) {
        const float length = Length(value);
        if (length > 1.f) value /= length;
    }
    return value;
}

void InputModule::AddToMask(const InputBinding& binding, InputMask& mask) {
    switch (binding.source) {
        case BindingSource::Key:
            if (binding.keys[0] < kKeyCount) mask.keys[binding.keys[0]] = true;
            break;
        case BindingSource::MouseButton:
            if (binding.keys[0] < kButtonCount) mask.buttons[binding.keys[0]] = true;
            break;
        case BindingSource::KeyAxis1D:
            for (int i = 0; i < 2; ++i)
                if (binding.keys[i] < kKeyCount) mask.keys[binding.keys[i]] = true;
            break;
        case BindingSource::KeyAxis2D:
            for (const uint32_t code : binding.keys)
                if (code < kKeyCount) mask.keys[code] = true;
            break;
        case BindingSource::MouseDelta:
            mask.mouseDelta = true;
            break;
        case BindingSource::MouseWheel:
            mask.wheel = true;
            break;
        case BindingSource::GamepadButton:
            if (binding.keys[0] < kPadButtonCount) mask.padButtons[binding.keys[0]] = true;
            break;
        case BindingSource::GamepadAxis:
            if (binding.keys[0] < kPadAxisCount) mask.padAxes[binding.keys[0]] = true;
            break;
        default:
            break;
    }
}

void InputModule::EvaluateActions() {
    for (auto& entry : m_actions) {
        Action& action     = entry.second;
        action.frameValue  = {};
        action.frameLength = 0.f;
        action.frameDown   = false;
        action.frameUp     = false;
    }

    // Top of the stack first. Each context sees only the inputs the
    // contexts above it don't use.
    InputMask hidden;
    for (auto it = m_stack.rbegin(); it != m_stack.rend(); ++it) {
        const auto context = m_contexts.find(*it);
        if (context == m_contexts.end()) continue;

        for (const Binding& bound : context->second.bindings) {
            const auto found = m_actions.find(bound.action);
            if (found == m_actions.end()) continue;
            Action& action = found->second;

            bool       down   = false;
            bool       up     = false;
            const vec2 value  = Evaluate(bound.binding, hidden, &down, &up);
            const float length = Length(value);

            action.frameDown |= down;
            action.frameUp |= up;
            // Several bindings on one action: the strongest wins
            if (length > action.frameLength) {
                action.frameLength = length;
                action.frameValue  = value;
            }
        }

        for (const Binding& bound : context->second.bindings) AddToMask(bound.binding, hidden);
    }

    for (auto& entry : m_actions) {
        Action&      action = entry.second;
        ActionState& state  = action.state;

        const bool wasHeld = state.held;
        const bool held    = action.frameLength > kPressThreshold;

        // A press and release inside one frame still counts as a press,
        // and is released in the same frame
        state.pressed  = !wasHeld && (held || action.frameDown);
        state.released = (wasHeld || state.pressed) && !held;
        state.held     = held;

        switch (action.type) {
            case ActionType::Button: state.value = {held ? 1.f : 0.f, 0.f}; break;
            case ActionType::Axis1D: state.value = {action.frameValue.x, 0.f}; break;
            case ActionType::Axis2D: state.value = action.frameValue; break;
            default: state.value = {}; break;
        }
    }
}

void InputModule::ReleaseAllActions() {
    for (auto& entry : m_actions) {
        ActionState& state = entry.second.state;
        state.released     = state.held;
        state.pressed      = false;
        state.held         = false;
        state.value        = {};
    }
}

// ── Queries ────────────────────────────────────────────────────────────────

const InputModule::Action* InputModule::Find(const ActionId action) const {
    const auto it = m_actions.find(action);
    return it == m_actions.end() ? nullptr : &it->second;
}

bool InputModule::Pressed(const ActionId action) const {
    const Action* found = Find(action);
    return found && found->state.pressed;
}

bool InputModule::Held(const ActionId action) const {
    const Action* found = Find(action);
    return found && found->state.held;
}

bool InputModule::Released(const ActionId action) const {
    const Action* found = Find(action);
    return found && found->state.released;
}

float InputModule::Axis1D(const ActionId action) const {
    const Action* found = Find(action);
    return found ? found->state.value.x : 0.f;
}

vec2 InputModule::Axis2D(const ActionId action) const {
    const Action* found = Find(action);
    return found ? found->state.value : vec2{};
}

// ── Factory ────────────────────────────────────────────────────────────────

extern "C" __declspec(dllexport) IInput* CreateInput() { return new InputModule(); }
extern "C" __declspec(dllexport) void DestroyInput(const IInput* input) { delete input; }