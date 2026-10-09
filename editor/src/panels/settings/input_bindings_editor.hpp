#pragma once

#include "binding_capture.hpp"
#include "i_input.hpp"
#include "i_platform.hpp"
#include "input_bindings.hpp"

#include <cstddef>
#include <string>

// ── InputBindingsEditor (Phase 28, Step 5) ─────────────────────────────────
// The Project Settings page for settings.Project.Input: a list of actions,
// each with its bindings, instead of one line of text.
//
//   - Add / remove / rename actions, change their type
//   - Add a binding from a menu (key, key axis, WASD-style keys, mouse button,
//     mouse movement, wheel, gamepad button, gamepad axis)
//   - Click a key / button slot and press what it should be ("press to bind";
//     Escape cancels). Gamepad slots listen to the pad.
//   - Per binding options: scale, dead zone, invert X / Y, normalize
//   - "Edit as text" shows the raw text (input_bindings.hpp), for anything
//     the list can't do — e.g. binding Escape
//
// It edits the text through InputBindings::Parse / Format, so what it writes
// is exactly what the editor and game.exe read. Text that can't be fully
// read is reported; editing in the list then drops the unreadable parts.
//
// While a slot listens, ImGui gets no keyboard (so pressing Delete or W binds
// the key instead of deleting the selection or switching the gizmo). Tick()
// runs once per frame from main.cpp and stops a capture whose window is no
// longer drawn, so the keyboard is never left off.
class InputBindingsEditor {
public:
    InputBindingsEditor() = default;
    ~InputBindingsEditor() { StopCapture(); }

    InputBindingsEditor(const InputBindingsEditor&)            = delete;
    InputBindingsEditor& operator=(const InputBindingsEditor&) = delete;

    void SetPlatform(IPlatform* platform) { m_platform = platform; }
    void SetInput(IInput* input) { m_input = input; }

    // Draws the page for the bindings text in text[size]. True when it wrote
    // a new text into the buffer.
    bool Draw(char* text, size_t size);

    // Once per frame, before ImGui draws
    void Tick();

    // Ends a capture and gives ImGui its keyboard back (also on shutdown)
    void StopCapture();

private:
    bool DrawText(char* text, size_t size);
    bool DrawActions(InputBindings::Set& set);
    bool DrawBinding(InputBindings::Action& action, size_t actionIndex, size_t bindingIndex, bool* remove);
    bool DrawAddBinding(InputBindings::Action& action, size_t actionIndex);
    bool UpdateCapture(InputBindings::Set& set);

    void StartCapture(BindingCapture::Kind kind, size_t action, size_t binding, uint32_t slot);
    [[nodiscard]] bool IsCapturing(size_t action, size_t binding, uint32_t slot) const;

    IPlatform* m_platform = nullptr;
    IInput*    m_input    = nullptr;

    bool m_textMode = false;
    std::string m_message; // last refused edit (text too long, name taken)

    BindingCapture m_capture;
    size_t         m_captureAction  = 0;
    size_t         m_captureBinding = 0;
    uint32_t       m_captureSlot    = 0;
    bool           m_drawnSinceTick = false;
    bool           m_setImGuiFlag   = false; // we set NoKeyboard, so we clear it again
};