#include "input_bindings.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace InputBindings {

namespace {

// ── Small text helpers ─────────────────────────────────────────────────────

std::string_view Trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

bool EqualsNoCase(const std::string_view a, const char* b) {
    const size_t length = std::strlen(b);
    if (a.size() != length) return false;
    for (size_t i = 0; i < length; ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

// Splits on `separator` outside parentheses
std::vector<std::string_view> SplitTopLevel(const std::string_view text, const char separator) {
    std::vector<std::string_view> parts;
    int    depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '(') ++depth;
        else if (c == ')' && depth > 0) --depth;
        else if (c == separator && depth == 0) {
            parts.push_back(text.substr(start, i - start));
            start = i + 1;
        }
    }
    parts.push_back(text.substr(start));
    return parts;
}

bool ParseNumber(const std::string_view text, float* out) {
    const std::string copy(text);
    if (copy.empty()) return false;
    char*       end   = nullptr;
    const float value = std::strtof(copy.c_str(), &end);
    if (end == copy.c_str() || *end != '\0' || !std::isfinite(value)) return false;
    *out = value;
    return true;
}

std::string FormatNumber(const float value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%g", static_cast<double>(value));
    return text;
}

// ── Names ──────────────────────────────────────────────────────────────────

constexpr const char* kMouseButtonNames[] = {"Left", "Right", "Middle", "X1", "X2"};
static_assert(sizeof(kMouseButtonNames) / sizeof(kMouseButtonNames[0]) == static_cast<size_t>(MouseButton::Count));

bool KeyFromText(const std::string_view text, uint32_t* out) {
    const std::string name(text);
    KeyCode           key;
    if (!KeyCodeFromName(name.c_str(), &key)) return false;
    *out = static_cast<uint32_t>(key);
    return true;
}

bool MouseButtonFromText(const std::string_view text, uint32_t* out) {
    for (uint32_t i = 0; i < static_cast<uint32_t>(MouseButton::Count); ++i) {
        if (text == kMouseButtonNames[i]) {
            *out = i;
            return true;
        }
    }
    return false;
}

bool PadButtonFromText(const std::string_view text, uint32_t* out) {
    const std::string name(text);
    GamepadButton     button;
    if (!GamepadButtonFromName(name.c_str(), &button)) return false;
    *out = static_cast<uint32_t>(button);
    return true;
}

bool PadAxisFromText(const std::string_view text, uint32_t* out) {
    const std::string name(text);
    GamepadAxis       axis;
    if (!GamepadAxisFromName(name.c_str(), &axis)) return false;
    *out = static_cast<uint32_t>(axis);
    return true;
}

const char* KeyText(const uint32_t code) {
    const char* name = KeyCodeName(static_cast<KeyCode>(code));
    return name ? name : "?";
}

const char* MouseButtonText(const uint32_t code) {
    return code < static_cast<uint32_t>(MouseButton::Count) ? kMouseButtonNames[code] : "?";
}

const char* PadButtonText(const uint32_t code) {
    const char* name = GamepadButtonName(static_cast<GamepadButton>(code));
    return name ? name : "?";
}

const char* PadAxisText(const uint32_t code) {
    const char* name = GamepadAxisName(static_cast<GamepadAxis>(code));
    return name ? name : "?";
}

bool IsStick(const uint32_t axis) {
    return axis == static_cast<uint32_t>(GamepadAxis::LeftStick) || axis == static_cast<uint32_t>(GamepadAxis::RightStick);
}

// ── One binding ────────────────────────────────────────────────────────────

struct Function {
    const char*   name;
    BindingSource source;
    uint32_t      required; // names before the optional arguments
};

constexpr Function kFunctions[] = {
    {"Key", BindingSource::Key, 1},
    {"KeyAxis", BindingSource::KeyAxis1D, 2},
    {"Keys", BindingSource::KeyAxis2D, 4},
    {"Mouse", BindingSource::MouseButton, 1},
    {"MouseDelta", BindingSource::MouseDelta, 0},
    {"Wheel", BindingSource::MouseWheel, 0},
    {"Pad", BindingSource::GamepadButton, 1},
    {"PadAxis", BindingSource::GamepadAxis, 1},
};

bool ParseBinding(const std::string_view text, InputBinding* out, std::string* error) {
    const size_t open  = text.find('(');
    const size_t close = text.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open ||
        !Trim(text.substr(close + 1)).empty()) {
        *error = "expected Name(...)";
        return false;
    }

    const std::string_view name     = Trim(text.substr(0, open));
    const Function*        function = nullptr;
    for (const Function& f : kFunctions)
        if (name == f.name) function = &f;
    if (!function) {
        *error = "unknown binding '" + std::string(name) + "'";
        return false;
    }

    std::vector<std::string_view> args;
    const std::string_view        inside = Trim(text.substr(open + 1, close - open - 1));
    if (!inside.empty())
        for (const std::string_view arg : SplitTopLevel(inside, ',')) args.push_back(Trim(arg));

    if (args.size() < function->required) {
        *error = std::string(function->name) + " needs " + std::to_string(function->required) + " argument(s)";
        return false;
    }

    InputBinding binding;
    binding.source = function->source;

    // Required names
    for (uint32_t i = 0; i < function->required; ++i) {
        bool ok = false;
        switch (function->source) {
            case BindingSource::Key:
            case BindingSource::KeyAxis1D:
            case BindingSource::KeyAxis2D:     ok = KeyFromText(args[i], &binding.keys[i]); break;
            case BindingSource::MouseButton:   ok = MouseButtonFromText(args[i], &binding.keys[i]); break;
            case BindingSource::GamepadButton: ok = PadButtonFromText(args[i], &binding.keys[i]); break;
            case BindingSource::GamepadAxis:   ok = PadAxisFromText(args[i], &binding.keys[i]); break;
            default: break;
        }
        if (!ok) {
            *error = "'" + std::string(args[i]) + "' is not a valid name for " + function->name;
            return false;
        }
    }

    // Defaults that depend on the source
    if (function->source == BindingSource::KeyAxis2D) binding.flags |= BindingFlag_Normalize;
    if (function->source == BindingSource::GamepadAxis && IsStick(binding.keys[0])) binding.deadZone = 0.24f;

    // Optional arguments
    bool positionalUsed = false;
    for (size_t i = function->required; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        float                  number = 0.f;

        if (EqualsNoCase(arg, "InvertX")) binding.flags |= BindingFlag_InvertX;
        else if (EqualsNoCase(arg, "InvertY")) binding.flags |= BindingFlag_InvertY;
        else if (EqualsNoCase(arg, "Normalize")) binding.flags |= BindingFlag_Normalize;
        else if (EqualsNoCase(arg, "Raw")) binding.flags &= static_cast<uint8_t>(~BindingFlag_Normalize);
        else if (const size_t equals = arg.find('='); equals != std::string_view::npos) {
            const std::string_view key = Trim(arg.substr(0, equals));
            if (!ParseNumber(Trim(arg.substr(equals + 1)), &number)) {
                *error = "'" + std::string(arg) + "': not a number";
                return false;
            }
            if (EqualsNoCase(key, "Scale")) binding.scale = number;
            else if (EqualsNoCase(key, "DeadZone")) binding.deadZone = number;
            else {
                *error = "unknown argument '" + std::string(key) + "'";
                return false;
            }
        } else if (!positionalUsed && ParseNumber(arg, &number) &&
                   (function->source == BindingSource::MouseDelta || function->source == BindingSource::GamepadAxis)) {
            // MouseDelta(scale), PadAxis(axis, deadZone)
            positionalUsed = true;
            if (function->source == BindingSource::MouseDelta) binding.scale = number;
            else binding.deadZone = number;
        } else {
            *error = "unexpected argument '" + std::string(arg) + "'";
            return false;
        }
    }

    if (binding.deadZone < 0.f || binding.deadZone >= 1.f) {
        *error = "the dead zone must be at least 0 and less than 1";
        return false;
    }
    *out = binding;
    return true;
}

} // namespace

// ── Public ─────────────────────────────────────────────────────────────────

const char* TypeName(const ActionType type) {
    switch (type) {
        case ActionType::Button: return "Button";
        case ActionType::Axis1D: return "Axis1D";
        case ActionType::Axis2D: return "Axis2D";
    }
    return "?";
}

bool Parse(const char* text, Set* out, std::vector<std::string>* warnings) {
    out->actions.clear();
    if (!text) return true;

    bool       clean = true;
    const auto warn  = [&](const std::string& message) {
        clean = false;
        if (warnings) warnings->push_back(message);
    };

    for (const std::string_view rawAction : SplitTopLevel(text, ';')) {
        const std::string_view entry = Trim(rawAction);
        if (entry.empty()) continue; // trailing ';' or blank

        const size_t colon  = entry.find(':');
        const size_t equals = entry.find('=');
        if (colon == std::string_view::npos || equals == std::string_view::npos || equals < colon) {
            warn("'" + std::string(entry) + "': expected Name: Type = bindings");
            continue;
        }

        Action action;
        action.name = std::string(Trim(entry.substr(0, colon)));
        const std::string_view type = Trim(entry.substr(colon + 1, equals - colon - 1));

        if (action.name.empty() || action.name.size() > 63 ||
            action.name.find_first_of("(),=") != std::string::npos) {
            warn("'" + action.name + "': not a valid action name (1 to 63 characters, no ( ) , =)");
            continue;
        }
        if (type == "Button") action.type = ActionType::Button;
        else if (type == "Axis1D") action.type = ActionType::Axis1D;
        else if (type == "Axis2D") action.type = ActionType::Axis2D;
        else {
            warn(action.name + ": unknown type '" + std::string(type) + "' (Button, Axis1D or Axis2D)");
            continue;
        }

        bool duplicate = false;
        for (const Action& existing : out->actions) duplicate |= existing.name == action.name;
        if (duplicate) {
            warn(action.name + ": defined twice - the first one is used");
            continue;
        }

        const std::string_view list = Trim(entry.substr(equals + 1));
        if (!list.empty()) {
            for (const std::string_view rawBinding : SplitTopLevel(list, ',')) {
                InputBinding binding;
                std::string  error;
                if (ParseBinding(Trim(rawBinding), &binding, &error)) action.bindings.push_back(binding);
                else warn(action.name + ": " + error + " - binding skipped");
            }
        }
        out->actions.push_back(std::move(action));
    }
    return clean;
}

std::string FormatBinding(const InputBinding& b) {
    // What Parse gives without extra arguments: only differences are written
    std::string text;
    float defaultDeadZone = 0.f;
    bool  defaultNormalize = false;
    bool  positionalScale  = false;
    bool  positionalZone   = false;

    switch (b.source) {
        case BindingSource::Key:
            text = std::string("Key(") + KeyText(b.keys[0]);
            break;
        case BindingSource::KeyAxis1D:
            text = std::string("KeyAxis(") + KeyText(b.keys[0]) + ", " + KeyText(b.keys[1]);
            break;
        case BindingSource::KeyAxis2D:
            text = std::string("Keys(") + KeyText(b.keys[0]) + ", " + KeyText(b.keys[1]) + ", " + KeyText(b.keys[2]) +
                   ", " + KeyText(b.keys[3]);
            defaultNormalize = true;
            break;
        case BindingSource::MouseButton:
            text = std::string("Mouse(") + MouseButtonText(b.keys[0]);
            break;
        case BindingSource::MouseDelta:
            text = "MouseDelta(";
            if (b.scale != 1.f) {
                text += FormatNumber(b.scale);
                positionalScale = true;
            }
            break;
        case BindingSource::MouseWheel:
            text = "Wheel(";
            break;
        case BindingSource::GamepadButton:
            text = std::string("Pad(") + PadButtonText(b.keys[0]);
            break;
        case BindingSource::GamepadAxis:
            text            = std::string("PadAxis(") + PadAxisText(b.keys[0]);
            defaultDeadZone = IsStick(b.keys[0]) ? 0.24f : 0.f;
            if (b.deadZone != defaultDeadZone) {
                text += ", " + FormatNumber(b.deadZone);
                positionalZone = true;
            }
            break;
        default:
            text = "Key(?";
            break;
    }

    const auto add = [&](const std::string& arg) {
        if (text.back() != '(') text += ", ";
        text += arg;
    };
    if (b.flags & BindingFlag_InvertX) add("InvertX");
    if (b.flags & BindingFlag_InvertY) add("InvertY");
    const bool normalize = (b.flags & BindingFlag_Normalize) != 0;
    if (normalize && !defaultNormalize) add("Normalize");
    if (!normalize && defaultNormalize) add("Raw");
    if (!positionalScale && b.scale != 1.f) add("Scale=" + FormatNumber(b.scale));
    if (!positionalZone && b.deadZone != defaultDeadZone) add("DeadZone=" + FormatNumber(b.deadZone));

    return text + ")";
}

std::string Format(const Set& set) {
    std::string text;
    for (const Action& action : set.actions) {
        if (!text.empty()) text += "; ";
        text += action.name + ": " + TypeName(action.type) + " =";
        for (size_t i = 0; i < action.bindings.size(); ++i) {
            text += i == 0 ? " " : ", ";
            text += FormatBinding(action.bindings[i]);
        }
    }
    return text;
}

uint32_t Apply(const Set& set, IInput* input) {
    if (!input) return 0;
    input->ClearBindings();

    const ContextId gameplay = input->DefineContext(kGameplayContext);
    uint32_t        defined  = 0;
    for (const Action& action : set.actions) {
        const ActionId id = input->DefineAction(action.name.c_str(), action.type);
        if (id == INVALID_ACTION) continue; // logged by engine.input (hash collision)
        ++defined;
        for (const InputBinding& binding : action.bindings) input->AddBinding(gameplay, id, binding);
    }
    input->PushContext(gameplay);
    return defined;
}

} // namespace InputBindings