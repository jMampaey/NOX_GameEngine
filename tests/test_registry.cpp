#include <doctest/doctest.h>
#include "ecs/registry.hpp"

namespace {
    // Test-only components - anonymous namespace prevents ODR clash
    // with TransformComponent in scene_manager.hpp
    struct TransformComponent
    {
        float x, y, z;
    };

    struct HealthComponent
    {
        int hp;
    };
}

TEST_SUITE("Registry")
{
    TEST_CASE("Created entities are valid")
    {
        Registry reg;
        EntityID e = reg.CreateEntity();
        CHECK(reg.IsValid(e));
    }

    TEST_CASE("Destroyed entities are no longer valid")
    {
        Registry reg;
        EntityID e = reg.CreateEntity();
        reg.DestroyEntity(e);
        CHECK_FALSE(reg.IsValid(e));
    }

    TEST_CASE("Slots are reused after destroy")
    {
        Registry reg;
        EntityID a = reg.CreateEntity();
        EntityID b = reg.CreateEntity();
        reg.DestroyEntity(a);
        EntityID c = reg.CreateEntity();

        // c reuses a's slot but has a different generation - so IDs differ
        CHECK(c != a);
        CHECK(reg.IsValid(c));
        CHECK_FALSE(reg.IsValid(a));
    }

    TEST_CASE("Components can be added and retrieved")
    {
        Registry reg;
        EntityID e = reg.CreateEntity();

        reg.AddComponent<TransformComponent>(e, 1.0f, 2.0f, 3.0f);
        auto* t = reg.GetComponent<TransformComponent>(e);

        REQUIRE(t != nullptr);
        CHECK(t->x == 1.0f);
        CHECK(t->y == 2.0f);
        CHECK(t->z == 3.0f);
    }

    TEST_CASE("GetComponent returns nullptr for missing component")
    {
        Registry reg;
        EntityID e = reg.CreateEntity();
        CHECK(reg.GetComponent<TransformComponent>(e) == nullptr);
    }

    TEST_CASE("Components are removed correctly")
    {
        Registry reg;
        EntityID e = reg.CreateEntity();
        reg.AddComponent<TransformComponent>(e, 0.f, 0.f, 0.f);
        reg.RemoveComponent<TransformComponent>(e);
        CHECK(reg.GetComponent<TransformComponent>(e) == nullptr);
    }

    TEST_CASE("View iterates only entities with matching components")
    {
        Registry reg;

        EntityID a = reg.CreateEntity();
        EntityID b = reg.CreateEntity();
        EntityID c = reg.CreateEntity();

        reg.AddComponent<TransformComponent>(a, 1.f, 0.f, 0.f);
        reg.AddComponent<TransformComponent>(b, 2.f, 0.f, 0.f);
        reg.AddComponent<HealthComponent>(b, 100);
        reg.AddComponent<TransformComponent>(c, 3.f, 0.f, 0.f);
        reg.AddComponent<HealthComponent>(c, 50);

        // Only b and c have both components
        int count = 0;
        reg.View<TransformComponent, HealthComponent>(
            [&](TransformComponent&, HealthComponent&)
            {
                ++count;
            });

        CHECK(count == 2);
    }

    TEST_CASE("Handles 1000 entities with components")
    {
        Registry reg;

        for (int i = 0; i < 1000; ++i)
        {
            EntityID e = reg.CreateEntity();
            reg.AddComponent<TransformComponent>(e,
                static_cast<float>(i), 0.f, 0.f);
        }

        int count = 0;
        reg.View<TransformComponent>(
            [&](TransformComponent&) { ++count; });

        CHECK(count == 1000);
    }
}