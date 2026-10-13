#pragma once

#include "i_module.hpp"
#include "types.hpp"

#include <cstring>

/// @file
/// Platform module interface (engine.platform): window, OS input and key codes.

/// X-macro listing every key code, used for both the KeyCode enum and the names.
///
/// The names (KeyCodeName(), KeyCodeFromName()) are what input bindings are
/// saved as, so renaming an entry breaks saved bindings. Adding an entry
/// anywhere is fine: the numeric values are never stored.
/// @param KEY Macro applied to each key name.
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

/// Keyboard keys. The values are generated from #NOX_KEY_CODES; see there for the full list.
enum class KeyCode : uint32_t {
#define NOX_KEY_ENUM(name) name,
    NOX_KEY_CODES(NOX_KEY_ENUM)
#undef NOX_KEY_ENUM
    Count ///< Number of key codes; not a valid key.
};

/// Mouse buttons.
enum class MouseButton : uint32_t {
    Left,   ///< Left button.
    Right,  ///< Right button.
    Middle, ///< Middle button / wheel click.
    X1,     ///< First side button (usually "back").
    X2,     ///< Second side button (usually "forward").
    Count   ///< Number of buttons; not a valid button.
};

/// Returns the name of a key code, e.g. "W", "Space" or "Numpad3".
/// @param key Key to name.
/// @return The name, or nullptr for KeyCode::Count or an out-of-range value.
inline const char* KeyCodeName(const KeyCode key) {
    static constexpr const char* kNames[] = {
#define NOX_KEY_NAME(name) #name,
        NOX_KEY_CODES(NOX_KEY_NAME)
#undef NOX_KEY_NAME
    };
    const auto index = static_cast<uint32_t>(key);
    return index < static_cast<uint32_t>(KeyCode::Count) ? kNames[index] : nullptr;
}

/// Looks up a key code by name (exact, case-sensitive match on KeyCodeName()).
/// @param name     Name to look up.
/// @param[out] out Receives the key code on success; untouched on failure.
/// @return False if @p name or @p out is null or no key has that name.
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

/// Mouse position in window client coordinates (pixels).
struct MousePosition {
    int32_t x; ///< Horizontal position.
    int32_t y; ///< Vertical position.
};

/// Kind of InputEvent.
///
/// The meaning of InputEvent::code, InputEvent::x and InputEvent::y depends on the type.
enum class InputEventType : uint8_t {
    KeyDown,     ///< `code` = KeyCode. First press only: auto-repeat is not reported.
    KeyUp,       ///< `code` = KeyCode.
    MouseDown,   ///< `code` = MouseButton.
    MouseUp,     ///< `code` = MouseButton.
    MouseWheel,  ///< `y` = notches (+ away from the user), `x` = horizontal notches.
    MouseDelta,  ///< `x`, `y` = raw mouse movement in counts (not pixels, no acceleration); one per poll.
    FocusLost,   ///< Sent after KeyUp / MouseUp for everything that was held.
    FocusGained, ///< The window got focus back.
};

/// One OS input event since the previous IPlatform::PollEvents, in order.
///
/// engine.input builds actions from these. "Pressed this frame" comes from the
/// events, so a key that goes down and up between two frames is still seen
/// exactly once.
struct InputEvent {
    InputEventType type = InputEventType::KeyDown; ///< What happened.
    uint32_t       code = 0;                       ///< KeyCode or MouseButton, depending on #type.
    float          x    = 0.f;                     ///< Horizontal value, depending on #type.
    float          y    = 0.f;                     ///< Vertical value, depending on #type.
};

/// Window and raw OS input.
///
/// Implemented by engine.platform (Win32).
struct IPlatform : IModule {
    /// Initialises the platform layer.
    /// @return False if initialisation failed.
    virtual bool Init() = 0;

    /// @name Window
    /// @{

    /// Opens the main window.
    /// @param title  Window title.
    /// @param width  Client width in pixels.
    /// @param height Client height in pixels.
    /// @return False if the window could not be created.
    virtual bool OpenWindow(const char* title, uint32_t width, uint32_t height) = 0;

    /// Processes pending OS messages and collects this frame's input events.
    ///
    /// Call once per frame; GetInputEvents() returns what this call collected.
    virtual void PollEvents() = 0;

    /// Returns whether the user asked to close the window.
    /// @return True once the window has been closed.
    virtual bool ShouldClose() = 0;

    /// Returns the native window handle.
    /// @return The HWND, as void* so Win32 types don't cross the module boundary.
    virtual void* GetWindowHandle() = 0;

    /// @}

    /// @name Input: immediate state
    /// Used by the editor camera. These poll the OS directly, so they also
    /// answer when the window isn't focused.
    /// @{

    /// Returns whether a key is currently held.
    /// @param key Key to check.
    /// @return True while the key is down.
    virtual bool IsKeyDown(KeyCode key) = 0;

    /// Returns whether a mouse button is currently held.
    /// @param btn Button to check.
    /// @return True while the button is down.
    virtual bool IsMouseButtonDown(MouseButton btn) = 0;

    /// Returns the current mouse position.
    /// @return Position in window client coordinates.
    virtual MousePosition GetMousePosition() = 0;

    /// @}

    /// @name Input: events
    /// @{

    /// Returns the input events collected by the last PollEvents().
    ///
    /// The default implementation reports no events, so test fakes don't have
    /// to implement it.
    /// @param[out] out Receives a pointer to the events. It points into the
    ///                 platform and stays valid until the next PollEvents().
    /// @return Number of events.
    virtual uint32_t GetInputEvents(const InputEvent** out) {
        if (out) *out = nullptr;
        return 0;
    }

    /// @}
};