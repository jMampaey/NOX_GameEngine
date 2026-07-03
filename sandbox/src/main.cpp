#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>

#include "types.hpp"

struct LinearAllocator;
struct PoolAllocator;
struct Registry;

// ── Linear allocator function pointer types ────────────────────────────────
using FnCreateAllocator  = LinearAllocator* (*)(size_t);
using FnDestroyAllocator = void             (*)(LinearAllocator*);
using FnAllocate         = void*            (*)(LinearAllocator*, size_t, size_t);
using FnReset            = void             (*)(LinearAllocator*);
using FnGetUsed          = size_t           (*)(LinearAllocator*);
using FnGetCapacity      = size_t           (*)(LinearAllocator*);

// ── Pool allocator function pointer types ──────────────────────────────────
using FnCreatePool       = PoolAllocator*   (*)(size_t, size_t);
using FnDestroyPool      = void             (*)(PoolAllocator*);
using FnPoolAllocate     = void*            (*)(PoolAllocator*);
using FnPoolFree         = void             (*)(PoolAllocator*, void*);
using FnGetUsedBlocks    = size_t           (*)(PoolAllocator*);

// ── Registry function pointer types ───────────────────────────────────────
using FnCreateRegistry        = Registry* (*)(void);
using FnDestroyRegistry       = void      (*)(Registry*);
using FnRegistryCreateEntity  = EntityID  (*)(Registry*);
using FnRegistryDestroyEntity = void      (*)(Registry*, EntityID);
using FnRegistryIsValid       = bool      (*)(Registry*, EntityID);

int main()
{
    // ── Load engine.core.dll ───────────────────────────────────────────────
    HMODULE core_lib = LoadLibraryA("engine.core.dll");
    if (!core_lib)
    {
        printf("Failed to load engine.core.dll (error %lu)\n", GetLastError());
        return 1;
    }

    // ── Resolve linear allocator functions ────────────────────────────────
    auto create_allocator  = reinterpret_cast<FnCreateAllocator> (GetProcAddress(core_lib, "CreateLinearAllocator"));
    auto destroy_allocator = reinterpret_cast<FnDestroyAllocator>(GetProcAddress(core_lib, "DestroyLinearAllocator"));
    auto allocate          = reinterpret_cast<FnAllocate>         (GetProcAddress(core_lib, "Allocate"));
    auto reset             = reinterpret_cast<FnReset>            (GetProcAddress(core_lib, "Reset"));
    auto get_used          = reinterpret_cast<FnGetUsed>          (GetProcAddress(core_lib, "GetUsed"));
    auto get_capacity      = reinterpret_cast<FnGetCapacity>      (GetProcAddress(core_lib, "GetCapacity"));

    if (!create_allocator || !destroy_allocator || !allocate || !reset || !get_used || !get_capacity)
    {
        printf("Failed to resolve linear allocator functions\n");
        FreeLibrary(core_lib);
        return 1;
    }

    // ── Test linear allocator ─────────────────────────────────────────────
    LinearAllocator* allocator = create_allocator(1024 * 1024);

    void* a = allocate(allocator, 3,  1);
    void* b = allocate(allocator, 16, 16);
    void* c = allocate(allocator, 7,  4);

    printf("Allocator capacity  : %zu bytes\n", get_capacity(allocator));
    printf("After 3 allocations : %zu bytes used\n", get_used(allocator));
    printf("b is 16-byte aligned: %s\n", (reinterpret_cast<size_t>(b) % 16) == 0 ? "YES" : "NO");
    printf("c is 4-byte aligned : %s\n", (reinterpret_cast<size_t>(c) % 4)  == 0 ? "YES" : "NO");

    reset(allocator);
    printf("After reset         : %zu bytes used\n", get_used(allocator));
    destroy_allocator(allocator);
    printf("Linear allocator test passed!\n\n");

    // ── Resolve pool allocator functions ──────────────────────────────────
    auto create_pool     = reinterpret_cast<FnCreatePool>   (GetProcAddress(core_lib, "CreatePoolAllocator"));
    auto destroy_pool    = reinterpret_cast<FnDestroyPool>  (GetProcAddress(core_lib, "DestroyPoolAllocator"));
    auto pool_allocate   = reinterpret_cast<FnPoolAllocate> (GetProcAddress(core_lib, "PoolAllocate"));
    auto pool_free       = reinterpret_cast<FnPoolFree>     (GetProcAddress(core_lib, "PoolFree"));
    auto get_used_blocks = reinterpret_cast<FnGetUsedBlocks>(GetProcAddress(core_lib, "GetUsedBlocks"));

    if (!create_pool || !destroy_pool || !pool_allocate || !pool_free || !get_used_blocks)
    {
        printf("Failed to resolve pool allocator functions\n");
        FreeLibrary(core_lib);
        return 1;
    }

    // ── Test pool allocator ───────────────────────────────────────────────
    PoolAllocator* pool = create_pool(4, 10);

    void* x = pool_allocate(pool);
    void* y = pool_allocate(pool);
    void* z = pool_allocate(pool);
    printf("Pool used after 3 allocs: %zu\n", get_used_blocks(pool));

    pool_free(pool, y);
    printf("Pool used after 1 free  : %zu\n", get_used_blocks(pool));

    void* w = pool_allocate(pool);
    printf("w == y (slot reused)    : %s\n", w == y ? "YES" : "NO");

    destroy_pool(pool);
    printf("Pool allocator test passed!\n\n");

    // ── Resolve registry functions ─────────────────────────────────────────
    auto create_registry  = reinterpret_cast<FnCreateRegistry>       (GetProcAddress(core_lib, "CreateRegistry"));
    auto destroy_registry = reinterpret_cast<FnDestroyRegistry>      (GetProcAddress(core_lib, "DestroyRegistry"));
    auto create_entity    = reinterpret_cast<FnRegistryCreateEntity> (GetProcAddress(core_lib, "RegistryCreateEntity"));
    auto destroy_entity   = reinterpret_cast<FnRegistryDestroyEntity>(GetProcAddress(core_lib, "RegistryDestroyEntity"));
    auto is_valid         = reinterpret_cast<FnRegistryIsValid>      (GetProcAddress(core_lib, "RegistryIsValid"));

    if (!create_registry || !destroy_registry || !create_entity || !destroy_entity || !is_valid)
    {
        printf("Failed to resolve registry functions\n");
        FreeLibrary(core_lib);
        return 1;
    }

    // ── Test registry ─────────────────────────────────────────────────────
    Registry* registry = create_registry();

    EntityID ea = create_entity(registry);
    EntityID eb = create_entity(registry);
    EntityID ec = create_entity(registry);

    printf("Created entities        : %u, %u, %u\n", ea, eb, ec);
    printf("a is valid              : %s\n", is_valid(registry, ea) ? "YES" : "NO");

    destroy_entity(registry, eb);
    printf("b is valid after destroy: %s\n", is_valid(registry, eb) ? "YES" : "NO");

    EntityID ed = create_entity(registry);
    printf("New entity d            : %u\n", ed);
    printf("d is valid              : %s\n", is_valid(registry, ed) ? "YES" : "NO");

    destroy_registry(registry);
    printf("Registry test passed!\n");

    // ── Cleanup ───────────────────────────────────────────────────────────
    FreeLibrary(core_lib);
    return 0;
}