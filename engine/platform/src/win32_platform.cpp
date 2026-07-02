#include "i_platform.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

// Win32Platform

class Win32Platform : public IPlatform {
public:
    // IModule
    bool Init() override {return true;}
    void Shutdown() override {
        if (m_hwnd)
        {
            DestroyWindow(m_hwnd);
            m_hwnd = nullptr;
        }
        UnregisterClassW(k_className, m_hinstance);
    }

    // IPlatform — window
    bool OpenWindow(const char* title, uint32_t width, uint32_t height) override
    {
        m_hinstance = GetModuleHandleW(nullptr);

        WNDCLASSEXW wc   = {};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = WndProc;
        wc.hInstance     = m_hinstance;
        wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = k_className;
        if (!RegisterClassExW(&wc)) return false;

        // Convert title to wide string for the Win32 API
        wchar_t wide_title[256] = {};
        MultiByteToWideChar(CP_UTF8, 0, title, -1, wide_title, 256);

        // Calculate window size so the client area matches the requested size
        RECT rect = { 0, 0, (LONG)width, (LONG)height };
        AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);

        m_hwnd = CreateWindowExW(
            0,
            k_className,
            wide_title,
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT,
            rect.right - rect.left,
            rect.bottom - rect.top,
            nullptr, nullptr,
            m_hinstance,
            this            // passed to WM_NCCREATE so wnd_proc can find us
        );

        if (!m_hwnd) return false;

        ShowWindow(m_hwnd, SW_SHOW);
        UpdateWindow(m_hwnd);
        return true;
    }

    void PollEvents() override
    {
        MSG msg = {};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    bool ShouldClose() override { return m_shouldClose; }

    void* GetWindowHandle() override { return m_hwnd; }

    // IPlatform — input
    bool IsKeyDown(KeyCode key) override
    {
        int vk = ToVk(key);
        return vk != 0 && (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    bool IsMouseButtonDown(MouseButton btn) override
    {
        int vk = 0;
        switch (btn)
        {
            case MouseButton::Left:   vk = VK_LBUTTON; break;
            case MouseButton::Right:  vk = VK_RBUTTON; break;
            case MouseButton::Middle: vk = VK_MBUTTON; break;
        }
        return (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    MousePosition GetMousePosition() override
    {
        POINT p = {};
        GetCursorPos(&p);
        ScreenToClient(m_hwnd, &p);
        return { p.x, p.y };
    }

private:
    static constexpr const wchar_t* k_className = L"nox_window";

    HINSTANCE m_hinstance = nullptr;
    HWND m_hwnd = nullptr;
    bool m_shouldClose = false;

    static int ToVk(const KeyCode key) {
        switch (key) {
            case KeyCode::W:       return 'W';
            case KeyCode::A:       return 'A';
            case KeyCode::S:       return 'S';
            case KeyCode::D:       return 'D';
            case KeyCode::Space:   return VK_SPACE;
            case KeyCode::Shift:   return VK_SHIFT;
            case KeyCode::Escape:  return VK_ESCAPE;
            case KeyCode::Up:      return VK_UP;
            case KeyCode::Down:    return VK_DOWN;
            case KeyCode::Left:    return VK_LEFT;
            case KeyCode::Right:   return VK_RIGHT;
            default:                return 0;
        }
    }

    // Win32 message procedure
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        Win32Platform* self = nullptr;

        if (msg == WM_NCCREATE)
        {
            // Store our instance pointer in the window's user data
            const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<Win32Platform*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        else
        {
            self = reinterpret_cast<Win32Platform*>(
                GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }

        if (self)
        {
            switch (msg)
            {
                case WM_CLOSE:
                    self->m_shouldClose = true;
                    return 0;

                case WM_DESTROY:
                    PostQuitMessage(0);
                    return 0;
            }
        }

        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

extern "C" __declspec(dllexport) IPlatform* CreatePlatform()
{
    return new Win32Platform();
}

extern "C" __declspec(dllexport) void DestroyPlatform(IPlatform* platform)
{
    delete platform;
}