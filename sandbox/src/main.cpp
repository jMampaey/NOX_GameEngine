#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>

#include "i_platform.hpp"
#include "i_renderer.hpp"

int main()
{
    // ── Load platform ──────────────────────────────────────────────────────
    HMODULE platform_lib = LoadLibraryA("engine.platform.dll");
    if (!platform_lib)
    {
        printf("Failed to load engine.platform.dll (error %lu)\n", GetLastError());
        return 1;
    }

    auto create_platform  = reinterpret_cast<IPlatform*(*)()>(GetProcAddress(platform_lib, "CreatePlatform"));
    auto destroy_platform = reinterpret_cast<void(*)(IPlatform*)>(GetProcAddress(platform_lib, "DestroyPlatform"));

    if (!create_platform || !destroy_platform)
    {
        printf("Failed to resolve platform factory functions\n");
        return 1;
    }

    // ── Load renderer ──────────────────────────────────────────────────────
    HMODULE renderer_lib = LoadLibraryA("engine.renderer.dll");
    if (!renderer_lib)
    {
        printf("Failed to load engine.renderer.dll (error %lu)\n", GetLastError());
        return 1;
    }

    auto create_renderer  = reinterpret_cast<IRenderer*(*)()>(GetProcAddress(renderer_lib, "CreateRenderer"));
    auto destroy_renderer = reinterpret_cast<void(*)(IRenderer*)>(GetProcAddress(renderer_lib, "DestroyRenderer"));

    if (!create_renderer || !destroy_renderer)
    {
        printf("Failed to resolve renderer factory functions\n");
        return 1;
    }

    // ── Create platform and open window ───────────────────────────────────
    IPlatform* platform = create_platform();
    if (!platform->OpenWindow("Nox — Sandbox", 1280, 720))
    {
        printf("Failed to open window\n");
        return 1;
    }

    // ── Create renderer and init with the window handle ───────────────────
    IRenderer* renderer = create_renderer();
    if (!renderer->Init(platform->GetWindowHandle(), 1280, 720))
    {
        printf("Failed to init renderer\n");
        return 1;
    }

    printf("Renderer initialised — running render loop...\n");

    // ── Main loop ──────────────────────────────────────────────────────────
    while (!platform->ShouldClose())
    {
        platform->PollEvents();

        if (platform->IsKeyDown(KeyCode::Escape))
            break;

        renderer->BeginFrame();
        renderer->Clear(0.1f, 0.1f, 0.15f); // dark blue-grey
        renderer->EndFrame();
    }

    // ── Cleanup ───────────────────────────────────────────────────────────
    renderer->Shutdown();
    destroy_renderer(renderer);
    FreeLibrary(renderer_lib);

    platform->Shutdown();
    destroy_platform(platform);
    FreeLibrary(platform_lib);

    printf("Clean exit\n");
    return 0;
}