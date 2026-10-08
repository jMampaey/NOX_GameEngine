#include <cstdio>

#include <doctest/doctest.h>
#include "event_bus.hpp"
#include "event_queue.hpp"
#include "asset_events.hpp"

#include <cstring>

struct CollisionEvent {
    uint32_t entity_a;
    uint32_t entity_b;
};

TEST_SUITE("EventBus") {
    TEST_CASE("Subscribe and publish calls callback") {
        EventBus bus;

        auto called = false;
        bus.Subscribe(EVENT_ID(0), [](const void*, void* user_data) { *static_cast<bool*>(user_data) = true; },
                      &called);

        bus.Publish(EVENT_ID(0), nullptr);
        CHECK(called);
    }

    TEST_CASE("Publish passes event data correctly") {
        EventBus bus;

        CollisionEvent received{};
        bus.Subscribe(EVENT_ID(0), [](const void* data, void* user_data) {
            auto* out = static_cast<CollisionEvent*>(user_data);
            auto* evt = static_cast<const CollisionEvent*>(data);
            *out = *evt;
        }, &received);

        const CollisionEvent sent{42, 99};
        bus.Publish(EVENT_ID(0), &sent);

        CHECK(received.entity_a == 42);
        CHECK(received.entity_b == 99);
    }

    TEST_CASE("Multiple subscribers all receive event") {
        EventBus bus;

        auto count = 0;
        auto cb = [](const void*, void* user_data) { ++*static_cast<int*>(user_data); };

        bus.Subscribe(EVENT_ID(0), cb, &count);
        bus.Subscribe(EVENT_ID(0), cb, &count);
        bus.Subscribe(EVENT_ID(0), cb, &count);

        bus.Publish(EVENT_ID(0), nullptr);
        CHECK(count == 3);
    }

    TEST_CASE("Unsubscribe stops callback from firing") {
        EventBus bus;

        auto called = false;
        auto cb = [](const void*, void* user_data) { *static_cast<bool*>(user_data) = true; };

        bus.Subscribe(EVENT_ID(0), cb, &called);
        bus.Unsubscribe(EVENT_ID(0), cb);
        bus.Publish(EVENT_ID(0), nullptr);

        CHECK_FALSE(called);
    }

    TEST_CASE("Different event types don't crossfire") {
        EventBus bus;

        auto a_called = false;
        auto b_called = false;

        bus.Subscribe(EVENT_ID(0), [](const void*, void* ud) { *static_cast<bool*>(ud) = true; }, &a_called);
        bus.Subscribe(EVENT_ID(1), [](const void*, void* ud) { *static_cast<bool*>(ud) = true; }, &b_called);

        bus.Publish(EVENT_ID(0), nullptr);

        CHECK(a_called);
        CHECK_FALSE(b_called);
    }

    TEST_CASE("Clear removes all subscribers") {
        EventBus bus;

        auto called = false;
        bus.Subscribe(EVENT_ID(0), [](const void*, void* ud) { *static_cast<bool*>(ud) = true; }, &called);

        bus.Clear();
        bus.Publish(EVENT_ID(0), nullptr);

        CHECK_FALSE(called);
    }

    TEST_CASE("User data is passed back correctly") {
        EventBus bus;

        struct Context {
            int value;
        };
        Context ctx{123};

        bus.Subscribe(EVENT_ID(0), [](const void*, void* ud) { static_cast<Context*>(ud)->value *= 2; }, &ctx);

        bus.Publish(EVENT_ID(0), nullptr);
        CHECK(ctx.value == 246);
    }
}

// ── EventQueue ────────────────────────────────────────────────────────────
// Tests exercise EventQueue<N> from shared/include/event_queue.hpp directly.
// All calls are single-threaded — sufficient to verify the data flow and
// ring buffer semantics. The CRITICAL_SECTION is acquired but uncontended.

// A path-carrying payload that fills a whole queue slot. The queue is generic;
// these tests used to borrow AssetUpdatedEvent, which no longer carries a path
// since Phase 13 identifies assets by AssetID.
struct TestPathEvent {
    char path[EVENT_QUEUE_MAX_PAYLOAD];
};
static_assert(sizeof(TestPathEvent) == EVENT_QUEUE_MAX_PAYLOAD, "must fill exactly one slot");

TEST_SUITE("EventQueue") {
    TEST_CASE("FlushTo delivers a queued event to the bus") {
        EventQueue<32> q;

        TestPathEvent sent{};
        strncpy_s(sent.path, sizeof(sent.path), "assets/cube.noxmesh", sizeof(sent.path) - 1);
        q.Enqueue(EVENT_ASSET_UPDATED, &sent, sizeof(sent));

        EventBus bus;
        TestPathEvent received{};
        bus.Subscribe(EVENT_ASSET_UPDATED, [](const void* data, void* ud) {
            *static_cast<TestPathEvent*>(ud) = *static_cast<const TestPathEvent*>(data);
        }, &received);

        q.FlushTo(&bus);

        CHECK(strcmp(received.path, "assets/cube.noxmesh") == 0);
    }

    TEST_CASE("FlushTo delivers multiple queued events") {
        EventQueue<32> q;

        for (int i = 0; i < 3; ++i) {
            TestPathEvent e{};
            snprintf(e.path, sizeof(e.path), "assets/mesh%d.noxmesh", i);
            q.Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e));
        }

        EventBus bus;
        int dispatched = 0;
        bus.Subscribe(EVENT_ASSET_UPDATED, [](const void*, void* ud) { ++*static_cast<int*>(ud); }, &dispatched);

        q.FlushTo(&bus);
        CHECK(dispatched == 3);
    }

    TEST_CASE("FlushTo with null bus does not crash") {
        EventQueue<32> q;

        TestPathEvent e{};
        q.Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e));
        q.FlushTo(nullptr); // must not crash
    }

    TEST_CASE("Enqueue reports a full queue instead of dropping silently") {
        EventQueue<4> q;
        TestPathEvent e{};
        for (int i = 0; i < 4; ++i) CHECK(q.Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e)));
        CHECK_FALSE(q.Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e)));
        CHECK(q.Count() == 4);
    }

    TEST_CASE("Enqueue refuses a payload larger than a slot instead of truncating it") {
        EventQueue<4> q;
        uint8_t tooBig[EVENT_QUEUE_MAX_PAYLOAD + 1] = {};
        CHECK_FALSE(q.Enqueue(EVENT_ASSET_UPDATED, tooBig, sizeof(tooBig)));
        CHECK(q.Count() == 0);

        CHECK(q.Enqueue(EVENT_ASSET_UPDATED, nullptr, 0)); // an event without payload is fine
        CHECK_FALSE(q.Enqueue(EVENT_ASSET_UPDATED, nullptr, 8)); // but no data with a size is not
    }

    TEST_CASE("Queue drops events when full, does not overflow") {
        EventQueue<32> q;

        // Enqueue more than capacity (32)
        for (int i = 0; i < 40; ++i) {
            TestPathEvent e{};
            q.Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e));
        }

        EventBus bus;
        int dispatched = 0;
        bus.Subscribe(EVENT_ASSET_UPDATED, [](const void*, void* ud) { ++*static_cast<int*>(ud); }, &dispatched);

        q.FlushTo(&bus);

        CHECK(dispatched <= 32);
        CHECK(dispatched > 0);
    }

    TEST_CASE("Queue is empty after flush - second FlushTo dispatches nothing") {
        EventQueue<32> q;

        TestPathEvent e{};
        q.Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e));

        EventBus bus;
        int dispatched = 0;
        bus.Subscribe(EVENT_ASSET_UPDATED, [](const void*, void* ud) { ++*static_cast<int*>(ud); }, &dispatched);

        q.FlushTo(&bus);
        CHECK(dispatched == 1);

        q.FlushTo(&bus);
        CHECK(dispatched == 1); // must not have increased
    }

    TEST_CASE("Count reflects enqueued events before flush") {
        EventQueue<8> q;

        CHECK(q.Count() == 0);

        TestPathEvent e{};
        q.Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e));
        q.Enqueue(EVENT_ASSET_UPDATED, &e, sizeof(e));
        CHECK(q.Count() == 2);

        q.FlushTo(nullptr); // null bus — events drained but not dispatched
        CHECK(q.Count() == 0);
    }
}
