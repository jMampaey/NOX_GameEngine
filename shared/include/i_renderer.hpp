#pragma once

#include "i_module.hpp"
#include "types.hpp"

struct IRenderer : IModule {
    // Lifecycle
    virtual bool Init(void* windowHandle, uint32_t width, uint32_t height) = 0;
    void Shutdown() override = 0;

    // Frame
    virtual void BeginFrame() = 0;
    virtual void Clear(float r, float g, float b) = 0;
    [[nodiscard]] virtual uint32_t GetFrameIndex() const = 0;

    // Offscreen render target — 3D scene renders here, ImGui samples it
    virtual void BeginOffscreen() = 0;
    virtual void EndOffscreen() = 0;
    virtual bool ResizeOffscreen(uint32_t width, uint32_t height) = 0;

    // Inject additional command lists before Present (e.g. ImGui)
    virtual void SubmitCommandList(void* commandList) = 0;

    virtual void EndFrame() = 0;

    // Swap chain
    virtual void Resize(uint32_t width, uint32_t height) = 0;

    // Accessors — return void* to avoid leaking D3D12 types across the boundary
    [[nodiscard]] virtual void* GetDevice() const = 0;
    virtual void GetCurrentRTV(void* outCpuHandle) const = 0;
    virtual void GetOffscreenSRV(void* outCpuHandle, void* outGpuHandle) const = 0;
    virtual void CopyOffscreenSRVTo(void* outCpuHandle) const = 0;

    // Returns the GPU frame time in milliseconds measured last frame.
    // Returns 0.0 if timestamp queries are not yet available (first frame).
    [[nodiscard]] virtual float GetLastGPUFrameTimeMs() const = 0;
};
