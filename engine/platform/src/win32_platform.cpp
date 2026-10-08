#include "i_platform.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <windowsx.h> // GET_WHEEL_DELTA_WPARAM, GET_XBUTTON_WPARAM

#include <vector>

class Win32Platform : public IPlatform {
public:
    Win32Platform() { BuildKeyTable(); }

    bool Init() override { return true; }

    void Shutdown() override {
        if (m_rawInputRegistered) {
            RAWINPUTDEVICE device = {};
            device.usUsagePage = 0x01; // generic desktop
            device.usUsage     = 0x02; // mouse
            device.dwFlags     = RIDEV_REMOVE;
            device.hwndTarget  = nullptr;
            RegisterRawInputDevices(&device, 1, sizeof(device));
            m_rawInputRegistered = false;
        }
        if (m_hwnd) {
            DestroyWindow(m_hwnd);
            m_hwnd = nullptr;
        }
        UnregisterClassW(k_className, m_hinstance);
    }

    bool OpenWindow(const char* title, uint32_t width, uint32_t height) override {
        m_hinstance = GetModuleHandleW(nullptr);

        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = m_hinstance;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = k_className;
        if (!RegisterClassExW(&wc)) return false;

        wchar_t wide_title[256] = {};
        MultiByteToWideChar(CP_UTF8, 0, title, -1, wide_title, 256);

        RECT rect = {0, 0, (LONG) width, (LONG) height};
        AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);

        m_hwnd = CreateWindowExW(0, k_className, wide_title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                 rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, m_hinstance, this);
        if (!m_hwnd) return false;

        // Raw mouse movement (WM_INPUT) for MouseDelta: unaccelerated, and it
        // keeps coming when the cursor is pinned at a screen edge. No
        // RIDEV_NOLEGACY: WM_MOUSEMOVE and button messages still arrive, so
        // ImGui and the cursor work as before.
        RAWINPUTDEVICE device = {};
        device.usUsagePage = 0x01; // generic desktop
        device.usUsage     = 0x02; // mouse
        device.dwFlags     = 0;
        device.hwndTarget  = m_hwnd;
        m_rawInputRegistered = RegisterRawInputDevices(&device, 1, sizeof(device)) != FALSE;

        ShowWindow(m_hwnd, SW_SHOW);
        UpdateWindow(m_hwnd);
        return true;
    }

    void PollEvents() override {
        MSG msg = {};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        // Raw movement is summed over the poll: one MouseDelta per frame
        if (m_rawDx != 0 || m_rawDy != 0) {
            Push({InputEventType::MouseDelta, 0, static_cast<float>(m_rawDx), static_cast<float>(m_rawDy)});
            m_rawDx = 0;
            m_rawDy = 0;
        }

        // Publish. Messages can also arrive outside PollEvents (Windows
        // dispatches during a window drag or a modal loop); those collect in
        // m_pending and are published by the next poll, never dropped.
        m_published.swap(m_pending);
        m_pending.clear();
    }

    bool ShouldClose() override { return m_shouldClose; }
    void* GetWindowHandle() override { return m_hwnd; }

    bool IsKeyDown(KeyCode key) override {
        int vk = ToVk(key);
        return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    bool IsMouseButtonDown(MouseButton btn) override {
        int vk = 0;
        switch (btn) {
            case MouseButton::Left:   vk = VK_LBUTTON; break;
            case MouseButton::Right:  vk = VK_RBUTTON; break;
            case MouseButton::Middle: vk = VK_MBUTTON; break;
            case MouseButton::X1:     vk = VK_XBUTTON1; break;
            case MouseButton::X2:     vk = VK_XBUTTON2; break;
            default: return false;
        }
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    MousePosition GetMousePosition() override {
        POINT p = {};
        GetCursorPos(&p);
        ScreenToClient(m_hwnd, &p);
        return {p.x, p.y};
    }

    uint32_t GetInputEvents(const InputEvent** out) override {
        if (out) *out = m_published.empty() ? nullptr : m_published.data();
        return static_cast<uint32_t>(m_published.size());
    }

private:
    static constexpr const wchar_t* k_className = L"nox_window";

    // Nobody polling (a stalled host) must not grow the queue forever. 4096
    // is minutes of normal typing; past it new events are dropped, and the
    // held-state below still releases everything on focus loss.
    static constexpr size_t k_maxPending = 4096;

    static constexpr uint32_t k_keyCount    = static_cast<uint32_t>(KeyCode::Count);
    static constexpr uint32_t k_buttonCount = static_cast<uint32_t>(MouseButton::Count);
    static constexpr uint32_t k_noKey       = 0xFFFFFFFFu;

    HINSTANCE m_hinstance = nullptr;
    HWND m_hwnd = nullptr;
    bool m_shouldClose = false;
    bool m_rawInputRegistered = false;

    std::vector<InputEvent> m_pending;   // collected by the window procedure
    std::vector<InputEvent> m_published; // what GetInputEvents returns until the next poll
    long m_rawDx = 0;
    long m_rawDy = 0;

    // What the events say is held — so focus loss can release exactly that
    bool m_keyHeld[k_keyCount] = {};
    bool m_buttonHeld[k_buttonCount] = {};

    uint32_t m_vkToKey[256] = {}; // virtual-key code -> KeyCode, k_noKey if unmapped

    void Push(const InputEvent& event) {
        if (m_pending.size() < k_maxPending) m_pending.push_back(event);
    }

    // ── Key table ──────────────────────────────────────────────────────────
    void BuildKeyTable() {
        for (uint32_t& entry : m_vkToKey) entry = k_noKey;
        for (uint32_t i = 0; i < k_keyCount; ++i) {
            const int vk = ToVk(static_cast<KeyCode>(i));
            if (vk > 0 && vk < 256) m_vkToKey[vk] = i;
        }
        // Left / right variants arrive as the generic key in WM_KEYDOWN, but
        // map them too in case a message carries the specific one
        m_vkToKey[VK_LSHIFT]   = m_vkToKey[VK_RSHIFT]   = static_cast<uint32_t>(KeyCode::Shift);
        m_vkToKey[VK_LCONTROL] = m_vkToKey[VK_RCONTROL] = static_cast<uint32_t>(KeyCode::Ctrl);
        m_vkToKey[VK_LMENU]    = m_vkToKey[VK_RMENU]    = static_cast<uint32_t>(KeyCode::Alt);
    }

    static int ToVk(KeyCode key) {
        const auto k = static_cast<uint32_t>(key);
        if (k <= static_cast<uint32_t>(KeyCode::Z)) return 'A' + static_cast<int>(k);
        if (k >= static_cast<uint32_t>(KeyCode::Digit0) && k <= static_cast<uint32_t>(KeyCode::Digit9))
            return '0' + static_cast<int>(k - static_cast<uint32_t>(KeyCode::Digit0));
        if (k >= static_cast<uint32_t>(KeyCode::F1) && k <= static_cast<uint32_t>(KeyCode::F12))
            return VK_F1 + static_cast<int>(k - static_cast<uint32_t>(KeyCode::F1));
        if (k >= static_cast<uint32_t>(KeyCode::Numpad0) && k <= static_cast<uint32_t>(KeyCode::Numpad9))
            return VK_NUMPAD0 + static_cast<int>(k - static_cast<uint32_t>(KeyCode::Numpad0));

        switch (key) {
            case KeyCode::Space:          return VK_SPACE;
            case KeyCode::Enter:          return VK_RETURN;
            case KeyCode::Escape:         return VK_ESCAPE;
            case KeyCode::Tab:            return VK_TAB;
            case KeyCode::Backspace:      return VK_BACK;
            case KeyCode::CapsLock:       return VK_CAPITAL;
            case KeyCode::Shift:          return VK_SHIFT;
            case KeyCode::Ctrl:           return VK_CONTROL;
            case KeyCode::Alt:            return VK_MENU;
            case KeyCode::Up:             return VK_UP;
            case KeyCode::Down:           return VK_DOWN;
            case KeyCode::Left:           return VK_LEFT;
            case KeyCode::Right:          return VK_RIGHT;
            case KeyCode::Insert:         return VK_INSERT;
            case KeyCode::Delete:         return VK_DELETE;
            case KeyCode::Home:           return VK_HOME;
            case KeyCode::End:            return VK_END;
            case KeyCode::PageUp:         return VK_PRIOR;
            case KeyCode::PageDown:       return VK_NEXT;
            case KeyCode::Minus:          return VK_OEM_MINUS;
            case KeyCode::Equals:         return VK_OEM_PLUS; // the =/+ key
            case KeyCode::LeftBracket:    return VK_OEM_4;
            case KeyCode::RightBracket:   return VK_OEM_6;
            case KeyCode::Semicolon:      return VK_OEM_1;
            case KeyCode::Apostrophe:     return VK_OEM_7;
            case KeyCode::Comma:          return VK_OEM_COMMA;
            case KeyCode::Period:         return VK_OEM_PERIOD;
            case KeyCode::Slash:          return VK_OEM_2;
            case KeyCode::Backslash:      return VK_OEM_5;
            case KeyCode::Grave:          return VK_OEM_3;
            case KeyCode::NumpadAdd:      return VK_ADD;
            case KeyCode::NumpadSubtract: return VK_SUBTRACT;
            case KeyCode::NumpadMultiply: return VK_MULTIPLY;
            case KeyCode::NumpadDivide:   return VK_DIVIDE;
            case KeyCode::NumpadDecimal:  return VK_DECIMAL;
            default:                      return 0;
        }
    }

    // ── Event handlers ─────────────────────────────────────────────────────
    void OnKey(const WPARAM vk, const LPARAM lp, const bool down) {
        if (vk >= 256) return;
        const uint32_t key = m_vkToKey[vk];
        if (key == k_noKey) return;

        if (down) {
            // Bit 30: the key was already down — auto-repeat. Also ignore a
            // down we already reported (e.g. both Shift keys pressed).
            if ((lp & (1 << 30)) != 0 || m_keyHeld[key]) return;
            m_keyHeld[key] = true;
            Push({InputEventType::KeyDown, key});
        } else {
            if (!m_keyHeld[key]) return; // pressed before we had focus
            m_keyHeld[key] = false;
            Push({InputEventType::KeyUp, key});
        }
    }

    void OnButton(const MouseButton button, const bool down) {
        const auto index = static_cast<uint32_t>(button);
        if (index >= k_buttonCount || m_buttonHeld[index] == down) return;
        m_buttonHeld[index] = down;
        Push({down ? InputEventType::MouseDown : InputEventType::MouseUp, index});

        // Keep receiving the release when the cursor leaves the window while a
        // button is held — otherwise the button would stay down. ImGui does
        // the same in the editor; capturing twice is harmless.
        bool anyHeld = false;
        for (const bool held : m_buttonHeld) anyHeld |= held;
        if (anyHeld && GetCapture() != m_hwnd) SetCapture(m_hwnd);
        if (!anyHeld && GetCapture() == m_hwnd) ReleaseCapture();
    }

    void OnRawInput(const LPARAM lp) {
        RAWINPUT raw  = {};
        UINT     size = sizeof(raw);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) ==
            static_cast<UINT>(-1))
            return;
        if (raw.header.dwType != RIM_TYPEMOUSE) return;
        if (raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) return; // tablets / remote desktop: not a delta
        m_rawDx += raw.data.mouse.lLastX;
        m_rawDy += raw.data.mouse.lLastY;
    }

    // Everything held is released before FocusLost, so nothing stays stuck
    // down after Alt+Tab (the release happens in another window)
    void OnFocusLost() {
        for (uint32_t i = 0; i < k_keyCount; ++i) {
            if (!m_keyHeld[i]) continue;
            m_keyHeld[i] = false;
            Push({InputEventType::KeyUp, i});
        }
        for (uint32_t i = 0; i < k_buttonCount; ++i) {
            if (!m_buttonHeld[i]) continue;
            m_buttonHeld[i] = false;
            Push({InputEventType::MouseUp, i});
        }
        if (GetCapture() == m_hwnd) ReleaseCapture();
        m_rawDx = 0;
        m_rawDy = 0;
        Push({InputEventType::FocusLost});
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        Win32Platform* self = nullptr;

        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<Win32Platform*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        else { self = reinterpret_cast<Win32Platform*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)); }

        if (self) {
            // Input messages are recorded and then passed on to
            // DefWindowProc, so Alt+F4, the Alt menu and F10 keep working
            switch (msg) {
                case WM_CLOSE: self->m_shouldClose = true;
                    return 0;
                case WM_DESTROY: PostQuitMessage(0);
                    return 0;

                case WM_KEYDOWN:
                case WM_SYSKEYDOWN: self->OnKey(wp, lp, true); break;
                case WM_KEYUP:
                case WM_SYSKEYUP:   self->OnKey(wp, lp, false); break;

                case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: self->OnButton(MouseButton::Left, true); break;
                case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: self->OnButton(MouseButton::Right, true); break;
                case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: self->OnButton(MouseButton::Middle, true); break;
                case WM_LBUTTONUP: self->OnButton(MouseButton::Left, false); break;
                case WM_RBUTTONUP: self->OnButton(MouseButton::Right, false); break;
                case WM_MBUTTONUP: self->OnButton(MouseButton::Middle, false); break;
                case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK:
                    self->OnButton(GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? MouseButton::X1 : MouseButton::X2, true);
                    break;
                case WM_XBUTTONUP:
                    self->OnButton(GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? MouseButton::X1 : MouseButton::X2, false);
                    break;

                case WM_MOUSEWHEEL:
                    self->Push({InputEventType::MouseWheel, 0, 0.f,
                                static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA});
                    break;
                case WM_MOUSEHWHEEL:
                    self->Push({InputEventType::MouseWheel, 0,
                                static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA, 0.f});
                    break;

                case WM_INPUT: self->OnRawInput(lp); break; // DefWindowProc does the cleanup

                case WM_KILLFOCUS: self->OnFocusLost(); break;
                case WM_SETFOCUS:  self->Push({InputEventType::FocusGained}); break;
                default: break;
            }
        }

        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

extern "C" __declspec(dllexport) IPlatform* CreatePlatform() { return new Win32Platform(); }
extern "C" __declspec(dllexport) void DestroyPlatform(IPlatform* p) { delete p; }