#include <doctest/doctest.h>
#include "memory/linear_allocator.hpp"

TEST_SUITE("LinearAllocator")
{
    TEST_CASE("Allocates memory and tracks usage")
    {
        LinearAllocator alloc(1024);
        CHECK(alloc.GetUsed() == 0);
        CHECK(alloc.GetCapacity() == 1024);

        void* ptr = alloc.Allocate(64);
        CHECK(ptr != nullptr);
        CHECK(alloc.GetUsed() >= 64);
    }

    TEST_CASE("Respects alignment requirements")
    {
        LinearAllocator alloc(1024);

        alloc.Allocate(3, 1);                          // misalign on purpose
        void* p16 = alloc.Allocate(16, 16);
        void* p4  = alloc.Allocate(7,  4);

        CHECK(reinterpret_cast<size_t>(p16) % 16 == 0);
        CHECK(reinterpret_cast<size_t>(p4)  % 4  == 0);
    }

    TEST_CASE("Already-aligned address is not advanced")
    {
        LinearAllocator alloc(1024);

        void* p = alloc.Allocate(8, 8);  // first alloc, should be 8-byte aligned already
        CHECK(reinterpret_cast<size_t>(p) % 8 == 0);

        size_t used_before = alloc.GetUsed();
        void* p2 = alloc.Allocate(8, 8);
        CHECK(reinterpret_cast<size_t>(p2) % 8 == 0);
        CHECK(alloc.GetUsed() == used_before + 8);  // no extra padding added
    }

    TEST_CASE("Reset brings used bytes back to zero")
    {
        LinearAllocator alloc(1024);
        alloc.Allocate(256);
        CHECK(alloc.GetUsed() > 0);

        alloc.Reset();
        CHECK(alloc.GetUsed() == 0);
    }

    TEST_CASE("Memory is reusable after reset")
    {
        LinearAllocator alloc(1024);

        void* first = alloc.Allocate(64);
        alloc.Reset();
        void* second = alloc.Allocate(64);

        // After reset the allocator starts from the same base address
        CHECK(first == second);
    }

    TEST_CASE("Handles 1000 sequential allocations")
    {
        LinearAllocator alloc(1000 * 64 + 1024);  // enough space + alignment padding

        for (int i = 0; i < 1000; ++i)
        {
            void* p = alloc.Allocate(64, 16);
            CHECK(p != nullptr);
            CHECK(reinterpret_cast<size_t>(p) % 16 == 0);
        }
    }
}