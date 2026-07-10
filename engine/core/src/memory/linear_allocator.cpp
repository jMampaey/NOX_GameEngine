#include "linear_allocator.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cassert>


LinearAllocator::LinearAllocator(const size_t sizeInBytes) : m_size(sizeInBytes) {
    // Reserve and commit a block of memory from the OS directly.
    // VirtualAlloc bypasses the CRT heap - useful for large, long-lived blocks
    m_memory = VirtualAlloc(nullptr, sizeInBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);

    assert(m_memory != nullptr && "VirtualAlloc failed - out of memory");
}

LinearAllocator::~LinearAllocator() {
    if (!m_memory) return;

    VirtualFree(m_memory, 0, MEM_RELEASE);
    m_memory = nullptr;
}

void* LinearAllocator::Allocate(const size_t size, const size_t alignment) {
    // Calculate how many bytes we need to add to satisfy alignment.
    const size_t current = reinterpret_cast<size_t>(m_memory) + m_offset;
    const size_t aligned = (current + alignment - 1) & ~(alignment - 1);
    const size_t padding = aligned - current;

    assert(m_offset + padding + size <= m_size && "LinearAllocator out of memory");

    void* ptr = reinterpret_cast<void*>(aligned);
    m_offset += padding + size;
    return ptr;
}

void LinearAllocator::Reset() {
    // No per-object destructors - the caller is responsible for that.
    // This just moves the pointer back to the start
    m_offset = 0;
}
