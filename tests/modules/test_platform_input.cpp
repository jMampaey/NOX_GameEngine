#include <doctest/doctest.h>
#include "i_platform.hpp"
#include "module_loader.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <cstring>
#include <vector>

// ── Platform input events (Phase 28, Step 1) ───────────────────────────────
// Real engine.platform.dll, real window: messages are posted to the window
// and come back out of GetInputEvents after PollEvents. Needs a desktop —
// when the window can't open, the tests return without checking anything.

namespace {

struct PlatformFixture {
    ScopedModule<IPlatform> mod;
    IPlatform*              platform = nullptr;
    HWND                    hwnd     = nullptr;

    PlatformFixture() {
        if (!mod.Load("engine.platform.dll", "CreatePlatform", "DestroyPlatform")) return;
        platform = mod.Create();
        if (!platform || !platform->Init() || !platform->OpenWindow("Nox input test", 320, 240)) return;
        hwnd = static_cast<HWND>(platform->GetWindowHandle());
        platform->PollEvents(); // drain whatever opening the window produced (focus, activation)
        platform->PollEvents();
    }

    ~PlatformFixture() {
        if (platform) {
            platform->Shutdown();
            mod.Destroy(platform);
        }
        // Shutdown's WM_DESTROY posts WM_QUIT: take it off this thread's queue
        MSG msg = {};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {}
    }

    [[nodiscard]] bool Ready() const { return hwnd != nullptr; }

    // Posts the messages, polls once, returns that poll's events
    std::vector<InputEvent> Poll() const {
        platform->PollEvents();
        const InputEvent* events = nullptr;
        const uint32_t    count  = platform->GetInputEvents(&events);
        return count ? std::vector<InputEvent>(events, events + count) : std::vector<InputEvent>{};
    }

    void Key(const int vk, const bool down, const bool repeat = false) const {
        const LPARAM lp = repeat ? (1 << 30) : 0;
        PostMessageW(hwnd, down ? WM_KEYDOWN : WM_KEYUP, static_cast<WPARAM>(vk), down ? lp : (1 << 30) | (1u << 31));
    }
};

int CountOf(const std::vector<InputEvent>& events, const InputEventType type, const uint32_t code = 0xFFFFFFFFu) {
    int count = 0;
    for (const InputEvent& e : events)
        if (e.type == type && (code == 0xFFFFFFFFu || e.code == code)) ++count;
    return count;
}

uint32_t Code(const KeyCode key) { return static_cast<uint32_t>(key); }
uint32_t Code(const MouseButton button) { return static_cast<uint32_t>(button); }

} // namespace

TEST_SUITE("Platform - key names") {
    TEST_CASE("Every key code has a unique name that maps back to it") {
        for (uint32_t i = 0; i < static_cast<uint32_t>(KeyCode::Count); ++i) {
            const auto  key  = static_cast<KeyCode>(i);
            const char* name = KeyCodeName(key);
            REQUIRE(name != nullptr);
            CAPTURE(name);
            KeyCode back = KeyCode::Count;
            CHECK(KeyCodeFromName(name, &back));
            CHECK(back == key);
        }
    }

    TEST_CASE("Names are the enum spelling") {
        CHECK(std::strcmp(KeyCodeName(KeyCode::W), "W") == 0);
        CHECK(std::strcmp(KeyCodeName(KeyCode::Space), "Space") == 0);
        CHECK(std::strcmp(KeyCodeName(KeyCode::Numpad3), "Numpad3") == 0);
        CHECK(KeyCodeName(KeyCode::Count) == nullptr);
    }

    TEST_CASE("Unknown and null names are rejected") {
        KeyCode key = KeyCode::A;
        CHECK_FALSE(KeyCodeFromName("NotAKey", &key));
        CHECK_FALSE(KeyCodeFromName("space", &key)); // case-sensitive
        CHECK_FALSE(KeyCodeFromName(nullptr, &key));
        CHECK_FALSE(KeyCodeFromName("W", nullptr));
        CHECK(key == KeyCode::A); // untouched on failure
    }
}

TEST_SUITE("Platform - input events") {
    TEST_CASE("Key down and up become KeyDown and KeyUp") {
        PlatformFixture f;
        if (!f.Ready()) return;

        f.Key('W', true);
        auto events = f.Poll();
        CHECK(CountOf(events, InputEventType::KeyDown, Code(KeyCode::W)) == 1);

        f.Key('W', false);
        events = f.Poll();
        CHECK(CountOf(events, InputEventType::KeyUp, Code(KeyCode::W)) == 1);
    }

    TEST_CASE("A tap between two polls is one press and one release, in order") {
        PlatformFixture f;
        if (!f.Ready()) return;

        f.Key(VK_SPACE, true);
        f.Key(VK_SPACE, false);
        const auto events = f.Poll();

        int down = -1, up = -1;
        for (int i = 0; i < static_cast<int>(events.size()); ++i) {
            if (events[i].code != Code(KeyCode::Space)) continue;
            if (events[i].type == InputEventType::KeyDown) down = i;
            if (events[i].type == InputEventType::KeyUp) up = i;
        }
        CHECK(CountOf(events, InputEventType::KeyDown, Code(KeyCode::Space)) == 1);
        CHECK(CountOf(events, InputEventType::KeyUp, Code(KeyCode::Space)) == 1);
        CHECK(down >= 0);
        CHECK(down < up);
    }

    TEST_CASE("Auto-repeat is not reported") {
        PlatformFixture f;
        if (!f.Ready()) return;

        f.Key('A', true);
        f.Key('A', true, true);
        f.Key('A', true, true);
        const auto events = f.Poll();
        CHECK(CountOf(events, InputEventType::KeyDown, Code(KeyCode::A)) == 1);
        f.Key('A', false);
        f.Poll();
    }

    TEST_CASE("A release without a press is ignored") {
        PlatformFixture f;
        if (!f.Ready()) return;

        f.Key('D', false); // pressed before the window had focus
        const auto events = f.Poll();
        CHECK(CountOf(events, InputEventType::KeyUp, Code(KeyCode::D)) == 0);
    }

    TEST_CASE("Unmapped keys produce nothing") {
        PlatformFixture f;
        if (!f.Ready()) return;

        f.Key(VK_LWIN, true);
        f.Key(VK_LWIN, false);
        const auto events = f.Poll();
        CHECK(CountOf(events, InputEventType::KeyDown) == 0);
        CHECK(CountOf(events, InputEventType::KeyUp) == 0);
    }

    TEST_CASE("Events are delivered once - the next poll starts empty") {
        PlatformFixture f;
        if (!f.Ready()) return;

        f.Key('S', true);
        CHECK(CountOf(f.Poll(), InputEventType::KeyDown, Code(KeyCode::S)) == 1);
        CHECK(CountOf(f.Poll(), InputEventType::KeyDown, Code(KeyCode::S)) == 0);
        f.Key('S', false);
        f.Poll();
    }

    TEST_CASE("Mouse buttons and wheel") {
        PlatformFixture f;
        if (!f.Ready()) return;

        PostMessageW(f.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, 0);
        PostMessageW(f.hwnd, WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON2), 0);
        PostMessageW(f.hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-2 * WHEEL_DELTA)), 0);
        auto events = f.Poll();
        CHECK(CountOf(events, InputEventType::MouseDown, Code(MouseButton::Left)) == 1);
        CHECK(CountOf(events, InputEventType::MouseDown, Code(MouseButton::X2)) == 1);

        float wheel = 0.f;
        for (const InputEvent& e : events)
            if (e.type == InputEventType::MouseWheel) wheel += e.y;
        CHECK(wheel == doctest::Approx(-2.f));

        PostMessageW(f.hwnd, WM_LBUTTONUP, 0, 0);
        PostMessageW(f.hwnd, WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON2), 0);
        events = f.Poll();
        CHECK(CountOf(events, InputEventType::MouseUp, Code(MouseButton::Left)) == 1);
        CHECK(CountOf(events, InputEventType::MouseUp, Code(MouseButton::X2)) == 1);
        CHECK(GetCapture() != f.hwnd); // capture released with the last button
    }

    TEST_CASE("Focus loss releases everything held, then reports FocusLost") {
        PlatformFixture f;
        if (!f.Ready()) return;

        f.Key('W', true);
        f.Key(VK_SHIFT, true);
        PostMessageW(f.hwnd, WM_RBUTTONDOWN, MK_RBUTTON, 0);
        f.Poll();

        PostMessageW(f.hwnd, WM_KILLFOCUS, 0, 0);
        const auto events = f.Poll();
        CHECK(CountOf(events, InputEventType::KeyUp, Code(KeyCode::W)) == 1);
        CHECK(CountOf(events, InputEventType::KeyUp, Code(KeyCode::Shift)) == 1);
        CHECK(CountOf(events, InputEventType::MouseUp, Code(MouseButton::Right)) == 1);
        REQUIRE(!events.empty());
        CHECK(events.back().type == InputEventType::FocusLost);

        // The real releases arrive later (in another window): not reported twice
        f.Key('W', false);
        CHECK(CountOf(f.Poll(), InputEventType::KeyUp, Code(KeyCode::W)) == 0);
    }

    TEST_CASE("Messages dispatched outside PollEvents are not lost") {
        PlatformFixture f;
        if (!f.Ready()) return;

        // SendMessage runs the window procedure right now, outside a poll —
        // like Windows does during a window drag
        SendMessageW(f.hwnd, WM_KEYDOWN, 'Q', 0);
        const auto events = f.Poll();
        CHECK(CountOf(events, InputEventType::KeyDown, Code(KeyCode::Q)) == 1);
        f.Key('Q', false);
        f.Poll();
    }

    TEST_CASE("Old IsKeyDown API still answers") {
        PlatformFixture f;
        if (!f.Ready()) return;
        // Polls the OS: nothing is held during a test run
        CHECK_FALSE(f.platform->IsKeyDown(KeyCode::F12));
        CHECK_FALSE(f.platform->IsMouseButtonDown(MouseButton::X1));
        CHECK_FALSE(f.platform->IsMouseButtonDown(MouseButton::Count));
    }
}