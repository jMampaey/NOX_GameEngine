#pragma once

#include "i_module.hpp"
#include "i_platform.hpp"
#include "types.hpp"

#include <cstdint>
#include <cstring>

// ── Input actions (Phase 28) ───────────────────────────────────────────────
// Gameplay code asks about actions ("Jump", "Move"), never about keys. The
// bindings that connect keys to actions are data (project settings, Step 4),
// so they change without rebuilding game.dll.
//
//   const ActionId jump = InputAction("Jump");     // a hash: works in game.dll,
//   if (ctx.input->Pressed(jump)) ...                // survives hot reload
//   const vec2 move = ctx.input->Axis2D(InputAction("Move"));
//
// One snapshot per frame: the host calls Update once, after PollEvents, and
// every query that frame reads the same state. Read input in the game's
// Update (once per frame), never in a fixed physics step — a step can run 0
// or several times per frame, so a press would be missed or seen twice.

using ActionId  = uint32_t;
using ContextId = uint32_t;

constexpr ActionId  INVALID_ACTION  = 0;
constexpr ContextId INVALID_CONTEXT = 0;

// FNV-1a, 32 bit. Never 0 (INVALID_ACTION): a name that hashes to 0 maps to 1.
constexpr uint32_t InputHash(const char* name) {
    if (!name || !*name) return 0;
    uint32_t hash = 2166136261u;
    for (const char* c = name; *c; ++c) {
        hash ^= static_cast<uint8_t>(*c);
        hash *= 16777619u;
    }
    return hash == 0 ? 1u : hash;
}

constexpr ActionId  InputAction(const char* name) { return InputHash(name); }
constexpr ContextId InputContext(const char* name) { return InputHash(name); }

// ── Gamepad (Phase 28, Step 3) ─────────────────────────────────────────────
// One pad: the first connected XInput controller (Xbox pads; PlayStation pads
// through Steam Input / DS4Windows). Names are what bindings are saved as.
#define NOX_GAMEPAD_BUTTONS(BUTTON)                                                 \
    BUTTON(A) BUTTON(B) BUTTON(X) BUTTON(Y)                                         \
    BUTTON(LeftShoulder) BUTTON(RightShoulder) BUTTON(Back) BUTTON(Start)           \
    BUTTON(LeftStickPress) BUTTON(RightStickPress)                                  \
    BUTTON(DpadUp) BUTTON(DpadDown) BUTTON(DpadLeft) BUTTON(DpadRight)              \
    BUTTON(LeftTrigger) BUTTON(RightTrigger)

enum class GamepadButton : uint32_t {
#define NOX_GAMEPAD_BUTTON_ENUM(name) name,
    NOX_GAMEPAD_BUTTONS(NOX_GAMEPAD_BUTTON_ENUM)
#undef NOX_GAMEPAD_BUTTON_ENUM
    Count
};

// LeftStick / RightStick are 2D (-1..1, +y = pushed up); triggers are 0..1
enum class GamepadAxis : uint32_t {
    LeftStick, RightStick, LeftTrigger, RightTrigger,
    Count
};

inline const char* GamepadButtonName(const GamepadButton button) {
    static constexpr const char* kNames[] = {
#define NOX_GAMEPAD_BUTTON_NAME(name) #name,
        NOX_GAMEPAD_BUTTONS(NOX_GAMEPAD_BUTTON_NAME)
#undef NOX_GAMEPAD_BUTTON_NAME
    };
    const auto index = static_cast<uint32_t>(button);
    return index < static_cast<uint32_t>(GamepadButton::Count) ? kNames[index] : nullptr;
}

inline bool GamepadButtonFromName(const char* name, GamepadButton* out) {
    if (!name || !out) return false;
    for (uint32_t i = 0; i < static_cast<uint32_t>(GamepadButton::Count); ++i) {
        if (std::strcmp(GamepadButtonName(static_cast<GamepadButton>(i)), name) == 0) {
            *out = static_cast<GamepadButton>(i);
            return true;
        }
    }
    return false;
}

inline const char* GamepadAxisName(const GamepadAxis axis) {
    switch (axis) {
        case GamepadAxis::LeftStick:    return "LeftStick";
        case GamepadAxis::RightStick:   return "RightStick";
        case GamepadAxis::LeftTrigger:  return "LeftTrigger";
        case GamepadAxis::RightTrigger: return "RightTrigger";
        default:                        return nullptr;
    }
}

inline bool GamepadAxisFromName(const char* name, GamepadAxis* out) {
    if (!name || !out) return false;
    for (uint32_t i = 0; i < static_cast<uint32_t>(GamepadAxis::Count); ++i) {
        if (std::strcmp(GamepadAxisName(static_cast<GamepadAxis>(i)), name) == 0) {
            *out = static_cast<GamepadAxis>(i);
            return true;
        }
    }
    return false;
}

// One reading of the pad. Raw values: dead zones belong to the bindings.
// buttons: bit (1 << GamepadButton). The trigger "buttons" are derived by
// engine.input from the trigger values, so a source doesn't have to set them.
struct GamepadState {
    bool     connected    = false;
    uint32_t buttons      = 0;
    vec2     leftStick;
    vec2     rightStick;
    float    leftTrigger  = 0.f;
    float    rightTrigger = 0.f;
};

enum class ActionType : uint8_t {
    Button, // Pressed / Held / Released; analog bindings count as held past 0.5
    Axis1D, // a float (Axis1D); keys give -1 / 0 / +1
    Axis2D, // a vec2 (Axis2D)
};

// Where a binding reads from. Appending is fine; the numbers aren't saved.
enum class BindingSource : uint8_t {
    Key,          // keys[0]                                      -> x = 0 or 1
    MouseButton,  // keys[0] = MouseButton                        -> x = 0 or 1
    KeyAxis1D,    // keys[0] = negative, keys[1] = positive       -> x = -1..1
    KeyAxis2D,    // keys[0..3] = up, down, left, right           -> (right - left, up - down)
    MouseDelta,   // raw mouse movement this frame, in counts     -> (dx, dy), +y = mouse moved down
    MouseWheel,   // wheel notches this frame                     -> x = vertical (+ away from user), y = horizontal
    GamepadButton, // keys[0] = GamepadButton                     -> x = 0 or 1
    GamepadAxis,   // keys[0] = GamepadAxis                       -> stick (x, y) or trigger x = 0..1
};

enum BindingFlags : uint8_t {
    BindingFlag_None      = 0,
    BindingFlag_InvertX   = 1 << 0,
    BindingFlag_InvertY   = 1 << 1,
    BindingFlag_Normalize = 1 << 2, // length capped at 1 — WASD diagonals aren't faster
};

// One way to drive an action. Modifiers apply in this order: invert, scale,
// dead zone (radial, rescaled so the output still starts at 0), normalize.
struct InputBinding {
    BindingSource source   = BindingSource::Key;
    uint32_t      keys[4]  = {};  // KeyCode / MouseButton values, see BindingSource
    float         scale    = 1.f; // sensitivity for MouseDelta
    float         deadZone = 0.f; // 0..1, on the value's length
    uint8_t       flags    = BindingFlag_None;

    static InputBinding FromKey(const KeyCode key) {
        InputBinding b;
        b.source  = BindingSource::Key;
        b.keys[0] = static_cast<uint32_t>(key);
        return b;
    }

    static InputBinding FromMouseButton(const MouseButton button) {
        InputBinding b;
        b.source  = BindingSource::MouseButton;
        b.keys[0] = static_cast<uint32_t>(button);
        return b;
    }

    static InputBinding FromKeyAxis(const KeyCode negative, const KeyCode positive) {
        InputBinding b;
        b.source  = BindingSource::KeyAxis1D;
        b.keys[0] = static_cast<uint32_t>(negative);
        b.keys[1] = static_cast<uint32_t>(positive);
        return b;
    }

    static InputBinding FromKeys2D(const KeyCode up, const KeyCode down, const KeyCode left, const KeyCode right) {
        InputBinding b;
        b.source  = BindingSource::KeyAxis2D;
        b.keys[0] = static_cast<uint32_t>(up);
        b.keys[1] = static_cast<uint32_t>(down);
        b.keys[2] = static_cast<uint32_t>(left);
        b.keys[3] = static_cast<uint32_t>(right);
        b.flags   = BindingFlag_Normalize;
        return b;
    }

    static InputBinding FromMouseDelta(const float sensitivity = 1.f) {
        InputBinding b;
        b.source = BindingSource::MouseDelta;
        b.scale  = sensitivity;
        return b;
    }

    static InputBinding FromMouseWheel() {
        InputBinding b;
        b.source = BindingSource::MouseWheel;
        return b;
    }

    static InputBinding FromGamepadButton(const GamepadButton button) {
        InputBinding b;
        b.source  = BindingSource::GamepadButton;
        b.keys[0] = static_cast<uint32_t>(button);
        return b;
    }

    // Sticks drift at rest: the default dead zone is XInput's recommended
    // left-stick value (7849 / 32767). Triggers default to none.
    static InputBinding FromGamepadAxis(const GamepadAxis axis, const float deadZone = -1.f) {
        InputBinding b;
        b.source   = BindingSource::GamepadAxis;
        b.keys[0]  = static_cast<uint32_t>(axis);
        const bool stick = axis == GamepadAxis::LeftStick || axis == GamepadAxis::RightStick;
        b.deadZone = deadZone >= 0.f ? deadZone : (stick ? 0.24f : 0.f);
        return b;
    }
};

// ── IInput ─────────────────────────────────────────────────────────────────
// Contexts are action maps on a stack: the last one pushed is on top. A key
// or mouse input bound in a context hides that input from every context
// below it while the upper context is active (a Menu context on top of
// Gameplay takes Escape and the mouse; WASD still reaches Gameplay unless
// the Menu binds it too). Actions are global: the same action can be bound
// in several contexts.
struct IInput : IModule {
    virtual bool Init() = 0;

    // ── Setup (host / bindings loader) ─────────────────────────────────────
    // Returns InputAction(name). Defining the same name again changes its
    // type; a different name with the same hash is refused (INVALID_ACTION).
    virtual ActionId  DefineAction(const char* name, ActionType type) = 0;
    virtual ContextId DefineContext(const char* name) = 0;
    // False for an unknown action or context
    virtual bool AddBinding(ContextId context, ActionId action, const InputBinding& binding) = 0;
    // Forgets every action, context, binding and the context stack (rebinding
    // reloads everything). Held keys stay held: they don't press again.
    virtual void ClearBindings() = 0;

    // ── Context stack ──────────────────────────────────────────────────────
    virtual bool PushContext(ContextId context) = 0; // false if unknown or already on the stack
    virtual void PopContext(ContextId context) = 0;  // removes it wherever it is
    virtual bool IsContextActive(ContextId context) const = 0;

    // ── Per frame (host) ───────────────────────────────────────────────────
    // Once per frame, with IPlatform::GetInputEvents after PollEvents.
    virtual void Update(const InputEvent* events, uint32_t count) = 0;

    // Disabled: every query returns nothing, and each action that was held
    // reports Released once. Enabling again ignores keys that are still held
    // from before until they are released — no surprise presses. Used for
    // editor focus (Step 5).
    virtual void SetEnabled(bool enabled) = 0;
    virtual bool IsEnabled() const = 0;

    // ── Gamepad ────────────────────────────────────────────────────────────
    // Update polls the pad itself. Inject replaces the real pad with this
    // state from the next Update on (tests, replays); nullptr goes back to
    // the real pad. The pad is ignored while the window doesn't have focus
    // (FocusLost .. FocusGained events): a game in the background must not
    // react to a controller.
    virtual void InjectGamepad(const GamepadState* state) = 0;
    virtual bool IsGamepadConnected() const = 0;
    // This frame's pad reading (raw: no dead zones, all zero without focus or
    // pad). Read even while input is disabled — the bindings editor's
    // press-to-bind uses it in Edit mode.
    virtual GamepadState GamepadReading() const = 0;

    // ── Queries (game code) ────────────────────────────────────────────────
    // Unknown actions answer false / 0.
    virtual bool  Pressed(ActionId action) const = 0;  // went down this frame
    virtual bool  Held(ActionId action) const = 0;     // down now
    virtual bool  Released(ActionId action) const = 0; // went up this frame
    virtual float Axis1D(ActionId action) const = 0;   // Button: 0 / 1; Axis2D: x
    virtual vec2  Axis2D(ActionId action) const = 0;   // Button / Axis1D: (value, 0)
};