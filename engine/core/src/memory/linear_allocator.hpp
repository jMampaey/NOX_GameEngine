#pragma once

#include <cstdint>
#include <cstddef>

class LinearAllocator {
public:
    explicit LinearAllocator(size_t sizeInBytes);
    ~LinearAllocator();

    // Allocate a block of memory with a given alignment
    void* Allocate(size_t size, size_t alignment = alignof(std::max_align_t));

    // Reset the allocator - all memory is reclaimed in one go
    void Reset();

    // Getters
    [[nodiscard]] size_t GetUsed() const {return m_offset;}
    [[nodiscard]] size_t GetCapacity() const {return m_size;}

private:
    void* m_memory = nullptr;
    size_t m_size = 0;
    size_t m_offset = 0;
};