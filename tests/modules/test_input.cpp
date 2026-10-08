#include <doctest/doctest.h>
#include "i_input.hpp"
#include "module_loader.hpp"

#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

// ── engine.input (Phase 28, Steps 2 and 3) ─────────────────────────────────
// The real engine.input.dll, driven with hand-made platform events and an
// injected gamepad — no window, no keyboard, no controller, so this runs on
// every CI runner (and a pad plugged into your PC doesn't change the result).

namespace {

struct InputFixture {
    ScopedModule<IInput> mod;
    IInput*              input = nullptr;

    ContextId gameplay = INVALID_CONTEXT;
    ActionId  jump     = INVALID_ACTION;
    ActionId  move     = INVALID_ACTION;
    ActionId  look     = INVALID_ACTION;
    ActionId  turn     = INVALID_ACTION;

    InputFixture() {
        REQUIRE(mod.Load("engine.input.dll", "CreateInput", "DestroyInput"));
        input = mod.Create();
        REQUIRE(input != nullptr);
        REQUIRE(input->Init());

        // The defaults Step 4 will ship, keyboard and mouse part
        gameplay = input->DefineContext("Gameplay");
        jump     = input->DefineAction("Jump", ActionType::Button);
        move     = input->DefineAction("Move", ActionType::Axis2D);
        look     = input->DefineAction("Look", ActionType::Axis2D);
        turn     = input->DefineAction("Turn", ActionType::Axis1D);
        REQUIRE(input->AddBinding(gameplay, jump, InputBinding::FromKey(KeyCode::Space)));
        REQUIRE(input->AddBinding(gameplay, move, InputBinding::FromKeys2D(KeyCode::W, KeyCode::S, KeyCode::A, KeyCode::D)));
        REQUIRE(input->AddBinding(gameplay, look, InputBinding::FromMouseDelta()));
        REQUIRE(input->AddBinding(gameplay, turn, InputBinding::FromKeyAxis(KeyCode::Q, KeyCode::E)));
        REQUIRE(input->PushContext(gameplay));

        // Never the real controller: a disconnected pad unless a test sets one
        Pad(GamepadState{});
    }

    void Pad(const GamepadState& state) const { input->InjectGamepad(&state); }

    ~InputFixture() {
        if (input) {
            input->Shutdown();
            mod.Destroy(input);
        }
    }

    // One frame with these events
    void Frame(const std::vector<InputEvent>& events = {}) const {
        input->Update(events.empty() ? nullptr : events.data(), static_cast<uint32_t>(events.size()));
    }
};

InputEvent Down(const KeyCode key) { return {InputEventType::KeyDown, static_cast<uint32_t>(key)}; }
InputEvent Up(const KeyCode key) { return {InputEventType::KeyUp, static_cast<uint32_t>(key)}; }
InputEvent Down(const MouseButton b) { return {InputEventType::MouseDown, static_cast<uint32_t>(b)}; }
InputEvent Up(const MouseButton b) { return {InputEventType::MouseUp, static_cast<uint32_t>(b)}; }
InputEvent Delta(const float x, const float y) { return {InputEventType::MouseDelta, 0, x, y}; }
InputEvent Wheel(const float notches) { return {InputEventType::MouseWheel, 0, 0.f, notches}; }

InputEvent FocusLost() { return {InputEventType::FocusLost}; }
InputEvent FocusGained() { return {InputEventType::FocusGained}; }

GamepadState PadWith(std::initializer_list<GamepadButton> buttons) {
    GamepadState pad;
    pad.connected = true;
    for (const GamepadButton b : buttons) pad.buttons |= 1u << static_cast<uint32_t>(b);
    return pad;
}

bool Near(const float a, const float b) { return std::fabs(a - b) < 1e-4f; }

} // namespace

TEST_SUITE("Input - action ids") {
    TEST_CASE("InputAction is a stable compile-time hash") {
        constexpr ActionId jump = InputAction("Jump");
        static_assert(jump != INVALID_ACTION);
        CHECK(InputAction("Jump") == jump);
        CHECK(InputAction("jump") != jump);
        CHECK(InputAction("") == INVALID_ACTION);
        CHECK(InputAction(nullptr) == INVALID_ACTION);
    }

    TEST_CASE("DefineAction returns the same id game code computes") {
        InputFixture f;
        CHECK(f.jump == InputAction("Jump"));
        CHECK(f.gameplay == InputContext("Gameplay"));
    }

    TEST_CASE("Defining again keeps the action - a too long name is refused") {
        InputFixture f;
        CHECK(f.input->DefineAction("Jump", ActionType::Button) == f.jump);
        CHECK(f.input->DefineAction(std::string(80, 'x').c_str(), ActionType::Button) == INVALID_ACTION);
        CHECK(f.input->DefineAction("", ActionType::Button) == INVALID_ACTION);
    }

    TEST_CASE("Unknown contexts and actions are refused") {
        InputFixture f;
        CHECK_FALSE(f.input->AddBinding(InputContext("Nope"), f.jump, InputBinding::FromKey(KeyCode::J)));
        CHECK_FALSE(f.input->AddBinding(f.gameplay, InputAction("Nope"), InputBinding::FromKey(KeyCode::J)));
        CHECK_FALSE(f.input->PushContext(InputContext("Nope")));
        CHECK_FALSE(f.input->PushContext(f.gameplay)); // already on the stack
    }

    TEST_CASE("Unknown actions answer nothing") {
        InputFixture f;
        f.Frame({Down(KeyCode::Space)});
        const ActionId unknown = InputAction("Unknown");
        CHECK_FALSE(f.input->Pressed(unknown));
        CHECK_FALSE(f.input->Held(unknown));
        CHECK_FALSE(f.input->Released(unknown));
        CHECK(f.input->Axis1D(unknown) == 0.f);
        CHECK(f.input->Axis2D(unknown).x == 0.f);
    }
}

TEST_SUITE("Input - buttons") {
    TEST_CASE("Press, hold, release") {
        InputFixture f;
        f.Frame({Down(KeyCode::Space)});
        CHECK(f.input->Pressed(f.jump));
        CHECK(f.input->Held(f.jump));
        CHECK_FALSE(f.input->Released(f.jump));
        CHECK(f.input->Axis1D(f.jump) == 1.f);

        f.Frame();
        CHECK_FALSE(f.input->Pressed(f.jump)); // once, not every frame it's held
        CHECK(f.input->Held(f.jump));

        f.Frame({Up(KeyCode::Space)});
        CHECK_FALSE(f.input->Held(f.jump));
        CHECK(f.input->Released(f.jump));

        f.Frame();
        CHECK_FALSE(f.input->Released(f.jump));
    }

    TEST_CASE("A tap inside one frame is pressed and released in that frame") {
        InputFixture f;
        f.Frame({Down(KeyCode::Space), Up(KeyCode::Space)});
        CHECK(f.input->Pressed(f.jump));
        CHECK(f.input->Released(f.jump));
        CHECK_FALSE(f.input->Held(f.jump));

        f.Frame();
        CHECK_FALSE(f.input->Pressed(f.jump)); // never twice
        CHECK_FALSE(f.input->Released(f.jump));
    }

    TEST_CASE("Two bindings on one button - pressed once, released when both are up") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.jump, InputBinding::FromMouseButton(MouseButton::Right)));

        f.Frame({Down(KeyCode::Space)});
        CHECK(f.input->Pressed(f.jump));
        f.Frame({Down(MouseButton::Right)});
        CHECK_FALSE(f.input->Pressed(f.jump)); // already held
        f.Frame({Up(KeyCode::Space)});
        CHECK(f.input->Held(f.jump));
        CHECK_FALSE(f.input->Released(f.jump));
        f.Frame({Up(MouseButton::Right)});
        CHECK(f.input->Released(f.jump));
    }

    TEST_CASE("An analog binding counts as held past the threshold") {
        InputFixture f;
        const ActionId dash = f.input->DefineAction("Dash", ActionType::Button);
        REQUIRE(f.input->AddBinding(f.gameplay, dash, InputBinding::FromMouseDelta()));

        f.Frame({Delta(0.3f, 0.f)});
        CHECK_FALSE(f.input->Held(dash));
        f.Frame({Delta(2.f, 0.f)});
        CHECK(f.input->Pressed(dash));
        f.Frame(); // no movement: delta is per frame
        CHECK(f.input->Released(dash));
    }

    TEST_CASE("Unbound keys do nothing") {
        InputFixture f;
        f.Frame({Down(KeyCode::J)});
        CHECK_FALSE(f.input->Pressed(f.jump));
        CHECK(f.input->Axis2D(f.move).x == 0.f);
    }
}

TEST_SUITE("Input - axes") {
    TEST_CASE("Key axis - opposite keys cancel") {
        InputFixture f;
        f.Frame({Down(KeyCode::Q)});
        CHECK(f.input->Axis1D(f.turn) == -1.f);
        f.Frame({Down(KeyCode::E)});
        CHECK(f.input->Axis1D(f.turn) == 0.f);
        f.Frame({Up(KeyCode::Q)});
        CHECK(f.input->Axis1D(f.turn) == 1.f);
    }

    TEST_CASE("WASD - directions and a normalized diagonal") {
        InputFixture f;
        f.Frame({Down(KeyCode::W)});
        CHECK(f.input->Axis2D(f.move).x == 0.f);
        CHECK(f.input->Axis2D(f.move).y == 1.f);

        f.Frame({Down(KeyCode::D)});
        const vec2 diagonal = f.input->Axis2D(f.move);
        CHECK(Near(diagonal.x, 0.70710678f));
        CHECK(Near(diagonal.y, 0.70710678f));

        f.Frame({Up(KeyCode::W), Up(KeyCode::D), Down(KeyCode::S), Down(KeyCode::A)});
        CHECK(Near(f.input->Axis2D(f.move).x, -0.70710678f));
        CHECK(Near(f.input->Axis2D(f.move).y, -0.70710678f));
    }

    TEST_CASE("Mouse delta - per frame, summed, scaled and inverted") {
        InputFixture f;
        f.Frame({Delta(3.f, 4.f), Delta(1.f, 1.f)});
        CHECK(f.input->Axis2D(f.look).x == 4.f);
        CHECK(f.input->Axis2D(f.look).y == 5.f);
        f.Frame();
        CHECK(f.input->Axis2D(f.look).x == 0.f);

        const ActionId aim = f.input->DefineAction("Aim", ActionType::Axis2D);
        InputBinding   binding = InputBinding::FromMouseDelta(0.5f);
        binding.flags          = BindingFlag_InvertY;
        REQUIRE(f.input->AddBinding(f.gameplay, aim, binding));
        f.Frame({Delta(2.f, 2.f)});
        CHECK(f.input->Axis2D(aim).x == 1.f);
        CHECK(f.input->Axis2D(aim).y == -1.f);
    }

    TEST_CASE("Mouse wheel") {
        InputFixture f;
        const ActionId zoom = f.input->DefineAction("Zoom", ActionType::Axis1D);
        REQUIRE(f.input->AddBinding(f.gameplay, zoom, InputBinding::FromMouseWheel()));
        f.Frame({Wheel(1.f), Wheel(1.f)});
        CHECK(f.input->Axis1D(zoom) == 2.f);
        f.Frame();
        CHECK(f.input->Axis1D(zoom) == 0.f);
    }

    TEST_CASE("Dead zone - nothing inside, rescaled from its edge") {
        InputFixture f;
        const ActionId stick   = f.input->DefineAction("Stick", ActionType::Axis2D);
        InputBinding   binding = InputBinding::FromMouseDelta();
        binding.deadZone       = 0.2f;
        REQUIRE(f.input->AddBinding(f.gameplay, stick, binding));

        f.Frame({Delta(0.15f, 0.f)});
        CHECK(f.input->Axis2D(stick).x == 0.f);
        f.Frame({Delta(0.6f, 0.f)});
        CHECK(Near(f.input->Axis2D(stick).x, 0.5f)); // (0.6 - 0.2) / (1 - 0.2)
        f.Frame({Delta(1.f, 0.f)});
        CHECK(Near(f.input->Axis2D(stick).x, 1.f));
    }

    TEST_CASE("Several bindings on one axis - the strongest wins") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.move, InputBinding::FromMouseDelta(0.1f)));
        f.Frame({Down(KeyCode::W), Delta(5.f, 0.f)}); // keys (0, 1) vs mouse (0.5, 0)
        CHECK(f.input->Axis2D(f.move).y == 1.f);
        CHECK(f.input->Axis2D(f.move).x == 0.f);
    }
}

TEST_SUITE("Input - contexts") {
    TEST_CASE("Nothing reaches a context that isn't on the stack") {
        InputFixture f;
        f.input->PopContext(f.gameplay);
        CHECK_FALSE(f.input->IsContextActive(f.gameplay));
        f.Frame({Down(KeyCode::Space)});
        CHECK_FALSE(f.input->Pressed(f.jump));
    }

    TEST_CASE("A context on top hides only the inputs it binds") {
        InputFixture f;
        const ActionId  pause = f.input->DefineAction("Pause", ActionType::Button);
        const ActionId  back  = f.input->DefineAction("Back", ActionType::Button);
        const ContextId menu  = f.input->DefineContext("Menu");
        REQUIRE(f.input->AddBinding(f.gameplay, pause, InputBinding::FromKey(KeyCode::Escape)));
        REQUIRE(f.input->AddBinding(menu, back, InputBinding::FromKey(KeyCode::Escape)));
        REQUIRE(f.input->PushContext(menu));

        f.Frame({Down(KeyCode::Escape), Down(KeyCode::W)});
        CHECK(f.input->Pressed(back));
        CHECK_FALSE(f.input->Pressed(pause));  // Escape belongs to the menu now
        CHECK(f.input->Axis2D(f.move).y == 1.f); // W isn't bound by the menu: still reaches gameplay

        f.Frame({Up(KeyCode::Escape)});
        f.input->PopContext(menu);
        f.Frame({Down(KeyCode::Escape)});
        CHECK(f.input->Pressed(pause));
        CHECK_FALSE(f.input->Pressed(back));
    }

    TEST_CASE("Popping the top context releases what it held") {
        InputFixture f;
        const ActionId  back = f.input->DefineAction("Back", ActionType::Button);
        const ContextId menu = f.input->DefineContext("Menu");
        REQUIRE(f.input->AddBinding(menu, back, InputBinding::FromKey(KeyCode::Escape)));
        REQUIRE(f.input->PushContext(menu));

        f.Frame({Down(KeyCode::Escape)});
        CHECK(f.input->Held(back));
        f.input->PopContext(menu);
        f.Frame();
        CHECK(f.input->Released(back));
    }
}

TEST_SUITE("Input - enable and reload") {
    TEST_CASE("Disabling releases held actions once, then reports nothing") {
        InputFixture f;
        f.Frame({Down(KeyCode::Space), Down(KeyCode::W)});
        REQUIRE(f.input->Held(f.jump));

        f.input->SetEnabled(false);
        CHECK_FALSE(f.input->IsEnabled());
        f.Frame(); // the host disables, then updates, then the game reads
        CHECK(f.input->Released(f.jump));
        CHECK_FALSE(f.input->Held(f.jump));
        CHECK(f.input->Axis2D(f.move).y == 0.f);

        f.Frame({Down(KeyCode::E)});
        CHECK_FALSE(f.input->Released(f.jump));
        CHECK(f.input->Axis1D(f.turn) == 0.f);
    }

    TEST_CASE("Keys held from before enabling are ignored until released") {
        InputFixture f;
        f.input->SetEnabled(false);
        f.Frame({Down(MouseButton::Left), Down(KeyCode::Space)}); // e.g. the click that focuses the Game view
        f.input->SetEnabled(true);

        f.Frame();
        CHECK_FALSE(f.input->Pressed(f.jump));
        CHECK_FALSE(f.input->Held(f.jump));

        f.Frame({Up(KeyCode::Space)});
        CHECK_FALSE(f.input->Released(f.jump)); // a press we never reported
        f.Frame({Down(KeyCode::Space)});
        CHECK(f.input->Pressed(f.jump));
    }

    TEST_CASE("Rebinding while a key is held does not press the new action") {
        InputFixture f;
        f.Frame({Down(KeyCode::Space)});

        f.input->ClearBindings();
        const ContextId gameplay = f.input->DefineContext("Gameplay");
        const ActionId  attack   = f.input->DefineAction("Attack", ActionType::Button);
        REQUIRE(f.input->AddBinding(gameplay, attack, InputBinding::FromKey(KeyCode::Space)));
        REQUIRE(f.input->PushContext(gameplay));

        f.Frame();
        CHECK_FALSE(f.input->Pressed(attack));
        f.Frame({Up(KeyCode::Space)});
        f.Frame({Down(KeyCode::Space)});
        CHECK(f.input->Pressed(attack));
    }

    TEST_CASE("ClearBindings forgets every action and context") {
        InputFixture f;
        f.input->ClearBindings();
        CHECK_FALSE(f.input->IsContextActive(f.gameplay));
        f.Frame({Down(KeyCode::Space)});
        CHECK_FALSE(f.input->Pressed(f.jump));
    }
}

TEST_SUITE("Input - gamepad") {
    TEST_CASE("Button and axis names map back to themselves") {
        for (uint32_t i = 0; i < static_cast<uint32_t>(GamepadButton::Count); ++i) {
            const auto  button = static_cast<GamepadButton>(i);
            const char* name   = GamepadButtonName(button);
            REQUIRE(name != nullptr);
            GamepadButton back = GamepadButton::Count;
            CHECK(GamepadButtonFromName(name, &back));
            CHECK(back == button);
        }
        for (uint32_t i = 0; i < static_cast<uint32_t>(GamepadAxis::Count); ++i) {
            const auto  axis = static_cast<GamepadAxis>(i);
            const char* name = GamepadAxisName(axis);
            REQUIRE(name != nullptr);
            GamepadAxis back = GamepadAxis::Count;
            CHECK(GamepadAxisFromName(name, &back));
            CHECK(back == axis);
        }
        GamepadButton unused = GamepadButton::A;
        CHECK_FALSE(GamepadButtonFromName("Z", &unused));
    }

    TEST_CASE("A button - pressed, held, released from two readings") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.jump, InputBinding::FromGamepadButton(GamepadButton::A)));

        f.Pad(PadWith({GamepadButton::A}));
        f.Frame();
        CHECK(f.input->IsGamepadConnected());
        CHECK(f.input->Pressed(f.jump));
        f.Frame();
        CHECK_FALSE(f.input->Pressed(f.jump));
        CHECK(f.input->Held(f.jump));

        f.Pad(PadWith({}));
        f.Frame();
        CHECK(f.input->Released(f.jump));
    }

    TEST_CASE("Keyboard and gamepad on one action") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.jump, InputBinding::FromGamepadButton(GamepadButton::A)));

        f.Pad(PadWith({GamepadButton::A}));
        f.Frame({Down(KeyCode::Space)});
        CHECK(f.input->Pressed(f.jump));
        f.Pad(PadWith({}));
        f.Frame();
        CHECK(f.input->Held(f.jump)); // Space still down
        f.Frame({Up(KeyCode::Space)});
        CHECK(f.input->Released(f.jump));
    }

    TEST_CASE("Stick - dead zone by default, full range outside it") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.move, InputBinding::FromGamepadAxis(GamepadAxis::LeftStick)));

        GamepadState pad = PadWith({});
        pad.leftStick    = {0.1f, 0.15f}; // resting drift
        f.Pad(pad);
        f.Frame();
        CHECK(f.input->Axis2D(f.move).x == 0.f);
        CHECK(f.input->Axis2D(f.move).y == 0.f);

        pad.leftStick = {0.f, 1.f};
        f.Pad(pad);
        f.Frame();
        CHECK(Near(f.input->Axis2D(f.move).y, 1.f));

        pad.leftStick = {0.62f, 0.f}; // (0.62 - 0.24) / (1 - 0.24) = 0.5
        f.Pad(pad);
        f.Frame();
        CHECK(Near(f.input->Axis2D(f.move).x, 0.5f));
    }

    TEST_CASE("Stick and WASD on one action - the stronger one wins") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.move, InputBinding::FromGamepadAxis(GamepadAxis::LeftStick)));
        GamepadState pad = PadWith({});
        pad.leftStick    = {-0.5f, 0.f};
        f.Pad(pad);
        f.Frame({Down(KeyCode::W)});
        CHECK(f.input->Axis2D(f.move).y == 1.f);
        CHECK(f.input->Axis2D(f.move).x == 0.f);
    }

    TEST_CASE("Triggers - an axis and a button") {
        InputFixture f;
        const ActionId attack = f.input->DefineAction("Attack", ActionType::Button);
        const ActionId aim    = f.input->DefineAction("Aim", ActionType::Axis1D);
        REQUIRE(f.input->AddBinding(f.gameplay, attack, InputBinding::FromGamepadButton(GamepadButton::RightTrigger)));
        REQUIRE(f.input->AddBinding(f.gameplay, aim, InputBinding::FromGamepadAxis(GamepadAxis::LeftTrigger)));

        GamepadState pad = PadWith({});
        pad.rightTrigger = 0.05f; // under the trigger threshold
        pad.leftTrigger  = 0.75f;
        f.Pad(pad);
        f.Frame();
        CHECK_FALSE(f.input->Held(attack));
        CHECK(Near(f.input->Axis1D(aim), 0.75f));

        pad.rightTrigger = 0.6f;
        f.Pad(pad);
        f.Frame();
        CHECK(f.input->Pressed(attack));
    }

    TEST_CASE("Unplugging releases what was held") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.jump, InputBinding::FromGamepadButton(GamepadButton::A)));
        f.Pad(PadWith({GamepadButton::A}));
        f.Frame();
        REQUIRE(f.input->Held(f.jump));

        f.Pad(GamepadState{}); // connected = false
        f.Frame();
        CHECK_FALSE(f.input->IsGamepadConnected());
        CHECK(f.input->Released(f.jump));
    }

    TEST_CASE("No focus, no gamepad - and a button held through it stays ignored") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.jump, InputBinding::FromGamepadButton(GamepadButton::A)));
        REQUIRE(f.input->AddBinding(f.gameplay, f.move, InputBinding::FromGamepadAxis(GamepadAxis::LeftStick)));

        GamepadState pad = PadWith({GamepadButton::A});
        pad.leftStick    = {0.f, 1.f};
        f.Pad(pad);
        f.Frame();
        REQUIRE(f.input->Held(f.jump));

        f.Frame({FocusLost()});
        CHECK(f.input->Released(f.jump));
        CHECK(f.input->Axis2D(f.move).y == 0.f);
        CHECK(f.input->IsGamepadConnected()); // still plugged in

        f.Frame();
        CHECK_FALSE(f.input->Pressed(f.jump));

        f.Frame({FocusGained()}); // A still held: not a new press
        CHECK_FALSE(f.input->Pressed(f.jump));
        CHECK_FALSE(f.input->Held(f.jump));
        CHECK(f.input->Axis2D(f.move).y == 1.f); // the stick reads again

        f.Pad(PadWith({}));
        f.Frame();
        CHECK_FALSE(f.input->Released(f.jump));
        f.Pad(PadWith({GamepadButton::A}));
        f.Frame();
        CHECK(f.input->Pressed(f.jump));
    }

    TEST_CASE("Disabled input ignores the pad, and a held button stays ignored after enabling") {
        InputFixture f;
        REQUIRE(f.input->AddBinding(f.gameplay, f.jump, InputBinding::FromGamepadButton(GamepadButton::A)));
        f.input->SetEnabled(false);
        f.Pad(PadWith({GamepadButton::A}));
        f.Frame();
        CHECK_FALSE(f.input->Held(f.jump));

        f.input->SetEnabled(true);
        f.Frame();
        CHECK_FALSE(f.input->Pressed(f.jump));
        f.Pad(PadWith({}));
        f.Frame();
        f.Pad(PadWith({GamepadButton::A}));
        f.Frame();
        CHECK(f.input->Pressed(f.jump));
    }

    TEST_CASE("A context on top hides the gamepad inputs it binds") {
        InputFixture f;
        const ActionId  confirm = f.input->DefineAction("Confirm", ActionType::Button);
        const ContextId menu    = f.input->DefineContext("Menu");
        REQUIRE(f.input->AddBinding(f.gameplay, f.jump, InputBinding::FromGamepadButton(GamepadButton::A)));
        REQUIRE(f.input->AddBinding(menu, confirm, InputBinding::FromGamepadButton(GamepadButton::A)));
        REQUIRE(f.input->PushContext(menu));

        f.Pad(PadWith({GamepadButton::A}));
        f.Frame();
        CHECK(f.input->Pressed(confirm));
        CHECK_FALSE(f.input->Pressed(f.jump));
    }
}