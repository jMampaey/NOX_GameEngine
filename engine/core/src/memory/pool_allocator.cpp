#include "pool_allocator.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cassert>

PoolAllocator::PoolAllocator(const size_t blockSize, const size_t blockCount) : m_blockSize(blockSize < sizeof(void*) ? sizeof(void*) : blockSize), m_blockCount(blockCount), m_usedBlocks(0) {
    // Block size must be at least sizeof(void*) so each free slot can store a pointer to the next free slot
    const size_t total = m_blockSize * m_blockCount;
    m_memory = VirtualAlloc(nullptr, total, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(m_memory != nullptr && "VirtualAlloc failed");

    // Build the initial free list - each slot points to the next one
    auto* cursor = static_cast<uint8_t*>(m_memory);
    for (size_t i =0; i < m_blockCount - 1; ++i) {
        // Write the address of the next block into the current block
        void* next = cursor + m_blockSize;
        *reinterpret_cast<void**>(cursor) = next;
        cursor += m_blockSize;
    }

    // Last block points to nullptr - end of the free list
    *reinterpret_cast<void**>(cursor) = nullptr;

    m_freeList = m_memory;
}

PoolAllocator::~PoolAllocator() {
    if (!m_memory) return;

    VirtualFree(m_memory, 0, MEM_RELEASE);
    m_memory = nullptr;
}

void * PoolAllocator::Allocate() {
    assert(m_freeList != nullptr && "Pool allocator is full");

    // Pop the first slot off the free list
    void* ptr = m_freeList;
    m_freeList = *reinterpret_cast<void**>(ptr);
    ++m_usedBlocks;
    return ptr;
}

void PoolAllocator::Free(void *ptr) {
    assert(ptr != nullptr && "Cannot free nullptr");

    // Push the slot back onto the front of the free list
    *reinterpret_cast<void**>(ptr) = m_freeList;
    m_freeList = ptr;
    --m_usedBlocks;
}
