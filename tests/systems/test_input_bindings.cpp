#include <doctest/doctest.h>
#include "input_bindings.hpp"
#include "module_loader.hpp"
#include "project_settings.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// ── Input bindings as text (Phase 28, Step 4) ──────────────────────────────
// Parsing and writing settings.Project.Input, and applying it to the real
// engine.input.dll.

namespace {

using InputBindings::Action;
using InputBindings::Set;

const Action* FindAction(const Set& set, const char* name) {
    for (const Action& action : set.actions)
        if (action.name == name) return &action;
    return nullptr;
}

uint32_t Code(const KeyCode key) { return static_cast<uint32_t>(key); }

bool SameBinding(const InputBinding& a, const InputBinding& b) {
    return a.source == b.source && std::memcmp(a.keys, b.keys, sizeof(a.keys)) == 0 && a.scale == b.scale &&
           a.deadZone == b.deadZone && a.flags == b.flags;
}

bool SameSet(const Set& a, const Set& b) {
    if (a.actions.size() != b.actions.size()) return false;
    for (size_t i = 0; i < a.actions.size(); ++i) {
        const Action& x = a.actions[i];
        const Action& y = b.actions[i];
        if (x.name != y.name || x.type != y.type || x.bindings.size() != y.bindings.size()) return false;
        for (size_t j = 0; j < x.bindings.size(); ++j)
            if (!SameBinding(x.bindings[j], y.bindings[j])) return false;
    }
    return true;
}

struct InputDll {
    ScopedModule<IInput> mod;
    IInput*              input = nullptr;

    InputDll() {
        REQUIRE(mod.Load("engine.input.dll", "CreateInput", "DestroyInput"));
        input = mod.Create();
        REQUIRE(input != nullptr);
        REQUIRE(input->Init());
        const GamepadState noPad;
        input->InjectGamepad(&noPad); // never the real controller
    }

    ~InputDll() {
        input->Shutdown();
        mod.Destroy(input);
    }

    void Frame(const std::vector<InputEvent>& events = {}) const {
        input->Update(events.empty() ? nullptr : events.data(), static_cast<uint32_t>(events.size()));
    }
};

InputEvent Down(const KeyCode key) { return {InputEventType::KeyDown, Code(key)}; }

// Move, Look, LookStick, Jump, Run (Phase 29), Attack
constexpr size_t kDefaultActionCount = 6;

} // namespace

TEST_SUITE("InputBindings - parse") {
    TEST_CASE("The default bindings parse cleanly") {
        Set                      set;
        std::vector<std::string> warnings;
        CHECK(InputBindings::Parse(NOX_DEFAULT_INPUT_BINDINGS, &set, &warnings));
        CHECK(warnings.empty());
        REQUIRE(set.actions.size() == kDefaultActionCount);

        const Action* move = FindAction(set, "Move");
        REQUIRE(move != nullptr);
        CHECK(move->type == ActionType::Axis2D);
        REQUIRE(move->bindings.size() == 2);
        CHECK(move->bindings[0].source == BindingSource::KeyAxis2D);
        CHECK(move->bindings[0].keys[0] == Code(KeyCode::W));
        CHECK(move->bindings[0].keys[3] == Code(KeyCode::D));
        CHECK((move->bindings[0].flags & BindingFlag_Normalize) != 0);
        CHECK(move->bindings[1].source == BindingSource::GamepadAxis);
        CHECK(move->bindings[1].deadZone == doctest::Approx(0.24f)); // stick default

        const Action* jump = FindAction(set, "Jump");
        REQUIRE(jump != nullptr);
        CHECK(jump->type == ActionType::Button);
        CHECK(jump->bindings[0].keys[0] == Code(KeyCode::Space));
        CHECK(jump->bindings[1].keys[0] == static_cast<uint32_t>(GamepadButton::A));

        const Action* run = FindAction(set, "Run");
        REQUIRE(run != nullptr);
        CHECK(run->type == ActionType::Button);
        REQUIRE(run->bindings.size() == 2);
        CHECK(run->bindings[0].keys[0] == Code(KeyCode::Shift));
        CHECK(run->bindings[1].keys[0] == static_cast<uint32_t>(GamepadButton::LeftStickPress));

        CHECK(FindAction(set, "Look") != nullptr);
        CHECK(FindAction(set, "LookStick") != nullptr); // Phase 29: stick look is per second, mouse per frame
        CHECK(FindAction(set, "Attack") != nullptr);
    }

    TEST_CASE("The defaults fit in the setting") {
        CHECK(std::strlen(NOX_DEFAULT_INPUT_BINDINGS) < kProjectInputBindingsSize);
    }

    TEST_CASE("Every binding form and its arguments") {
        const char* text = "A: Axis1D = KeyAxis(Q, E), Wheel(InvertX), PadAxis(LeftTrigger, 0.1);"
                           "B: Axis2D = MouseDelta(0.5, InvertY), Keys(Up, Down, Left, Right, Raw),"
                           "            PadAxis(RightStick, DeadZone=0.3, Scale=2);"
                           "C: Button = Mouse(X2), Pad(RightShoulder), Key(F5, Normalize)";
        Set                      set;
        std::vector<std::string> warnings;
        CHECK(InputBindings::Parse(text, &set, &warnings));
        CHECK(warnings.empty());
        REQUIRE(set.actions.size() == 3);

        const Action& a = set.actions[0];
        REQUIRE(a.bindings.size() == 3);
        CHECK(a.bindings[0].source == BindingSource::KeyAxis1D);
        CHECK(a.bindings[1].flags == BindingFlag_InvertX);
        CHECK(a.bindings[2].deadZone == doctest::Approx(0.1f));

        const Action& b = set.actions[1];
        REQUIRE(b.bindings.size() == 3);
        CHECK(b.bindings[0].scale == doctest::Approx(0.5f));
        CHECK(b.bindings[0].flags == BindingFlag_InvertY);
        CHECK(b.bindings[1].flags == 0); // Raw: no normalize
        CHECK(b.bindings[2].deadZone == doctest::Approx(0.3f));
        CHECK(b.bindings[2].scale == doctest::Approx(2.f));

        const Action& c = set.actions[2];
        REQUIRE(c.bindings.size() == 3);
        CHECK(c.bindings[0].keys[0] == static_cast<uint32_t>(MouseButton::X2));
        CHECK(c.bindings[1].keys[0] == static_cast<uint32_t>(GamepadButton::RightShoulder));
        CHECK(c.bindings[2].flags == BindingFlag_Normalize);
    }

    TEST_CASE("Whitespace, line breaks and a trailing separator are fine") {
        Set set;
        CHECK(InputBindings::Parse("\n  Jump :Button=Key( Space ) ;\n\n", &set));
        REQUIRE(set.actions.size() == 1);
        CHECK(set.actions[0].name == "Jump");
        CHECK(set.actions[0].bindings.size() == 1);
    }

    TEST_CASE("An action without bindings is kept") {
        Set set;
        CHECK(InputBindings::Parse("Dodge: Button =", &set));
        REQUIRE(set.actions.size() == 1);
        CHECK(set.actions[0].bindings.empty());
    }

    TEST_CASE("A bad binding is skipped - the rest of the action still works") {
        Set                      set;
        std::vector<std::string> warnings;
        CHECK_FALSE(InputBindings::Parse("Jump: Button = Key(Spacebar), Key(Space), Joystick(1)", &set, &warnings));
        CHECK(warnings.size() == 2);
        REQUIRE(set.actions.size() == 1);
        REQUIRE(set.actions[0].bindings.size() == 1);
        CHECK(set.actions[0].bindings[0].keys[0] == Code(KeyCode::Space));
    }

    TEST_CASE("Bad actions are skipped with a reason") {
        const char* cases[] = {
            "Jump Button = Key(Space)",          // no ':'
            "Jump: Trigger = Key(Space)",         // unknown type
            ": Button = Key(Space)",              // no name
            "Ju(mp: Button = Key(Space)",         // bad character
            "Keys: Axis2D = Keys(W, S, A)",       // too few names
            "Pad: Axis1D = PadAxis(LeftStick, 1.5)", // dead zone >= 1
            "M: Axis2D = MouseDelta(Fast)",       // unknown argument
            "K: Button = Key(Space",              // no ')'
        };
        for (const char* text : cases) {
            CAPTURE(text);
            Set                      set;
            std::vector<std::string> warnings;
            CHECK_FALSE(InputBindings::Parse(text, &set, &warnings));
            CHECK(warnings.size() == 1);
            for (const Action& action : set.actions) CHECK(action.bindings.empty());
        }
    }

    TEST_CASE("An action defined twice keeps the first") {
        Set                      set;
        std::vector<std::string> warnings;
        CHECK_FALSE(InputBindings::Parse("Jump: Button = Key(Space); Jump: Button = Key(J)", &set, &warnings));
        REQUIRE(set.actions.size() == 1);
        CHECK(set.actions[0].bindings[0].keys[0] == Code(KeyCode::Space));
    }

    TEST_CASE("Null and empty text give an empty set") {
        Set set;
        CHECK(InputBindings::Parse(nullptr, &set));
        CHECK(set.actions.empty());
        CHECK(InputBindings::Parse("", &set));
        CHECK(set.actions.empty());
    }
}

TEST_SUITE("InputBindings - format") {
    TEST_CASE("Format then Parse gives the same set") {
        const char* texts[] = {
            NOX_DEFAULT_INPUT_BINDINGS,
            "A: Axis1D = KeyAxis(Q, E), Wheel(InvertX), PadAxis(LeftTrigger, 0.1); "
            "B: Axis2D = MouseDelta(0.5, InvertY), Keys(Up, Down, Left, Right, Raw), "
            "PadAxis(RightStick, DeadZone=0.3, Scale=2); C: Button = Mouse(X2), Key(F5, Normalize); D: Button =",
        };
        for (const char* text : texts) {
            CAPTURE(text);
            Set first;
            REQUIRE(InputBindings::Parse(text, &first));
            const std::string written = InputBindings::Format(first);
            Set               second;
            std::vector<std::string> warnings;
            CHECK(InputBindings::Parse(written.c_str(), &second, &warnings));
            CHECK(warnings.empty());
            CHECK(SameSet(first, second));
            CHECK(InputBindings::Format(second) == written); // stable
        }
    }

    TEST_CASE("The defaults are written back exactly as declared") {
        Set set;
        REQUIRE(InputBindings::Parse(NOX_DEFAULT_INPUT_BINDINGS, &set));
        CHECK(InputBindings::Format(set) == NOX_DEFAULT_INPUT_BINDINGS);
    }

    TEST_CASE("Only non-default arguments are written") {
        CHECK(InputBindings::FormatBinding(InputBinding::FromKeys2D(KeyCode::W, KeyCode::S, KeyCode::A, KeyCode::D)) ==
              "Keys(W, S, A, D)");
        CHECK(InputBindings::FormatBinding(InputBinding::FromGamepadAxis(GamepadAxis::LeftStick)) ==
              "PadAxis(LeftStick)");
        CHECK(InputBindings::FormatBinding(InputBinding::FromGamepadAxis(GamepadAxis::LeftStick, 0.1f)) ==
              "PadAxis(LeftStick, 0.1)");
        CHECK(InputBindings::FormatBinding(InputBinding::FromMouseDelta(0.25f)) == "MouseDelta(0.25)");
        InputBinding key = InputBinding::FromKey(KeyCode::E);
        key.scale        = 2.f;
        key.flags        = BindingFlag_InvertX;
        CHECK(InputBindings::FormatBinding(key) == "Key(E, InvertX, Scale=2)");
    }
}

TEST_SUITE("InputBindings - apply") {
    TEST_CASE("Applied bindings drive the real input module") {
        InputDll dll;
        Set      set;
        REQUIRE(InputBindings::Parse(NOX_DEFAULT_INPUT_BINDINGS, &set));
        CHECK(InputBindings::Apply(set, dll.input) == kDefaultActionCount);
        CHECK(dll.input->IsContextActive(InputContext(InputBindings::kGameplayContext)));

        dll.Frame({Down(KeyCode::Space), Down(KeyCode::W), Down(KeyCode::Shift)});
        CHECK(dll.input->Pressed(InputAction("Jump")));
        CHECK(dll.input->Axis2D(InputAction("Move")).y == 1.f);
        CHECK(dll.input->Held(InputAction("Run")));
    }

    TEST_CASE("Applying again replaces the old bindings") {
        InputDll dll;
        Set      first, second;
        REQUIRE(InputBindings::Parse("Jump: Button = Key(Space)", &first));
        REQUIRE(InputBindings::Parse("Jump: Button = Key(J)", &second));
        InputBindings::Apply(first, dll.input);
        InputBindings::Apply(second, dll.input);

        dll.Frame({Down(KeyCode::Space)});
        CHECK_FALSE(dll.input->Pressed(InputAction("Jump")));
        dll.Frame({Down(KeyCode::J)});
        CHECK(dll.input->Pressed(InputAction("Jump")));
    }

    TEST_CASE("Project settings - the default project has the default actions") {
        SettingsRegistry settings;
        settings.RegisterAll();
        const SettingsEntry* entry = settings.Find("settings.Project.Input");
        REQUIRE(entry != nullptr);
        CHECK(entry->scope == SettingsScope::Project);

        InputDll                 dll;
        std::vector<std::string> warnings;
        CHECK(ProjectSettings::ApplyInputBindings(settings, dll.input, &warnings) == kDefaultActionCount);
        CHECK(warnings.empty());
    }

    TEST_CASE("Project settings - an edit applies the next time, with no rebuild") {
        SettingsRegistry settings;
        settings.RegisterAll();
        std::snprintf(settings.Get<ProjectInputSettings>().bindings, kProjectInputBindingsSize, "%s",
                      "Jump: Button = Key(Enter)");

        InputDll dll;
        ProjectSettings::ApplyInputBindings(settings, dll.input);
        dll.Frame({Down(KeyCode::Enter)});
        CHECK(dll.input->Pressed(InputAction("Jump")));
    }

    TEST_CASE("Project settings - the bindings survive a save and load") {
        SettingsRegistry settings;
        settings.RegisterAll();
        std::snprintf(settings.Get<ProjectInputSettings>().bindings, kProjectInputBindingsSize, "%s",
                      "Dodge: Button = Key(LeftBracket), Pad(B)");
        const std::string text = SettingsFile::SaveToString(settings, SettingsScope::Project);

        SettingsRegistry loaded;
        loaded.RegisterAll();
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), loaded, SettingsScope::Project).warnings == 0);
        CHECK(std::string(loaded.Get<ProjectInputSettings>().bindings) == "Dodge: Button = Key(LeftBracket), Pad(B)");
    }
}