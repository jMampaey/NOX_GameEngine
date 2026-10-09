#pragma once

#include "i_input.hpp"

#include <string>
#include <vector>

// ── Input bindings as text (Phase 28, Step 4) ──────────────────────────────
//
// The project's actions and their bindings live in project settings
// (settings.Project.Input, saved in project.noxproject) as one line of text,
// so they ride on the settings system: saved, reverted, undone and packaged
// like every other project setting, and changed without rebuilding game.dll.
//
//   Move: Axis2D = Keys(W, S, A, D), PadAxis(LeftStick);
//   Jump: Button = Key(Space), Pad(A)
//
//   action  := Name ":" Button | Axis1D | Axis2D "=" binding ("," binding)*
//   actions are separated by ";", whitespace and line breaks are ignored
//
//   Key(K)                 one key                          (KeyCode name)
//   KeyAxis(Neg, Pos)      two keys, -1..1
//   Keys(Up, Down, Left, Right)   four keys, 2D, diagonals normalized
//   Mouse(Button)          Left, Right, Middle, X1, X2
//   MouseDelta(scale)      raw mouse movement; scale is optional (1)
//   Wheel()                mouse wheel notches
//   Pad(Button)            gamepad button              (GamepadButton name)
//   PadAxis(Axis, zone)    LeftStick, RightStick, LeftTrigger, RightTrigger;
//                          dead zone optional (sticks 0.24, triggers 0)
//
//   Extra arguments, any binding: InvertX, InvertY, Normalize, Raw (no
//   normalize), Scale=<n>, DeadZone=<n>
//
// Every action goes into one context, "Gameplay", which Apply pushes. A part
// that can't be read is skipped with a warning; the rest still works.
//
// Part of engine.systems.objects (editor, tests, game.exe).

namespace InputBindings {

    constexpr const char* kGameplayContext = "Gameplay";

    struct Action {
        std::string               name;
        ActionType                type = ActionType::Button;
        std::vector<InputBinding> bindings;
    };

    struct Set {
        std::vector<Action> actions;
    };

    // Reads text into *out (cleared first). Returns false if anything was
    // skipped; *warnings (optional) says what and why.
    bool Parse(const char* text, Set* out, std::vector<std::string>* warnings = nullptr);

    // The canonical text for a set — Parse(Format(set)) gives the same set
    std::string Format(const Set& set);

    // Replaces everything in input with the set, in the Gameplay context, and
    // pushes that context. Returns the number of actions defined.
    uint32_t Apply(const Set& set, IInput* input);

    // One binding / name as text, for messages and the bindings editor
    std::string FormatBinding(const InputBinding& binding);
    const char* TypeName(ActionType type);

} // namespace InputBindings

// The project's default bindings — what a new project starts with.
// Run (Phase 29): held while moving to run instead of walk.
// Look / LookStick (Phase 29): split, because the mouse gives a delta per
// frame and the stick a rate (-1..1) — the follow camera scales them differently.
#define NOX_DEFAULT_INPUT_BINDINGS                                                                   \
    "Move: Axis2D = Keys(W, S, A, D), PadAxis(LeftStick); "                                          \
    "Look: Axis2D = MouseDelta(); "                                                                   \
    "LookStick: Axis2D = PadAxis(RightStick); "                                                       \
    "Jump: Button = Key(Space), Pad(A); "                                                            \
    "Run: Button = Key(Shift), Pad(LeftStickPress); "                                                \
    "Attack: Button = Mouse(Left), Pad(X)"