#include <doctest/doctest.h>
#include "scene_manager.hpp"
#include "component_layout.hpp"

#include <cstring>

// Generic component storage in SceneManager (Phase 17, Step 3).
//
// The test components below define NoxComponentName by hand instead of using
// NOX_COMPONENT: that is all Add<T> / Get<T> need, and it keeps them out of
// engine.tests' component list, which test_reflection.cpp counts.

namespace scene_components_test {

    struct Health {
        float current = 100.f;
        float max     = 100.f;
    };
    constexpr const char* NoxComponentName(const Health*) { return "test.SceneHealth"; }

    struct Tag {
        int32_t value = 7;
    };
    constexpr const char* NoxComponentName(const Tag*) { return "test.SceneTag"; }

    // Exactly 32 bytes, so the alignment adds no padding (MSVC C4324 under /WX)
    struct alignas(32) OverAligned {
        float values[8] = {};
    };
    constexpr const char* NoxComponentName(const OverAligned*) { return "test.OverAligned"; }

    void ConstructInt(void* dst) { *static_cast<int32_t*>(dst) = 42; }
    void ConstructInt64(void* dst) { *static_cast<int64_t*>(dst) = 42; }

    // A hand-built description of the same type with a different layout —
    // what a rebuilt game.dll that changed the struct would register
    ComponentInfo IntInfo(const char* name, const uint32_t size) {
        ComponentInfo info;
        info.name      = name;
        info.id        = HashComponentName(name);
        info.size      = size;
        info.alignment = size;
        info.construct = size == 8 ? &ConstructInt64 : &ConstructInt;
        return info;
    }

} // namespace scene_components_test

using namespace scene_components_test;

TEST_SUITE("Scene - generic components") {
    TEST_CASE("Add constructs the default value and Get returns the same data") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("Player");

        Health* added = scene.Add<Health>(e);
        REQUIRE(added != nullptr);
        CHECK(added->current == 100.f);
        CHECK(added->max == 100.f);

        CHECK(scene.Get<Health>(e) == added);
        CHECK(scene.Has<Health>(e));
        CHECK(scene.HasComponent(e, ComponentID<Health>()));
        CHECK_FALSE(scene.Has<Tag>(e));
    }

    TEST_CASE("Adding a component the entity already has keeps its current value") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("Player");

        scene.Add<Health>(e)->current = 25.f;
        const Health* again = scene.Add<Health>(e);
        REQUIRE(again != nullptr);
        CHECK(again->current == 25.f);
        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 1);
    }

    TEST_CASE("Add fails for invalid and destroyed entities") {
        SceneManager scene;
        scene.Init();
        CHECK(scene.Add<Health>(INVALID_ENTITY) == nullptr);

        const EntityID e = scene.CreateEntity("Gone");
        scene.DestroyEntity(e);
        CHECK(scene.Add<Health>(e) == nullptr);
        CHECK(scene.Get<Health>(e) == nullptr);
    }

    TEST_CASE("Remove takes the component off one entity only") {
        SceneManager scene;
        scene.Init();
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.Add<Health>(a);
        scene.Add<Health>(b)->current = 5.f;

        CHECK(scene.Remove<Health>(a));
        CHECK_FALSE(scene.Has<Health>(a));
        CHECK_FALSE(scene.Remove<Health>(a)); // already gone
        REQUIRE(scene.Get<Health>(b) != nullptr);
        CHECK(scene.Get<Health>(b)->current == 5.f);
    }

    TEST_CASE("Removing from the middle keeps every other entity's data") {
        SceneManager scene;
        scene.Init();
        EntityID entities[5];
        for (auto i = 0; i < 5; ++i) {
            entities[i] = scene.CreateEntity("E");
            scene.Add<Health>(entities[i])->current = static_cast<float>(i);
        }

        scene.Remove<Health>(entities[1]); // the last one is swapped into its slot
        scene.Remove<Health>(entities[3]);

        CHECK(scene.Get<Health>(entities[0])->current == 0.f);
        CHECK(scene.Get<Health>(entities[2])->current == 2.f);
        CHECK(scene.Get<Health>(entities[4])->current == 4.f);
        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 3);
    }

    TEST_CASE("Values survive the pool growing") {
        SceneManager scene;
        scene.Init();
        constexpr auto kCount = 1000;
        static EntityID entities[kCount];
        for (auto i = 0; i < kCount; ++i) {
            entities[i] = scene.CreateEntity("E");
            scene.Add<Health>(entities[i])->current = static_cast<float>(i);
        }
        auto wrong = 0;
        for (auto i = 0; i < kCount; ++i) {
            if (scene.Get<Health>(entities[i])->current != static_cast<float>(i)) ++wrong;
        }
        CHECK(wrong == 0);
    }

    TEST_CASE("DestroyEntity removes its generic components") {
        SceneManager scene;
        scene.Init();
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.Add<Health>(a);
        scene.Add<Tag>(a);
        scene.Add<Health>(b);

        scene.DestroyEntity(a);
        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 1);
        CHECK(scene.GetEntitiesWith(ComponentID<Tag>(), nullptr, 0) == 0);
        CHECK(scene.Has<Health>(b));
    }

    TEST_CASE("Clear removes every instance but keeps the pool layouts") {
        SceneManager scene;
        scene.Init();
        scene.Add<Health>(scene.CreateEntity("A"));
        scene.Clear();

        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 0);
        uint32_t size = 0, alignment = 0;
        CHECK(scene.GetComponentLayout(ComponentID<Health>(), &size, &alignment));
        CHECK(size == sizeof(Health));
        CHECK(alignment == alignof(Health));

        const EntityID fresh = scene.CreateEntity("B");
        REQUIRE(scene.Add<Health>(fresh) != nullptr);
        CHECK(scene.Get<Health>(fresh)->current == 100.f);
    }

    TEST_CASE("GetComponentTypes lists an entity's components in pool order") {
        SceneManager scene;
        scene.Init();
        const EntityID first  = scene.CreateEntity("First");
        const EntityID second = scene.CreateEntity("Second");
        scene.Add<Health>(first);  // Health pool created first
        scene.Add<Tag>(second);
        scene.Add<Tag>(first);

        CHECK(scene.GetComponentTypes(first, nullptr, 0) == 2);
        ComponentTypeID types[4] = {};
        REQUIRE(scene.GetComponentTypes(first, types, 4) == 2);
        CHECK(types[0] == ComponentID<Health>());
        CHECK(types[1] == ComponentID<Tag>());

        CHECK(scene.GetComponentTypes(first, types, 1) == 1); // capped by the buffer
        CHECK(scene.GetComponentTypes(second, types, 4) == 1);
        CHECK(types[0] == ComponentID<Tag>());
    }

    TEST_CASE("GetEntitiesWith follows the GetAllEntities buffer convention") {
        SceneManager scene;
        scene.Init();
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.CreateEntity("C"); // no Health
        scene.Add<Health>(a);
        scene.Add<Health>(b);

        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 2);
        EntityID out[4] = {};
        REQUIRE(scene.GetEntitiesWith(ComponentID<Health>(), out, 4) == 2);
        CHECK(((out[0] == a && out[1] == b) || (out[0] == b && out[1] == a)));
        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), out, 1) == 1);
        CHECK(scene.GetEntitiesWith(HashComponentName("test.Unknown"), out, 4) == 0);
    }

    TEST_CASE("A different layout for the same type is refused") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");

        const ComponentInfo four  = IntInfo("test.Changing", 4);
        const ComponentInfo eight = IntInfo("test.Changing", 8);
        REQUIRE(scene.AddComponent(e, four) != nullptr);
        CHECK(*static_cast<int32_t*>(scene.GetComponentData(e, four.id, 4)) == 42);

        CHECK(scene.AddComponent(scene.CreateEntity("F"), eight) == nullptr);
        CHECK(scene.GetComponentData(e, four.id, 8) == nullptr); // stale size reads as absent
    }

    TEST_CASE("Invalid descriptions and over-aligned types are refused") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");

        ComponentInfo noConstruct = IntInfo("test.NoConstruct", 4);
        noConstruct.construct = nullptr;
        CHECK(scene.AddComponent(e, noConstruct) == nullptr);

        ComponentInfo zeroSize = IntInfo("test.ZeroSize", 4);
        zeroSize.size = 0;
        CHECK(scene.AddComponent(e, zeroSize) == nullptr);

        CHECK(scene.Add<OverAligned>(e) == nullptr);
        CHECK(scene.GetComponentTypes(e, nullptr, 0) == 0);
    }

    TEST_CASE("Component data does not depend on the ComponentInfo after Add") {
        // What a game.dll reload does: the info (in the DLL) goes away, the
        // scene's bytes stay readable by type ID and size
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");
        {
            const ComponentInfo info = IntInfo("test.Survivor", 4);
            *static_cast<int32_t*>(scene.AddComponent(e, info)) = 1234;
        }
        const auto* value = static_cast<int32_t*>(scene.GetComponentData(e, HashComponentName("test.Survivor"), 4));
        REQUIRE(value != nullptr);
        CHECK(*value == 1234);
    }

    TEST_CASE("RemoveComponentType removes every instance and forgets the layout") {
        SceneManager scene;
        scene.Init();
        scene.Add<Health>(scene.CreateEntity("A"));
        scene.Add<Health>(scene.CreateEntity("B"));
        scene.Add<Tag>(scene.CreateEntity("C"));

        CHECK(scene.RemoveComponentType(ComponentID<Health>()) == 2);
        CHECK_FALSE(scene.GetComponentLayout(ComponentID<Health>(), nullptr, nullptr));
        CHECK(scene.GetEntitiesWith(ComponentID<Tag>(), nullptr, 0) == 1);
        CHECK(scene.RemoveComponentType(ComponentID<Health>()) == 0);
    }
}

TEST_SUITE("Scene - component layout after reload") {
    TEST_CASE("DropMismatchedComponentTypes removes only types whose layout changed") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");

        // What the old game.dll put in the scene
        const ComponentInfo keptOld    = IntInfo("test.Kept", 4);
        const ComponentInfo changedOld = IntInfo("test.Changed", 4);
        const ComponentInfo goneOld    = IntInfo("test.NoLongerRegistered", 4);
        scene.AddComponent(e, keptOld);
        scene.AddComponent(e, changedOld);
        scene.AddComponent(e, goneOld);

        // What the new game.dll registered
        ComponentRegistry registry;
        const ComponentInfo keptNew    = IntInfo("test.Kept", 4);
        const ComponentInfo changedNew = IntInfo("test.Changed", 8);
        registry.Register(&keptNew, ComponentOwner::Game);
        registry.Register(&changedNew, ComponentOwner::Game);

        CHECK(DropMismatchedComponentTypes(scene, registry) == 1);
        CHECK(scene.HasComponent(e, keptNew.id));
        CHECK_FALSE(scene.HasComponent(e, changedNew.id));
        CHECK_FALSE(scene.GetComponentLayout(changedNew.id, nullptr, nullptr));
        CHECK(scene.HasComponent(e, goneOld.id)); // unregistered types are left alone

        // The changed type can be used again with its new layout
        CHECK(scene.AddComponent(e, changedNew) != nullptr);
        CHECK(DropMismatchedComponentTypes(scene, registry) == 0);
    }
}