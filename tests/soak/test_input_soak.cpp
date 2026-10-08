#include <doctest/doctest.h>
#include "i_input.hpp"
#include "input_bindings.hpp"
#include "i_platform.hpp"
#include "module_loader.hpp"

#include <Windows.h>
#include <cmath>
#include <random>
#include <string>
#include <vector>

// ── engine.input soak (Phase 28, Step 6) ───────────────────────────────────
// Random input against the real engine.input.dll: thousands of frames of key,
// mouse and gamepad events, with rebinding, context pushes and enable /
// disable mixed in. Checks the rules that must hold every frame, and that
// loading / unloading the DLL leaks no handles.

namespace {

constexpr int  kFrames        = 20000;
constexpr int  kLoadCycles    = 200;
constexpr long kHandleMargin  = 10;

DWORD HandleCount() {
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return count;
}

struct Rng {
    std::mt19937 engine{28};
    int   Int(const int lo, const int hi) { return std::uniform_int_distribution<int>(lo, hi)(engine); }
    float Float(const float lo, const float hi) { return std::uniform_real_distribution<float>(lo, hi)(engine); }
    bool  Chance(const float p) { return Float(0.f, 1.f) < p; }
};

const char* kTexts[] = {
    NOX_DEFAULT_INPUT_BINDINGS,
    "Move: Axis2D = Keys(Up, Down, Left, Right); Jump: Button = Key(J), Mouse(Right), Pad(B); "
    "Turn: Axis1D = KeyAxis(Q, E), Wheel(), PadAxis(RightTrigger)",
    "Jump: Button = Key(Space), Key(Space), Pad(A); Look: Axis2D = MouseDelta(0.1, InvertY)",
};

} // namespace

TEST_SUITE("Soak - Input") {

    TEST_CASE("20000 random frames keep every per-frame rule") {
        ScopedModule<IInput> mod;
        REQUIRE(mod.Load("engine.input.dll", "CreateInput", "DestroyInput"));
        IInput* input = mod.Create();
        REQUIRE(input != nullptr);
        REQUIRE(input->Init());

        Rng rng;
        const ActionId actions[] = {InputAction("Move"), InputAction("Jump"), InputAction("Look"),
                                    InputAction("Attack"), InputAction("Turn")};
        const auto applyRandomBindings = [&] {
            InputBindings::Set set;
            InputBindings::Parse(kTexts[rng.Int(0, 2)], &set);
            InputBindings::Apply(set, input);
        };
        applyRandomBindings();

        // A menu context that steals Space and the mouse now and then
        const auto addMenu = [&] {
            const ContextId menu = input->DefineContext("Menu");
            const ActionId  back = input->DefineAction("Back", ActionType::Button);
            input->AddBinding(menu, back, InputBinding::FromKey(KeyCode::Space));
            input->AddBinding(menu, back, InputBinding::FromMouseButton(MouseButton::Left));
            return menu;
        };
        ContextId menu = addMenu();

        bool wasHeld[5] = {};
        for (int frame = 0; frame < kFrames; ++frame) {
            CAPTURE(frame);

            // Now and then: rebind, push / pop the menu, toggle enabled
            if (rng.Chance(0.01f)) {
                // Rebinding starts every action fresh (nothing held, no edges)
                applyRandomBindings();
                menu = addMenu();
                for (bool& held : wasHeld) held = false;
            }
            if (rng.Chance(0.02f)) {
                if (input->IsContextActive(menu)) input->PopContext(menu);
                else input->PushContext(menu);
            }
            if (rng.Chance(0.01f)) input->SetEnabled(!input->IsEnabled());

            // Random events, including taps inside one frame and focus changes
            std::vector<InputEvent> events;
            const int count = rng.Int(0, 6);
            for (int i = 0; i < count; ++i) {
                InputEvent event;
                switch (rng.Int(0, 6)) {
                    case 0: event = {InputEventType::KeyDown, static_cast<uint32_t>(rng.Int(0, static_cast<int>(KeyCode::Count)))}; break;
                    case 1: event = {InputEventType::KeyUp, static_cast<uint32_t>(rng.Int(0, static_cast<int>(KeyCode::Count)))}; break;
                    case 2: event = {InputEventType::MouseDown, static_cast<uint32_t>(rng.Int(0, 5))}; break;
                    case 3: event = {InputEventType::MouseUp, static_cast<uint32_t>(rng.Int(0, 5))}; break;
                    case 4: event = {InputEventType::MouseDelta, 0, rng.Float(-50.f, 50.f), rng.Float(-50.f, 50.f)}; break;
                    case 5: event = {InputEventType::MouseWheel, 0, 0.f, static_cast<float>(rng.Int(-2, 2))}; break;
                    default: event = {rng.Chance(0.5f) ? InputEventType::FocusLost : InputEventType::FocusGained}; break;
                }
                events.push_back(event); // codes past Count included on purpose: must be ignored
            }

            GamepadState pad;
            pad.connected    = rng.Chance(0.9f);
            pad.buttons      = rng.Chance(0.3f) ? static_cast<uint32_t>(rng.Int(0, 0xFFFF)) : 0u;
            pad.leftStick    = {rng.Float(-1.f, 1.f), rng.Float(-1.f, 1.f)};
            pad.rightStick   = {rng.Float(-1.f, 1.f), rng.Float(-1.f, 1.f)};
            pad.leftTrigger  = rng.Float(0.f, 1.f);
            pad.rightTrigger = rng.Float(0.f, 1.f);
            input->InjectGamepad(&pad);

            input->Update(events.empty() ? nullptr : events.data(), static_cast<uint32_t>(events.size()));

            for (int a = 0; a < 5; ++a) {
                const ActionId id       = actions[a];
                const bool     held     = input->Held(id);
                const bool     pressed  = input->Pressed(id);
                const bool     released = input->Released(id);
                const vec2     value    = input->Axis2D(id);

                // Edges agree with the held state
                if (pressed) CHECK_FALSE(wasHeld[a]);
                if (released && !pressed) CHECK(wasHeld[a]);
                if (held && !wasHeld[a]) CHECK(pressed);
                if (!held && wasHeld[a]) CHECK(released);
                CHECK(std::isfinite(value.x));
                CHECK(std::isfinite(value.y));
                if (!input->IsEnabled()) CHECK_FALSE(held);
                wasHeld[a] = held;
            }
        }

        input->Shutdown();
        mod.Destroy(input);
    }

    TEST_CASE("Loading and unloading engine.input.dll leaks no handles") {
        // A disconnected pad is injected, so XInput is never loaded: this
        // measures engine.input alone. XInput itself is measured below.
        DWORD warm = 0;
        for (int cycle = 0; cycle < kLoadCycles; ++cycle) {
            if (cycle == 3) warm = HandleCount();
            ScopedModule<IInput> mod;
            REQUIRE(mod.Load("engine.input.dll", "CreateInput", "DestroyInput"));
            IInput* input = mod.Create();
            REQUIRE(input != nullptr);
            input->Init();
            const GamepadState noPad;
            input->InjectGamepad(&noPad);
            input->Update(nullptr, 0);
            input->Shutdown();
            mod.Destroy(input);
        }
        CHECK(static_cast<long>(HandleCount()) <= static_cast<long>(warm) + kHandleMargin);
    }

    TEST_CASE("Reference - handles XInput keeps per load") {
        // Not our code: LoadLibrary + XInputGetState on every slot +
        // FreeLibrary, nothing else. With a controller plugged in, XInput
        // keeps device handles after it is freed (measured 2026-10-08: about
        // +19 over 200 loads in the first version of the test above). The
        // engine loads XInput once per engine.input instance, i.e. once per
        // process, so this is reported, not checked.
        using GetStateFn = DWORD(WINAPI*)(DWORD, void*);
        unsigned char state[16] = {}; // XINPUT_STATE is 16 bytes

        const auto once = [&] {
            const HMODULE xinput = LoadLibraryA("xinput1_4.dll");
            if (!xinput) return false;
            const auto getState = reinterpret_cast<GetStateFn>(GetProcAddress(xinput, "XInputGetState"));
            if (getState)
                for (DWORD slot = 0; slot < 4; ++slot) getState(slot, state);
            FreeLibrary(xinput);
            return getState != nullptr;
        };

        for (int i = 0; i < 3; ++i)
            if (!once()) return; // no XInput here
        const DWORD before = HandleCount();
        for (int i = 0; i < kLoadCycles; ++i) once();
        const long grown = static_cast<long>(HandleCount()) - static_cast<long>(before);

        const std::string text = "bare XInput: +" + std::to_string(grown) + " handles over " +
                                 std::to_string(kLoadCycles) + " loads";
        MESSAGE(doctest::String(text.c_str()));
    }

    TEST_CASE("Opening and closing the platform window leaks no handles") {
        // Phase 28 added raw mouse input (RegisterRawInputDevices) and mouse
        // capture to engine.platform: every EngineHost boot opens one window.
        // Needs a desktop: returns when the window can't open.
        constexpr int kWindowCycles = 50;
        DWORD warm = 0;
        for (int cycle = 0; cycle < kWindowCycles; ++cycle) {
            if (cycle == 3) warm = HandleCount();
            ScopedModule<IPlatform> mod;
            REQUIRE(mod.Load("engine.platform.dll", "CreatePlatform", "DestroyPlatform"));
            IPlatform* platform = mod.Create();
            REQUIRE(platform != nullptr);
            platform->Init();
            const bool opened = platform->OpenWindow("Nox handle soak", 160, 120);
            if (opened)
                for (int i = 0; i < 3; ++i) platform->PollEvents();
            platform->Shutdown();
            mod.Destroy(platform);

            // Shutdown's WM_DESTROY posts WM_QUIT: take it off the queue
            MSG msg = {};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {}
            if (!opened) return; // headless
        }
        const long grown = static_cast<long>(HandleCount()) - static_cast<long>(warm);
        const std::string text = "platform window: +" + std::to_string(grown) + " handles over " +
                                 std::to_string(kWindowCycles - 3) + " open / close cycles";
        MESSAGE(doctest::String(text.c_str()));
        CHECK(grown <= kHandleMargin);
    }
}