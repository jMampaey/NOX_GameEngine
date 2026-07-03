#include "memory/linear_allocator.hpp"
#include "memory/pool_allocator.hpp"
#include "ecs/registry.hpp"

// Factory functions — more will be exported as Core grows
extern "C" __declspec(dllexport) LinearAllocator* CreateLinearAllocator(const size_t size)
{
    return new LinearAllocator(size);
}

extern "C" __declspec(dllexport) void DestroyLinearAllocator(const LinearAllocator* allocator)
{
    delete allocator;
}

extern "C" __declspec(dllexport) void* Allocate(LinearAllocator* a, size_t size, size_t alignment)
{
    return a->Allocate(size, alignment);
}

extern "C" __declspec(dllexport) void Reset(LinearAllocator* a)
{
    a->Reset();
}

extern "C" __declspec(dllexport) size_t GetUsed(LinearAllocator* a)
{
    return a->GetUsed();
}

extern "C" __declspec(dllexport) size_t GetCapacity(LinearAllocator* a)
{
    return a->GetCapacity();
}

extern "C" __declspec(dllexport) PoolAllocator* CreatePoolAllocator(size_t block_size, size_t block_count)
{
    return new PoolAllocator(block_size, block_count);
}

extern "C" __declspec(dllexport) void DestroyPoolAllocator(PoolAllocator* allocator)
{
    delete allocator;
}

extern "C" __declspec(dllexport) void* PoolAllocate(PoolAllocator* a)
{
    return a->Allocate();
}

extern "C" __declspec(dllexport) void PoolFree(PoolAllocator* a, void* ptr)
{
    a->Free(ptr);
}

extern "C" __declspec(dllexport) size_t GetUsedBlocks(PoolAllocator* a)
{
    return a->GetUsedBlocks();
}

extern "C" __declspec(dllexport) Registry* CreateRegistry()
{
    return new Registry();
}

extern "C" __declspec(dllexport) void DestroyRegistry(Registry* r)
{
    delete r;
}

extern "C" __declspec(dllexport) EntityID RegistryCreateEntity(Registry* r)
{
    return r->CreateEntity();
}

extern "C" __declspec(dllexport) void RegistryDestroyEntity(Registry* registry, EntityID entity)
{
    registry->DestroyEntity(entity);
}

extern "C" __declspec(dllexport) bool RegistryIsValid(Registry* registry, EntityID entity)
{
    return registry->IsValid(entity);
}