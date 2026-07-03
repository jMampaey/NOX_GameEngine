#pragma once

#include "i_module.hpp"
#include "types.hpp"

struct IRenderer : IModule {
    // Lifecycle
    virtual bool Init(void* windowHandle, uint32_t width, uint32_t height) = 0;

    bool Init() override { return false; } // Hides IModule::Init - renderer uses the overload above

    // Frame
    virtual void BeginFrame() = 0;

    virtual void Clear(float r, float g, float b) = 0;

    virtual void SubmitCommandList(void* commandList) = 0;

    virtual void EndFrame() = 0;

    [[nodiscard]] virtual void* GetDevice() const = 0;

    virtual void GetCurrentRTV(void* outCpuHandle) const = 0;
    // Swap chain
    virtual void Resize(uint32_t width, uint32_t height) = 0;
};
