#include <doctest/doctest.h>
#include "events/event_bus.hpp"

struct CollisionEvent { uint32_t entity_a; uint32_t entity_b; };
struct DamageEvent    { uint32_t target; float amount; };

TEST_SUITE("EventBus")
{
    TEST_CASE("Subscribe and publish calls callback")
    {
        EventBus bus;

        bool called = false;
        bus.Subscribe(EVENT_ID(0), [](const void*, void* user_data)
        {
            *static_cast<bool*>(user_data) = true;
        }, &called);

        bus.Publish(EVENT_ID(0), nullptr);
        CHECK(called);
    }

    TEST_CASE("Publish passes event data correctly")
    {
        EventBus bus;

        CollisionEvent received{};
        bus.Subscribe(EVENT_ID(0), [](const void* data, void* user_data)
        {
            auto* out = static_cast<CollisionEvent*>(user_data);
            auto* evt = static_cast<const CollisionEvent*>(data);
            *out = *evt;
        }, &received);

        CollisionEvent sent{ 42, 99 };
        bus.Publish(EVENT_ID(0), &sent);

        CHECK(received.entity_a == 42);
        CHECK(received.entity_b == 99);
    }

    TEST_CASE("Multiple subscribers all receive event")
    {
        EventBus bus;

        int count = 0;
        auto cb = [](const void*, void* user_data)
        {
            ++(*static_cast<int*>(user_data));
        };

        bus.Subscribe(EVENT_ID(0), cb, &count);
        bus.Subscribe(EVENT_ID(0), cb, &count);
        bus.Subscribe(EVENT_ID(0), cb, &count);

        bus.Publish(EVENT_ID(0), nullptr);
        CHECK(count == 3);
    }

    TEST_CASE("Unsubscribe stops callback from firing")
    {
        EventBus bus;

        bool called = false;
        auto cb = [](const void*, void* user_data)
        {
            *static_cast<bool*>(user_data) = true;
        };

        bus.Subscribe(EVENT_ID(0), cb, &called);
        bus.Unsubscribe(EVENT_ID(0), cb);
        bus.Publish(EVENT_ID(0), nullptr);

        CHECK_FALSE(called);
    }

    TEST_CASE("Different event types don't crossfire")
    {
        EventBus bus;

        bool a_called = false;
        bool b_called = false;

        bus.Subscribe(EVENT_ID(0), [](const void*, void* ud) { *static_cast<bool*>(ud) = true; }, &a_called);
        bus.Subscribe(EVENT_ID(1), [](const void*, void* ud) { *static_cast<bool*>(ud) = true; }, &b_called);

        bus.Publish(EVENT_ID(0), nullptr);

        CHECK(a_called);
        CHECK_FALSE(b_called);
    }

    TEST_CASE("Clear removes all subscribers")
    {
        EventBus bus;

        bool called = false;
        bus.Subscribe(EVENT_ID(0), [](const void*, void* ud) { *static_cast<bool*>(ud) = true; }, &called);

        bus.Clear();
        bus.Publish(EVENT_ID(0), nullptr);

        CHECK_FALSE(called);
    }

    TEST_CASE("User data is passed back correctly")
    {
        EventBus bus;

        struct Context { int value; };
        Context ctx{ 123 };

        bus.Subscribe(EVENT_ID(0), [](const void*, void* ud)
        {
            static_cast<Context*>(ud)->value *= 2;
        }, &ctx);

        bus.Publish(EVENT_ID(0), nullptr);
        CHECK(ctx.value == 246);
    }
}