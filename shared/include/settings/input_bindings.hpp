#pragma once

#include "i_input.hpp"

#include <string>
#include <vector>

/// @file
/// Input bindings as text: the format stored in project settings, and the parser.
///
/// The project's actions and bindings live in project settings
/// (settings.Project.Input, saved in project.noxproject) as text. They ride
/// on the settings system, so they are saved, reverted, undone and packaged
/// like every other project setting, and change without rebuilding game.dll.
///
/// ## Format
/// @code
/// Move: Axis2D = Keys(W, S, A, D), PadAxis(LeftStick);
/// Jump: Button = Key(Space), Pad(A)
/// @endcode
/// - `action := Name ":" (Button | Axis1D | Axis2D) "=" binding ("," binding)*`
/// - Actions are separated by `;`. Whitespace and line breaks are ignored.
///
/// | Binding                        | Meaning |
/// |--------------------------------|---------|
/// | `Key(K)`                       | One key (KeyCode name) |
/// | `KeyAxis(Neg, Pos)`            | Two keys, -1..1 |
/// | `Keys(Up, Down, Left, Right)`  | Four keys, 2D, diagonals normalized |
/// | `Mouse(Button)`                | Left, Right, Middle, X1, X2 |
/// | `MouseDelta(scale)`            | Raw mouse movement; scale is optional (1) |
/// | `Wheel()`                      | Mouse wheel notches |
/// | `Pad(Button)`                  | Gamepad button (GamepadButton name) |
/// | `PadAxis(Axis, zone)`          | LeftStick, RightStick, LeftTrigger, RightTrigger; dead zone optional (sticks 0.24, triggers 0) |
///
/// Extra arguments for any binding: `InvertX`, `InvertY`, `Normalize`, `Raw`
/// (no normalize), `Scale=<n>`, `DeadZone=<n>`.
///
/// Every action goes into one context, "Gameplay", which Apply pushes. A part
/// that can't be read is skipped with a warning; the rest still works.
///
/// Part of engine.systems.objects (editor, tests, game.exe).

/// Parsing, formatting and applying input bindings text.
namespace InputBindings {

    /// Name of the context every action is defined in.
    constexpr const char* kGameplayContext = "Gameplay";

    /// One action and its bindings.
    struct Action {
        std::string               name;                       ///< Action name, e.g. "Jump".
        ActionType                type = ActionType::Button;  ///< Kind of value it produces.
        std::vector<InputBinding> bindings;                   ///< Every way to drive it.
    };

    /// A parsed bindings text.
    struct Set {
        std::vector<Action> actions; ///< The actions, in text order.
    };

    /// Parses bindings text.
    /// @param text     The text.
    /// @param[out] out Receives the actions; cleared first.
    /// @param[out] warnings Optional; receives what was skipped and why.
    /// @return False if anything was skipped.
    bool Parse(const char* text, Set* out, std::vector<std::string>* warnings = nullptr);

    /// Writes the canonical text for a set. `Parse(Format(set))` gives the same set.
    /// @param set The set.
    /// @return The text.
    std::string Format(const Set& set);

    /// Replaces everything in the input module with the set, in the Gameplay context, and pushes that context.
    /// @param set   The set.
    /// @param input Input module to configure.
    /// @return Number of actions defined.
    uint32_t Apply(const Set& set, IInput* input);

    /// Writes one binding as text, for messages and the bindings editor.
    /// @param binding The binding.
    /// @return The text, e.g. "Key(Space)".
    std::string FormatBinding(const InputBinding& binding);

    /// Returns an action type's name as used in the text.
    /// @param type The type.
    /// @return "Button", "Axis1D" or "Axis2D".
    const char* TypeName(ActionType type);

} // namespace InputBindings

/// The default bindings a new project starts with.
///
/// - Run is held while moving to run instead of walk.
/// - Look and LookStick are separate actions: the mouse gives a delta per
///   frame while the stick gives a rate (-1..1), so the follow camera scales
///   them differently.
#define NOX_DEFAULT_INPUT_BINDINGS                                                                   \
    "Move: Axis2D = Keys(W, S, A, D), PadAxis(LeftStick); "                                          \
    "Look: Axis2D = MouseDelta(); "                                                                   \
    "LookStick: Axis2D = PadAxis(RightStick); "                                                       \
    "Jump: Button = Key(Space), Pad(A); "                                                            \
    "Run: Button = Key(Shift), Pad(LeftStickPress); "                                                \
    "Attack: Button = Mouse(Left), Pad(X)"