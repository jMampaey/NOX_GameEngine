#include <doctest/doctest.h>
#include "mesh_draw_queue.hpp"

// -- Mesh draw queue (roadmap: Depth prepass, step 1) -----------------------
// The per-view list DrawMesh fills and the renderer records at the end of the
// scene phase (once now, twice with the depth prepass). No GPU: the GPU
// addresses are plain numbers here.

using nox::render::MeshDrawItem;
using nox::render::MeshDrawQueue;

namespace {
    MeshDrawItem Item(const MeshHandle mesh, const uint64_t frame = 0x1000, const uint64_t draw = 0x2000) {
        MeshDrawItem item;
        item.mesh           = mesh;
        item.firstIndex     = 0;
        item.indexCount     = 36;
        item.frameConstants = frame;
        item.pointLights    = 0x3000;
        item.drawConstants  = draw;
        return item;
    }
}

TEST_SUITE("Mesh draw queue") {

    TEST_CASE("A new queue is empty") {
        const MeshDrawQueue queue;
        CHECK(queue.Empty());
        CHECK(queue.Count() == 0);
    }

    TEST_CASE("Draws come back in submit order with everything they were queued with") {
        MeshDrawQueue queue;
        MeshDrawItem  masked = Item(7, 0x1100, 0x2200);
        masked.firstIndex             = 12;
        masked.indexCount             = 24;
        masked.material.alphaMode     = MaterialAlphaMode::Mask;
        masked.material.normalTexture = 5;

        REQUIRE(queue.Push(Item(3)));
        REQUIRE(queue.Push(masked));
        REQUIRE(queue.Push(Item(3, 0x1000, 0x2400)));
        REQUIRE(queue.Count() == 3);

        const MeshDrawItem* items = queue.Items();
        CHECK(items[0].mesh == 3);
        CHECK(items[1].mesh == 7);
        CHECK(items[1].firstIndex == 12);
        CHECK(items[1].indexCount == 24);
        CHECK(items[1].frameConstants == 0x1100);
        CHECK(items[1].drawConstants == 0x2200);
        CHECK(items[1].material.alphaMode == MaterialAlphaMode::Mask);
        CHECK(items[1].material.normalTexture == 5);
        CHECK(items[2].drawConstants == 0x2400);
    }

    TEST_CASE("Each draw keeps the frame constants it saw, even when a later draw has others") {
        // SetCamera or SetViewMode between two DrawMesh calls gives the second
        // draw new frame constants; the first must keep its own
        MeshDrawQueue queue;
        queue.Push(Item(1, 0x1000));
        queue.Push(Item(2, 0x1400));
        CHECK(queue.Items()[0].frameConstants == 0x1000);
        CHECK(queue.Items()[1].frameConstants == 0x1400);
    }

    TEST_CASE("Draws no recording could make are refused") {
        MeshDrawQueue queue;

        CHECK_FALSE(queue.Push(Item(INVALID_MESH)));

        MeshDrawItem noIndices = Item(1);
        noIndices.indexCount   = 0;
        CHECK_FALSE(queue.Push(noIndices));

        MeshDrawItem noFrame   = Item(1);
        noFrame.frameConstants = 0;
        CHECK_FALSE(queue.Push(noFrame));

        MeshDrawItem noLights = Item(1);
        noLights.pointLights  = 0;
        CHECK_FALSE(queue.Push(noLights));

        MeshDrawItem noDraw  = Item(1);
        noDraw.drawConstants = 0;
        CHECK_FALSE(queue.Push(noDraw));

        CHECK(queue.Empty());
    }

    TEST_CASE("Clear starts the next view with nothing from the last one") {
        MeshDrawQueue queue;
        queue.Push(Item(1));
        queue.Push(Item(2));
        queue.Clear();
        CHECK(queue.Empty());

        queue.Push(Item(9));
        REQUIRE(queue.Count() == 1);
        CHECK(queue.Items()[0].mesh == 9);
    }

    TEST_CASE("Thousands of draws queue in order") {
        MeshDrawQueue queue;
        for (uint32_t i = 0; i < 5000; ++i) REQUIRE(queue.Push(Item(i % 1000, 0x1000, 0x2000 + i * 256ull)));
        REQUIRE(queue.Count() == 5000);
        for (uint32_t i = 0; i < 5000; ++i) {
            CHECK(queue.Items()[i].mesh == i % 1000);
            CHECK(queue.Items()[i].drawConstants == 0x2000 + i * 256ull);
        }
    }
}