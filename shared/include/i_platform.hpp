#pragma once

#include "i_module.hpp"
#include "types.hpp"

enum class KeyCode : uint32_t
{
    W, A, S, D,
    Space, Shift, Escape,
    Up, Down, Left, Right
};

enum class MouseButton : uint32_t
{
    Left, Right, Middle
};

struct MousePosition
{
    int32_t x;
    int32_t y;
};

struct IPlatform : IModule
{
    virtual bool Init() = 0;

    // Window
    virtual bool OpenWindow(const char* title, uint32_t width, uint32_t height) = 0;
    virtual void PollEvents()      = 0;
    virtual bool ShouldClose()     = 0;
    virtual void* GetWindowHandle() = 0;

    // Input
    virtual bool IsKeyDown(KeyCode key)            = 0;
    virtual bool IsMouseButtonDown(MouseButton btn) = 0;
    virtual MousePosition GetMousePosition()        = 0;
};