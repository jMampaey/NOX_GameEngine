#pragma once

#include "i_module.hpp"
#include "i_platform.hpp"
#include "types.hpp"

#include <cstdint>
#include <cstring>

/// @file
/// Input module interface (engine.input): actions, bindings, contexts and gamepad.
///
/// Gameplay code asks about actions ("Jump", "Move"), never about keys. The
/// bindings that connect keys to actions are data (project settings), so they
/// change without rebuilding game.dll.
/// @code
/// const ActionId jump = InputAction("Jump");   // a hash: works in game.dll,
/// if (ctx.input->Pressed(jump)) ...            // survives hot reload
/// const vec2 move = ctx.input->Axis2D(InputAction("Move"));
/// @endcode
///
/// There is one snapshot per frame: the host calls IInput::Update once, after
/// IPlatform::PollEvents, and every query that frame reads the same state.
/// Read input in the game's Update (once per frame), never in a fixed physics
/// step. A step can run zero or several times per frame, so a press would be
/// missed or seen twice.

/// Identifies an input action; the hash of its name (see InputAction()).
using ActionId  = uint32_t;

/// Identifies an input context (action map); the hash of its name (see InputContext()).
using ContextId = uint32_t;

/// The invalid action. InputHash() never returns it for a non-empty name.
constexpr ActionId  INVALID_ACTION  = 0;

/// The invalid context. InputHash() never returns it for a non-empty name.
constexpr ContextId INVALID_CONTEXT = 0;

/// 32-bit FNV-1a hash of a name, used for action and context IDs.
///
/// Never returns 0 for a non-empty name: a name that would hash to 0 maps to 1.
/// @param name Null-terminated name.
/// @return The hash, or 0 for a null or empty name.
constexpr uint32_t InputHash(const char* name) {
    if (!name || !*name) return 0;
    uint32_t hash = 2166136261u;
    for (const char* c = name; *c; ++c) {
        hash ^= static_cast<uint8_t>(*c);
        hash *= 16777619u;
    }
    return hash == 0 ? 1u : hash;
}

/// Returns the ActionId for an action name.
/// @param name Action name, e.g. "Jump".
/// @return The action's ID; INVALID_ACTION for a null or empty name.
constexpr ActionId  InputAction(const char* name) { return InputHash(name); }

/// Returns the ContextId for a context name.
/// @param name Context name, e.g. "Gameplay".
/// @return The context's ID; INVALID_CONTEXT for a null or empty name.
constexpr ContextId InputContext(const char* name) { return InputHash(name); }

/// X-macro listing every gamepad button, used for both the GamepadButton enum and the names.
///
/// One pad is supported: the first connected XInput controller (Xbox pads;
/// PlayStation pads through Steam Input / DS4Windows). The names are what
/// bindings are saved as, so renaming an entry breaks saved bindings.
/// @param BUTTON Macro applied to each button name.
#define NOX_GAMEPAD_BUTTONS(BUTTON)                                                 \
    BUTTON(A) BUTTON(B) BUTTON(X) BUTTON(Y)                                         \
    BUTTON(LeftShoulder) BUTTON(RightShoulder) BUTTON(Back) BUTTON(Start)           \
    BUTTON(LeftStickPress) BUTTON(RightStickPress)                                  \
    BUTTON(DpadUp) BUTTON(DpadDown) BUTTON(DpadLeft) BUTTON(DpadRight)              \
    BUTTON(LeftTrigger) BUTTON(RightTrigger)

/// Gamepad buttons. The values are generated from #NOX_GAMEPAD_BUTTONS; see there for the full list.
///
/// LeftTrigger and RightTrigger are derived by engine.input from the trigger values.
enum class GamepadButton : uint32_t {
#define NOX_GAMEPAD_BUTTON_ENUM(name) name,
    NOX_GAMEPAD_BUTTONS(NOX_GAMEPAD_BUTTON_ENUM)
#undef NOX_GAMEPAD_BUTTON_ENUM
    Count ///< Number of buttons; not a valid button.
};

/// Gamepad analog inputs.
enum class GamepadAxis : uint32_t {
    LeftStick,    ///< 2D, each axis -1..1, +y = pushed up.
    RightStick,   ///< 2D, each axis -1..1, +y = pushed up.
    LeftTrigger,  ///< 0..1.
    RightTrigger, ///< 0..1.
    Count         ///< Number of axes; not a valid axis.
};

/// Returns the name of a gamepad button, e.g. "A" or "LeftShoulder".
/// @param button Button to name.
/// @return The name, or nullptr for GamepadButton::Count or an out-of-range value.
inline const char* GamepadButtonName(const GamepadButton button) {
    static constexpr const char* kNames[] = {
#define NOX_GAMEPAD_BUTTON_NAME(name) #name,
        NOX_GAMEPAD_BUTTONS(NOX_GAMEPAD_BUTTON_NAME)
#undef NOX_GAMEPAD_BUTTON_NAME
    };
    const auto index = static_cast<uint32_t>(button);
    return index < static_cast<uint32_t>(GamepadButton::Count) ? kNames[index] : nullptr;
}

/// Looks up a gamepad button by name (exact, case-sensitive).
/// @param name     Name to look up.
/// @param[out] out Receives the button on success; untouched on failure.
/// @return False if @p name or @p out is null or no button has that name.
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

/// Returns the name of a gamepad axis, e.g. "LeftStick".
/// @param axis Axis to name.
/// @return The name, or nullptr for GamepadAxis::Count or an out-of-range value.
inline const char* GamepadAxisName(const GamepadAxis axis) {
    switch (axis) {
        case GamepadAxis::LeftStick:    return "LeftStick";
        case GamepadAxis::RightStick:   return "RightStick";
        case GamepadAxis::LeftTrigger:  return "LeftTrigger";
        case GamepadAxis::RightTrigger: return "RightTrigger";
        default:                        return nullptr;
    }
}

/// Looks up a gamepad axis by name (exact, case-sensitive).
/// @param name     Name to look up.
/// @param[out] out Receives the axis on success; untouched on failure.
/// @return False if @p name or @p out is null or no axis has that name.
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

/// One reading of the gamepad.
///
/// Values are raw: dead zones belong to the bindings.
struct GamepadState {
    bool     connected    = false; ///< True if a pad is connected.
    /// Held buttons, one bit per button: `1 << GamepadButton`. The trigger
    /// buttons are derived by engine.input from the trigger values, so a
    /// source doesn't have to set them.
    uint32_t buttons      = 0;
    vec2     leftStick;            ///< Each axis -1..1, +y = pushed up.
    vec2     rightStick;           ///< Each axis -1..1, +y = pushed up.
    float    leftTrigger  = 0.f;   ///< 0..1.
    float    rightTrigger = 0.f;   ///< 0..1.
};

/// What kind of value an action produces.
enum class ActionType : uint8_t {
    Button, ///< Pressed / Held / Released. Analog bindings count as held past 0.5.
    Axis1D, ///< A float (IInput::Axis1D). Keys give -1 / 0 / +1.
    Axis2D, ///< A vec2 (IInput::Axis2D).
};

/// Where an InputBinding reads from, and how InputBinding::keys is used.
///
/// Appending is fine; the numeric values aren't saved.
enum class BindingSource : uint8_t {
    Key,           ///< `keys[0]` = KeyCode. Gives x = 0 or 1.
    MouseButton,   ///< `keys[0]` = MouseButton. Gives x = 0 or 1.
    KeyAxis1D,     ///< `keys[0]` = negative, `keys[1]` = positive. Gives x = -1..1.
    KeyAxis2D,     ///< `keys[0..3]` = up, down, left, right. Gives (right - left, up - down).
    MouseDelta,    ///< Raw mouse movement this frame, in counts. Gives (dx, dy), +y = mouse moved down.
    MouseWheel,    ///< Wheel notches this frame. Gives x = vertical (+ away from user), y = horizontal.
    GamepadButton, ///< `keys[0]` = GamepadButton. Gives x = 0 or 1.
    GamepadAxis,   ///< `keys[0]` = GamepadAxis. Gives stick (x, y) or trigger x = 0..1.
};

/// Modifier flags for InputBinding::flags.
enum BindingFlags : uint8_t {
    BindingFlag_None      = 0,      ///< No modifiers.
    BindingFlag_InvertX   = 1 << 0, ///< Negate x.
    BindingFlag_InvertY   = 1 << 1, ///< Negate y.
    BindingFlag_Normalize = 1 << 2, ///< Cap the length at 1, so WASD diagonals aren't faster.
};

/// One way to drive an action.
///
/// Modifiers apply in this order: invert, scale, dead zone (radial, rescaled
/// so the output still starts at 0), normalize. Use the From* factories rather
/// than filling the fields by hand.
struct InputBinding {
    BindingSource source   = BindingSource::Key; ///< Where the binding reads from.
    uint32_t      keys[4]  = {};                 ///< KeyCode / MouseButton / gamepad values; see BindingSource.
    float         scale    = 1.f;                ///< Multiplier, e.g. sensitivity for MouseDelta.
    float         deadZone = 0.f;                ///< 0..1, applied to the value's length.
    uint8_t       flags    = BindingFlag_None;   ///< Combination of BindingFlags.

    /// Binding for a single key.
    /// @param key The key.
    /// @return A BindingSource::Key binding.
    static InputBinding FromKey(const KeyCode key) {
        InputBinding b;
        b.source  = BindingSource::Key;
        b.keys[0] = static_cast<uint32_t>(key);
        return b;
    }

    /// Binding for a mouse button.
    /// @param button The mouse button.
    /// @return A BindingSource::MouseButton binding.
    static InputBinding FromMouseButton(const MouseButton button) {
        InputBinding b;
        b.source  = BindingSource::MouseButton;
        b.keys[0] = static_cast<uint32_t>(button);
        return b;
    }

    /// Binding for a 1D axis driven by two keys.
    /// @param negative Key that gives -1.
    /// @param positive Key that gives +1.
    /// @return A BindingSource::KeyAxis1D binding.
    static InputBinding FromKeyAxis(const KeyCode negative, const KeyCode positive) {
        InputBinding b;
        b.source  = BindingSource::KeyAxis1D;
        b.keys[0] = static_cast<uint32_t>(negative);
        b.keys[1] = static_cast<uint32_t>(positive);
        return b;
    }

    /// Binding for a 2D axis driven by four keys, e.g. WASD.
    ///
    /// Normalized by default, so diagonals aren't faster.
    /// @param up    Key for +y.
    /// @param down  Key for -y.
    /// @param left  Key for -x.
    /// @param right Key for +x.
    /// @return A BindingSource::KeyAxis2D binding with BindingFlag_Normalize.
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

    /// Binding for raw mouse movement.
    /// @param sensitivity Multiplier applied to the movement (stored in #scale).
    /// @return A BindingSource::MouseDelta binding.
    static InputBinding FromMouseDelta(const float sensitivity = 1.f) {
        InputBinding b;
        b.source = BindingSource::MouseDelta;
        b.scale  = sensitivity;
        return b;
    }

    /// Binding for the mouse wheel.
    /// @return A BindingSource::MouseWheel binding.
    static InputBinding FromMouseWheel() {
        InputBinding b;
        b.source = BindingSource::MouseWheel;
        return b;
    }

    /// Binding for a gamepad button.
    /// @param button The gamepad button.
    /// @return A BindingSource::GamepadButton binding.
    static InputBinding FromGamepadButton(const GamepadButton button) {
        InputBinding b;
        b.source  = BindingSource::GamepadButton;
        b.keys[0] = static_cast<uint32_t>(button);
        return b;
    }

    /// Binding for a gamepad stick or trigger.
    ///
    /// Sticks drift at rest, so by default they get XInput's recommended
    /// left-stick dead zone (7849 / 32767, about 0.24). Triggers default to none.
    /// @param axis     The stick or trigger.
    /// @param deadZone Dead zone in 0..1, or negative for the default above.
    /// @return A BindingSource::GamepadAxis binding.
    static InputBinding FromGamepadAxis(const GamepadAxis axis, const float deadZone = -1.f) {
        InputBinding b;
        b.source   = BindingSource::GamepadAxis;
        b.keys[0]  = static_cast<uint32_t>(axis);
        const bool stick = axis == GamepadAxis::LeftStick || axis == GamepadAxis::RightStick;
        b.deadZone = deadZone >= 0.f ? deadZone : (stick ? 0.24f : 0.f);
        return b;
    }
};

/// Action-based input: actions, bindings, a context stack and the gamepad.
///
/// Implemented by engine.input.
///
/// Contexts are action maps on a stack; the last one pushed is on top. A key
/// or mouse input bound in a context hides that input from every context
/// below it while the upper context is active. For example, a Menu context on
/// top of Gameplay takes Escape and the mouse, while WASD still reaches
/// Gameplay unless the Menu binds it too. Actions are global: the same action
/// can be bound in several contexts.
struct IInput : IModule {
    /// Initialises the module.
    /// @return False if initialisation failed.
    virtual bool Init() = 0;

    /// @name Setup
    /// Used by the host and the bindings loader.
    /// @{

    /// Defines an action, or changes the type of an existing one.
    /// @param name Action name.
    /// @param type Kind of value the action produces.
    /// @return InputAction(@p name), or INVALID_ACTION if a different name
    ///         with the same hash is already defined.
    virtual ActionId  DefineAction(const char* name, ActionType type) = 0;

    /// Defines a context (action map).
    /// @param name Context name.
    /// @return InputContext(@p name).
    virtual ContextId DefineContext(const char* name) = 0;

    /// Binds an input to an action within a context.
    /// @param context Context the binding belongs to.
    /// @param action  Action the binding drives.
    /// @param binding The input.
    /// @return False for an unknown action or context.
    virtual bool AddBinding(ContextId context, ActionId action, const InputBinding& binding) = 0;

    /// Forgets every action, context, binding and the context stack.
    ///
    /// Used when rebinding reloads everything. Held keys stay held, so they
    /// don't register as a new press.
    virtual void ClearBindings() = 0;

    /// @}

    /// @name Context stack
    /// @{

    /// Pushes a context on top of the stack.
    /// @param context Context to activate.
    /// @return False if the context is unknown or already on the stack.
    virtual bool PushContext(ContextId context) = 0;

    /// Removes a context from the stack, wherever it is.
    /// @param context Context to deactivate.
    virtual void PopContext(ContextId context) = 0;

    /// Returns whether a context is on the stack.
    /// @param context Context to check.
    /// @return True if the context is active.
    virtual bool IsContextActive(ContextId context) const = 0;

    /// @}

    /// @name Per frame
    /// Called by the host.
    /// @{

    /// Builds this frame's input snapshot and polls the gamepad.
    ///
    /// Call once per frame, after IPlatform::PollEvents, with the events
    /// from IPlatform::GetInputEvents.
    /// @param events Array of @p count events.
    /// @param count  Number of events.
    virtual void Update(const InputEvent* events, uint32_t count) = 0;

    /// Enables or disables all action queries.
    ///
    /// While disabled, every query returns nothing, and each action that was
    /// held reports Released once. When enabled again, keys still held from
    /// before are ignored until released, so there are no surprise presses.
    /// Used for editor focus.
    /// @param enabled New state.
    virtual void SetEnabled(bool enabled) = 0;

    /// Returns whether action queries are enabled.
    /// @return True if enabled.
    virtual bool IsEnabled() const = 0;

    /// @}

    /// @name Gamepad
    /// Update() polls the pad itself. The pad is ignored while the window
    /// doesn't have focus (between FocusLost and FocusGained events), so a
    /// game in the background doesn't react to a controller.
    /// @{

    /// Replaces the real pad with a fixed state, from the next Update() on.
    ///
    /// Used for tests and replays.
    /// @param state State to use, or nullptr to go back to the real pad.
    virtual void InjectGamepad(const GamepadState* state) = 0;

    /// Returns whether a gamepad is connected.
    /// @return True if a pad (real or injected) is connected.
    virtual bool IsGamepadConnected() const = 0;

    /// Returns this frame's raw pad reading.
    ///
    /// No dead zones; all zero without focus or without a pad. Works even
    /// while input is disabled: the bindings editor's press-to-bind uses it
    /// in Edit mode.
    /// @return The pad state.
    virtual GamepadState GamepadReading() const = 0;

    /// @}

    /// @name Queries
    /// Used by game code. Unknown actions answer false or 0.
    /// @{

    /// Returns whether an action went down this frame.
    /// @param action Action to check.
    /// @return True on the frame of the press.
    virtual bool  Pressed(ActionId action) const = 0;

    /// Returns whether an action is down now.
    /// @param action Action to check.
    /// @return True while held.
    virtual bool  Held(ActionId action) const = 0;

    /// Returns whether an action went up this frame.
    /// @param action Action to check.
    /// @return True on the frame of the release.
    virtual bool  Released(ActionId action) const = 0;

    /// Returns an action's value as a float.
    /// @param action Action to read.
    /// @return For Axis1D, the value. For Button, 0 or 1. For Axis2D, the x component.
    virtual float Axis1D(ActionId action) const = 0;

    /// Returns an action's value as a vec2.
    /// @param action Action to read.
    /// @return For Axis2D, the value. For Button and Axis1D, (value, 0).
    virtual vec2  Axis2D(ActionId action) const = 0;

    /// @}
};