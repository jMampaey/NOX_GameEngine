#include "memory/linear_allocator.hpp"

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