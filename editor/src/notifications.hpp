#pragma once

#include <cstdint>
#include <deque>
#include <string>

// Small toast notifications stacked in the bottom-right corner of the editor.
// Main thread only (same rule as ImGui and the EventBus).
//
//   notifications.Push(ToastType::Success, "Scene saved", "default.noxscene");
//
// Identical toasts pushed while one is still visible are merged into a
// single toast with a counter ("Asset updated  x3") instead of stacking.
// Hovering a toast pauses its timer.
enum class ToastType : uint8_t { Info, Success, Warning, Error };

class Notifications {
public:
    void Push(ToastType type, std::string title, std::string message = {});
    void Draw(); // call once per frame, after the dockspace and panels
    void Clear() { m_toasts.clear(); }

private:
    struct Toast {
        uint32_t    id    = 0;
        ToastType   type  = ToastType::Info;
        std::string title;
        std::string message;
        float       age   = 0.0f; // seconds visible, frozen while hovered
        int         count = 1;
    };

    static float Lifetime(ToastType type);

    std::deque<Toast> m_toasts; // oldest at the front
    uint32_t          m_nextId = 1;
};