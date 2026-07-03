#include <doctest/doctest.h>
#include "memory/pool_allocator.hpp"

TEST_SUITE("PoolAllocator")
{
    TEST_CASE("Allocates and tracks used block count")
    {
        PoolAllocator pool(16, 10);
        CHECK(pool.GetUsedBlocks() == 0);

        void* a = pool.Allocate();
        void* b = pool.Allocate();
        CHECK(a != nullptr);
        CHECK(b != nullptr);
        CHECK(pool.GetUsedBlocks() == 2);
    }

    TEST_CASE("Freed slots are reused")
    {
        PoolAllocator pool(16, 10);

        void* a = pool.Allocate();
        void* b = pool.Allocate();
        void* c = pool.Allocate();

        pool.Free(b);
        CHECK(pool.GetUsedBlocks() == 2);

        void* d = pool.Allocate();
        CHECK(d == b);  // same slot reused
    }

    TEST_CASE("Allocations are non-overlapping")
    {
        PoolAllocator pool(16, 4);

        void* a = pool.Allocate();
        void* b = pool.Allocate();
        void* c = pool.Allocate();
        void* d = pool.Allocate();

        // Each pointer should be unique
        CHECK(a != b);
        CHECK(b != c);
        CHECK(c != d);
        CHECK(a != d);
    }

    TEST_CASE("Block size is clamped to at least sizeof(void*)")
    {
        // Request a block size smaller than a pointer — should still work
        PoolAllocator pool(1, 10);
        CHECK(pool.GetBlockSize() >= sizeof(void*));

        void* a = pool.Allocate();
        void* b = pool.Allocate();
        pool.Free(a);
        void* c = pool.Allocate();
        CHECK(c == a);
    }

    TEST_CASE("Handles 1000 allocations and frees")
    {
        PoolAllocator pool(16, 1000);
        void* ptrs[1000] = {};

        for (int i = 0; i < 1000; ++i)
            ptrs[i] = pool.Allocate();

        CHECK(pool.GetUsedBlocks() == 1000);

        for (int i = 0; i < 1000; ++i)
            pool.Free(ptrs[i]);

        CHECK(pool.GetUsedBlocks() == 0);

        // Should be able to allocate again after freeing everything
        void* p = pool.Allocate();
        CHECK(p != nullptr);
    }
}