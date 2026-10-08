#include "input_bindings_editor.hpp"

#include <imgui.h>

#include <cstdio>
#include <cstring>

namespace {

const ImVec4 kWarning = {1.00f, 0.75f, 0.30f, 1.f};
const ImVec4 kError   = {1.00f, 0.40f, 0.40f, 1.f};

constexpr const char* kTypeNames[] = {"Button", "Axis1D", "Axis2D"};

// What a binding of this source holds in keys[]: how many slots, of which kind
uint32_t SlotCount(const BindingSource source) {
    switch (source) {
        case BindingSource::Key:           return 1;
        case BindingSource::KeyAxis1D:     return 2;
        case BindingSource::KeyAxis2D:     return 4;
        case BindingSource::MouseButton:   return 1;
        case BindingSource::GamepadButton: return 1;
        case BindingSource::GamepadAxis:   return 1;
        default:                           return 0;
    }
}

BindingCapture::Kind SlotKind(const BindingSource source) {
    switch (source) {
        case BindingSource::MouseButton:   return BindingCapture::Kind::MouseButton;
        case BindingSource::GamepadButton: return BindingCapture::Kind::PadButton;
        case BindingSource::GamepadAxis:   return BindingCapture::Kind::PadAxis;
        default:                           return BindingCapture::Kind::Key;
    }
}

const char* SourceLabel(const BindingSource source) {
    switch (source) {
        case BindingSource::Key:           return "Key";
        case BindingSource::KeyAxis1D:     return "Key axis";
        case BindingSource::KeyAxis2D:     return "Keys";
        case BindingSource::MouseButton:   return "Mouse";
        case BindingSource::MouseDelta:    return "Mouse movement";
        case BindingSource::MouseWheel:    return "Wheel";
        case BindingSource::GamepadButton: return "Pad";
        case BindingSource::GamepadAxis:   return "Pad axis";
    }
    return "?";
}

const char* SlotHint(const BindingSource source, const uint32_t slot) {
    if (source == BindingSource::KeyAxis1D) return slot == 0 ? "negative" : "positive";
    if (source == BindingSource::KeyAxis2D) {
        constexpr const char* kDirections[] = {"up", "down", "left", "right"};
        return slot < 4 ? kDirections[slot] : "";
    }
    return nullptr;
}

constexpr const char* kMouseButtonNames[] = {"Left", "Right", "Middle", "X1", "X2"};

const char* SlotName(const BindingSource source, const uint32_t code) {
    switch (source) {
        case BindingSource::MouseButton:
            return code < static_cast<uint32_t>(MouseButton::Count) ? kMouseButtonNames[code] : "?";
        case BindingSource::GamepadButton: {
            const char* name = GamepadButtonName(static_cast<GamepadButton>(code));
            return name ? name : "?";
        }
        case BindingSource::GamepadAxis: {
            const char* name = GamepadAxisName(static_cast<GamepadAxis>(code));
            return name ? name : "?";
        }
        default: {
            const char* name = KeyCodeName(static_cast<KeyCode>(code));
            return name ? name : "?";
        }
    }
}

// Valid, unique, and something Parse accepts back
bool IsUsableName(const InputBindings::Set& set, const char* name, const size_t self) {
    const size_t length = std::strlen(name);
    if (length == 0 || length > 63) return false;
    if (std::strpbrk(name, "(),=:;") != nullptr) return false;
    if (name[0] == ' ' || name[length - 1] == ' ') return false; // Parse trims them
    for (size_t i = 0; i < set.actions.size(); ++i)
        if (i != self && set.actions[i].name == name) return false;
    return true;
}

std::string UniqueName(const InputBindings::Set& set, const char* base) {
    for (int n = 1;; ++n) {
        const std::string name = n == 1 ? std::string(base) : std::string(base) + std::to_string(n);
        if (IsUsableName(set, name.c_str(), set.actions.size())) return name;
    }
}

struct NewBinding {
    const char*  label;
    InputBinding binding;
    bool         capture; // listen for slot 0 right away
};

} // namespace

// ── Per frame ──────────────────────────────────────────────────────────────

void InputBindingsEditor::Tick() {
    // The page wasn't drawn last frame (window closed, other category):
    // stop listening, or the keyboard would stay off
    if (m_capture.IsActive() && !m_drawnSinceTick) StopCapture();
    m_drawnSinceTick = false;
}

void InputBindingsEditor::StartCapture(const BindingCapture::Kind kind, const size_t action, const size_t binding,
                                       const uint32_t slot) {
    m_capture.Begin(kind);
    m_captureAction  = action;
    m_captureBinding = binding;
    m_captureSlot    = slot;

    if (ImGui::GetCurrentContext()) {
        ImGuiIO& io = ImGui::GetIO();
        if (!(io.ConfigFlags & ImGuiConfigFlags_NoKeyboard)) {
            io.ConfigFlags |= ImGuiConfigFlags_NoKeyboard;
            m_setImGuiFlag = true;
        }
    }
}

void InputBindingsEditor::StopCapture() {
    m_capture.Cancel();
    if (m_setImGuiFlag && ImGui::GetCurrentContext()) ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoKeyboard;
    m_setImGuiFlag = false;
}

bool InputBindingsEditor::IsCapturing(const size_t action, const size_t binding, const uint32_t slot) const {
    return m_capture.IsActive() && m_captureAction == action && m_captureBinding == binding && m_captureSlot == slot;
}

bool InputBindingsEditor::UpdateCapture(InputBindings::Set& set) {
    if (!m_capture.IsActive()) return false;

    BindingCapture::Held held;
    if (m_platform) {
        for (uint32_t i = 0; i < static_cast<uint32_t>(KeyCode::Count); ++i)
            held.keys[i] = m_platform->IsKeyDown(static_cast<KeyCode>(i));
        for (uint32_t i = 0; i < static_cast<uint32_t>(MouseButton::Count); ++i)
            held.buttons[i] = m_platform->IsMouseButtonDown(static_cast<MouseButton>(i));
    }
    if (m_input) held.pad = m_input->GamepadReading();

    uint32_t code = 0;
    switch (m_capture.Update(held, &code)) {
        case BindingCapture::Result::Captured: {
            StopCapture();
            if (m_captureAction >= set.actions.size()) return false;
            auto& bindings = set.actions[m_captureAction].bindings;
            if (m_captureBinding >= bindings.size() || m_captureSlot >= 4) return false;
            bindings[m_captureBinding].keys[m_captureSlot] = code;
            return true;
        }
        case BindingCapture::Result::Cancelled:
            StopCapture();
            return false;
        default:
            return false;
    }
}

// ── Draw ───────────────────────────────────────────────────────────────────

bool InputBindingsEditor::Draw(char* text, const size_t size) {
    m_drawnSinceTick = true;

    InputBindings::Set       set;
    std::vector<std::string> warnings;
    InputBindings::Parse(text, &set, &warnings);

    ImGui::TextDisabled("Game code reads these as ctx.input->Pressed(InputAction(\"Jump\")). Applied when Play starts.");
    if (ImGui::Checkbox("Edit as text", &m_textMode)) StopCapture();

    if (!warnings.empty()) {
        for (const std::string& warning : warnings) ImGui::TextColored(kWarning, "%s", warning.c_str());
        if (!m_textMode)
            ImGui::TextColored(kWarning, "Editing in the list removes the parts above. Fix them with Edit as text.");
    }
    if (!m_message.empty()) ImGui::TextColored(kError, "%s", m_message.c_str());
    ImGui::Separator();

    if (m_textMode) return DrawText(text, size);

    bool edited = UpdateCapture(set);
    edited |= DrawActions(set);
    if (!edited) return false;

    const std::string written = InputBindings::Format(set);
    if (written.size() >= size) {
        m_message = "Not applied: the bindings would be longer than " + std::to_string(size - 1) + " characters";
        return false;
    }
    m_message.clear();
    std::memset(text, 0, size);
    std::memcpy(text, written.data(), written.size());
    return true;
}

bool InputBindingsEditor::DrawText(char* text, const size_t size) {
    ImGui::TextDisabled("Actions separated by ';'. See input_bindings.hpp for the syntax.");
    return ImGui::InputTextMultiline("##bindings", text, size, ImVec2(-1.f, ImGui::GetTextLineHeight() * 14.f));
}

bool InputBindingsEditor::DrawActions(InputBindings::Set& set) {
    bool   edited = false;
    size_t remove = set.actions.size();

    for (size_t i = 0; i < set.actions.size(); ++i) {
        InputBindings::Action& action = set.actions[i];
        ImGui::PushID(static_cast<int>(i));

        // Name, type, remove
        char name[64] = {};
        std::snprintf(name, sizeof(name), "%s", action.name.c_str());
        ImGui::SetNextItemWidth(160.f);
        if (ImGui::InputText("##name", name, sizeof(name))) {
            if (IsUsableName(set, name, i)) {
                action.name = name;
                edited      = true;
                m_message.clear();
            } else {
                m_message = "Action names must be unique, 1 to 63 characters, without ( ) , = : ;";
            }
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100.f);
        int type = static_cast<int>(action.type);
        if (ImGui::Combo("##type", &type, kTypeNames, 3)) {
            action.type = static_cast<ActionType>(type);
            edited      = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove action")) remove = i;

        // Bindings
        ImGui::Indent();
        size_t removeBinding = action.bindings.size();
        for (size_t j = 0; j < action.bindings.size(); ++j) {
            bool removeThis = false;
            ImGui::PushID(static_cast<int>(j));
            edited |= DrawBinding(action, i, j, &removeThis);
            ImGui::PopID();
            if (removeThis) removeBinding = j;
        }
        if (removeBinding < action.bindings.size()) {
            if (m_capture.IsActive() && m_captureAction == i) StopCapture();
            action.bindings.erase(action.bindings.begin() + static_cast<std::ptrdiff_t>(removeBinding));
            edited = true;
        }
        edited |= DrawAddBinding(action, i);
        ImGui::Unindent();

        ImGui::Spacing();
        ImGui::PopID();
    }

    if (remove < set.actions.size()) {
        StopCapture(); // indexes shift
        set.actions.erase(set.actions.begin() + static_cast<std::ptrdiff_t>(remove));
        edited = true;
    }

    if (ImGui::Button("+ Action")) {
        InputBindings::Action action;
        action.name = UniqueName(set, "NewAction");
        action.type = ActionType::Button;
        set.actions.push_back(std::move(action));
        edited = true;
    }
    return edited;
}

bool InputBindingsEditor::DrawBinding(InputBindings::Action& action, const size_t actionIndex,
                                      const size_t bindingIndex, bool* remove) {
    InputBinding& binding = action.bindings[bindingIndex];
    bool          edited  = false;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(SourceLabel(binding.source));

    // One button per slot: click, then press the key / button / stick
    const uint32_t slots = SlotCount(binding.source);
    for (uint32_t s = 0; s < slots; ++s) {
        ImGui::SameLine();
        ImGui::PushID(static_cast<int>(s));
        const bool  listening = IsCapturing(actionIndex, bindingIndex, s);
        const char* label     = listening ? "Press..." : SlotName(binding.source, binding.keys[s]);
        if (listening) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ImGui::Button(label)) {
            if (listening) StopCapture();
            else StartCapture(SlotKind(binding.source), actionIndex, bindingIndex, s);
        }
        if (listening) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            const char* what = binding.source == BindingSource::MouseButton     ? "mouse button"
                               : binding.source == BindingSource::GamepadButton ? "gamepad button"
                               : binding.source == BindingSource::GamepadAxis   ? "stick or trigger"
                                                                                : "key";
            const char* hint = SlotHint(binding.source, s);
            if (listening) ImGui::SetTooltip("Press a %s (Escape cancels)", what);
            else if (hint) ImGui::SetTooltip("Click, then press a %s - %s", what, hint);
            else ImGui::SetTooltip("Click, then press a %s", what);
        }
        ImGui::PopID();
    }

    // Options: scale, dead zone, invert, normalize
    ImGui::SameLine();
    if (ImGui::SmallButton("Options")) ImGui::OpenPopup("options");
    if (ImGui::BeginPopup("options")) {
        ImGui::SetNextItemWidth(120.f);
        edited |= ImGui::DragFloat("Scale", &binding.scale, 0.01f, -100.f, 100.f, "%.3f");
        ImGui::SetNextItemWidth(120.f);
        edited |= ImGui::SliderFloat("Dead zone", &binding.deadZone, 0.f, 0.95f, "%.2f");
        bool invertX   = (binding.flags & BindingFlag_InvertX) != 0;
        bool invertY   = (binding.flags & BindingFlag_InvertY) != 0;
        bool normalize = (binding.flags & BindingFlag_Normalize) != 0;
        bool flagEdit  = ImGui::Checkbox("Invert X", &invertX);
        flagEdit |= ImGui::Checkbox("Invert Y", &invertY);
        flagEdit |= ImGui::Checkbox("Normalize (length at most 1)", &normalize);
        if (flagEdit) {
            binding.flags = static_cast<uint8_t>((invertX ? BindingFlag_InvertX : 0) |
                                                 (invertY ? BindingFlag_InvertY : 0) |
                                                 (normalize ? BindingFlag_Normalize : 0));
            edited = true;
        }
        ImGui::EndPopup();
    }

    ImGui::SameLine();
    if (ImGui::SmallButton("x")) *remove = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove this binding");
    return edited;
}

bool InputBindingsEditor::DrawAddBinding(InputBindings::Action& action, const size_t actionIndex) {
    if (ImGui::SmallButton("+ Binding")) ImGui::OpenPopup("add");
    if (!ImGui::BeginPopup("add")) return false;

    const NewBinding choices[] = {
        {"Key", InputBinding::FromKey(KeyCode::Space), true},
        {"Key axis (two keys, -1..1)", InputBinding::FromKeyAxis(KeyCode::Q, KeyCode::E), false},
        {"Keys (four keys, 2D)", InputBinding::FromKeys2D(KeyCode::W, KeyCode::S, KeyCode::A, KeyCode::D), false},
        {"Mouse button", InputBinding::FromMouseButton(MouseButton::Left), true},
        {"Mouse movement", InputBinding::FromMouseDelta(), false},
        {"Mouse wheel", InputBinding::FromMouseWheel(), false},
        {"Gamepad button", InputBinding::FromGamepadButton(GamepadButton::A), true},
        {"Gamepad stick or trigger", InputBinding::FromGamepadAxis(GamepadAxis::LeftStick), true},
    };

    bool added = false;
    for (const NewBinding& choice : choices) {
        if (!ImGui::MenuItem(choice.label)) continue;
        action.bindings.push_back(choice.binding);
        if (choice.capture)
            StartCapture(SlotKind(choice.binding.source), actionIndex, action.bindings.size() - 1, 0);
        added = true;
    }
    ImGui::EndPopup();
    return added;
}