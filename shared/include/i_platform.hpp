#pragma once

#include "i_module.hpp"
#include "types.hpp"

#include <cstring>

// ── Key codes ──────────────────────────────────────────────────────────────
// One list, used for both the enum and the names (KeyCodeName /
// KeyCodeFromName). The names are what bindings are saved as (Phase 28), so
// renaming an entry breaks saved bindings; adding one anywhere is fine — the
// numeric values are never stored.
#define NOX_KEY_CODES(KEY)                                                                             \
    KEY(A) KEY(B) KEY(C) KEY(D) KEY(E) KEY(F) KEY(G) KEY(H) KEY(I) KEY(J) KEY(K) KEY(L) KEY(M)         \
    KEY(N) KEY(O) KEY(P) KEY(Q) KEY(R) KEY(S) KEY(T) KEY(U) KEY(V) KEY(W) KEY(X) KEY(Y) KEY(Z)         \
    KEY(Digit0) KEY(Digit1) KEY(Digit2) KEY(Digit3) KEY(Digit4)                                        \
    KEY(Digit5) KEY(Digit6) KEY(Digit7) KEY(Digit8) KEY(Digit9)                                        \
    KEY(F1) KEY(F2) KEY(F3) KEY(F4) KEY(F5) KEY(F6) KEY(F7) KEY(F8) KEY(F9) KEY(F10) KEY(F11) KEY(F12) \
    KEY(Space) KEY(Enter) KEY(Escape) KEY(Tab) KEY(Backspace) KEY(CapsLock)                            \
    KEY(Shift) KEY(Ctrl) KEY(Alt)                                                                      \
    KEY(Up) KEY(Down) KEY(Left) KEY(Right)                                                             \
    KEY(Insert) KEY(Delete) KEY(Home) KEY(End) KEY(PageUp) KEY(PageDown)                               \
    KEY(Minus) KEY(Equals) KEY(LeftBracket) KEY(RightBracket) KEY(Semicolon) KEY(Apostrophe)           \
    KEY(Comma) KEY(Period) KEY(Slash) KEY(Backslash) KEY(Grave)                                        \
    KEY(Numpad0) KEY(Numpad1) KEY(Numpad2) KEY(Numpad3) KEY(Numpad4)                                   \
    KEY(Numpad5) KEY(Numpad6) KEY(Numpad7) KEY(Numpad8) KEY(Numpad9)                                   \
    KEY(NumpadAdd) KEY(NumpadSubtract) KEY(NumpadMultiply) KEY(NumpadDivide) KEY(NumpadDecimal)

enum class KeyCode : uint32_t {
#define NOX_KEY_ENUM(name) name,
    NOX_KEY_CODES(NOX_KEY_ENUM)
#undef NOX_KEY_ENUM
    Count
};

enum class MouseButton : uint32_t {
    Left, Right, Middle, X1, X2,
    Count
};

// "W", "Space", "Numpad3"... nullptr for Count or an out-of-range value
inline const char* KeyCodeName(const KeyCode key) {
    static constexpr const char* kNames[] = {
#define NOX_KEY_NAME(name) #name,
        NOX_KEY_CODES(NOX_KEY_NAME)
#undef NOX_KEY_NAME
    };
    const auto index = static_cast<uint32_t>(key);
    return index < static_cast<uint32_t>(KeyCode::Count) ? kNames[index] : nullptr;
}

// Exact, case-sensitive match on the names above
inline bool KeyCodeFromName(const char* name, KeyCode* out) {
    if (!name || !out) return false;
    for (uint32_t i = 0; i < static_cast<uint32_t>(KeyCode::Count); ++i) {
        if (std::strcmp(KeyCodeName(static_cast<KeyCode>(i)), name) == 0) {
            *out = static_cast<KeyCode>(i);
            return true;
        }
    }
    return false;
}

struct MousePosition {
    int32_t x;
    int32_t y;
};

// ── Input events (Phase 28) ────────────────────────────────────────────────
// What happened since the previous PollEvents, in order. engine.input builds
// actions from these; "pressed this frame" comes from the events, so a key
// that goes down and up between two frames is still seen exactly once.
enum class InputEventType : uint8_t {
    KeyDown,     // code = KeyCode. First press only: auto-repeat is not reported
    KeyUp,       // code = KeyCode
    MouseDown,   // code = MouseButton
    MouseUp,     // code = MouseButton
    MouseWheel,  // y = notches (+ away from the user), x = horizontal notches
    MouseDelta,  // x, y = raw mouse movement in counts (not pixels, no acceleration); one per poll
    FocusLost,   // after KeyUp / MouseUp for everything that was held
    FocusGained,
};

struct InputEvent {
    InputEventType type = InputEventType::KeyDown;
    uint32_t       code = 0;
    float          x    = 0.f;
    float          y    = 0.f;
};

struct IPlatform : IModule {
    virtual bool Init() = 0;

    // Window
    virtual bool OpenWindow(const char* title, uint32_t width, uint32_t height) = 0;
    virtual void PollEvents() = 0;
    virtual bool ShouldClose() = 0;
    virtual void* GetWindowHandle() = 0;

    // Input — immediate state (the editor camera). Polls the OS, so it also
    // answers when the window isn't focused.
    virtual bool IsKeyDown(KeyCode key) = 0;
    virtual bool IsMouseButtonDown(MouseButton btn) = 0;
    virtual MousePosition GetMousePosition() = 0;

    // Input — events since the previous PollEvents (Phase 28). *out points
    // into the platform and stays valid until the next PollEvents. Default:
    // no events, so test fakes don't have to implement it.
    virtual uint32_t GetInputEvents(const InputEvent** out) {
        if (out) *out = nullptr;
        return 0;
    }
};