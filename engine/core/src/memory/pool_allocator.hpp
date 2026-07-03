#pragma once

#include <cstddef>
#include <cstdint>

class PoolAllocator {
public:
    PoolAllocator(size_t blockSize, size_t blockCount);
    ~PoolAllocator();

    void* Allocate();
    void Free(void* ptr);

    [[nodiscard]] size_t GetBlockSize() const {return m_blockSize;}
    [[nodiscard]] size_t GetBlockCount() const {return m_blockCount;}
    [[nodiscard]] size_t GetUsedBlocks() const {return m_usedBlocks;}

private:
    void* m_memory = nullptr;
    void* m_freeList = nullptr; // Points to the first free slot
    size_t m_blockSize = 0;
    size_t m_blockCount = 0;
    size_t m_usedBlocks = 0;
};