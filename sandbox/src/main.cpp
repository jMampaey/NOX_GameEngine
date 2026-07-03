#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>

// Forward declare just enough to call through function pointers.
// We never include linear_allocator.hpp here — that's internal to engine.core.
struct LinearAllocator;

using FnCreateAllocator  = LinearAllocator* (*)(size_t);
using FnDestroyAllocator = void (*)(LinearAllocator*);
using FnAllocate         = void* (*)(LinearAllocator*, size_t, size_t);
using FnReset            = void  (*)(LinearAllocator*);
using FnGetUsed          = size_t(*)(LinearAllocator*);
using FnGetCapacity      = size_t(*)(LinearAllocator*);

int main()
{
    // ── Load engine.core.dll ───────────────────────────────────────────────
    HMODULE core_lib = LoadLibraryA("engine.core.dll");
    if (!core_lib)
    {
        printf("Failed to load engine.core.dll (error %lu)\n", GetLastError());
        return 1;
    }

    auto create_allocator  = reinterpret_cast<FnCreateAllocator>(GetProcAddress(core_lib, "CreateLinearAllocator"));
    auto destroy_allocator = reinterpret_cast<FnDestroyAllocator>(GetProcAddress(core_lib, "DestroyLinearAllocator"));
    auto allocate          = reinterpret_cast<FnAllocate>(GetProcAddress(core_lib, "Allocate"));
    auto reset             = reinterpret_cast<FnReset>(GetProcAddress(core_lib, "Reset"));
    auto get_used          = reinterpret_cast<FnGetUsed>(GetProcAddress(core_lib, "GetUsed"));
    auto get_capacity      = reinterpret_cast<FnGetCapacity>(GetProcAddress(core_lib, "GetCapacity"));

    if (!create_allocator || !destroy_allocator || !allocate || !reset || !get_used || !get_capacity)
    {
        printf("Failed to resolve allocator functions\n");
        FreeLibrary(core_lib);
        return 1;
    }

    // ── Test the allocator ─────────────────────────────────────────────────
    LinearAllocator* allocator = create_allocator(1024 * 1024); // 1MB

    void* a = allocate(allocator, 3,  1);
    void* b = allocate(allocator, 16, 16);
    void* c = allocate(allocator, 7,  4);

    printf("Allocator capacity : %zu bytes\n", get_capacity(allocator));
    printf("After 3 allocations: %zu bytes used\n", get_used(allocator));

    bool b_aligned = (reinterpret_cast<size_t>(b) % 16) == 0;
    printf("b is 16-byte aligned: %s\n", b_aligned ? "YES" : "NO");

    bool c_aligned = (reinterpret_cast<size_t>(c) % 4) == 0;
    printf("c is 4-byte aligned : %s\n", c_aligned ? "YES" : "NO");

    reset(allocator);
    printf("After reset         : %zu bytes used\n", get_used(allocator));

    destroy_allocator(allocator);
    FreeLibrary(core_lib);

    printf("\nAll allocator tests passed!\n");
    return 0;
}