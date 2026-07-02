#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>

#include "i_platform.hpp"

int main()
{
    // ── Load platform.dll ──────────────────────────────────────────────────
    const HMODULE lib = LoadLibraryA("engine.platform.dll");
    if (!lib)
    {
        printf("Failed to load engine.platform.dll (error %lu)\n", GetLastError());
        return 1;
    }

    auto* create  = reinterpret_cast<IPlatform*(*)()>(GetProcAddress(lib, "CreatePlatform"));
    auto* destroy = reinterpret_cast<void(*)(IPlatform *)>(GetProcAddress(lib, "DestroyPlatform"));

    if (!create || !destroy)
    {
        printf("Failed to resolve factory functions\n");
        FreeLibrary(lib);
        return 1;
    }

    // ── Create platform and open window ───────────────────────────────────
    IPlatform* platform = create();

    if (!platform->OpenWindow("Nox - Sandbox", 1280, 720))
    {
        printf("Failed to create window\n");
        destroy(platform);
        FreeLibrary(lib);
        return 1;
    }

    // ── Main loop ─────────────────────────────────────────────────────────
    while (!platform->ShouldClose())
    {
        platform->PollEvents();

        // Close when Escape is pressed
        if (platform->IsKeyDown(KeyCode::Escape))
            break;
    }

    // ── Cleanup ───────────────────────────────────────────────────────────
    platform->Shutdown();
    destroy(platform);
    FreeLibrary(lib);

    return 0;
}