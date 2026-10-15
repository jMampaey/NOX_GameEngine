#include <doctest/doctest.h>
#include "scene_manager.hpp"

#include <cstring>
#include <vector>

// -- IScene buffer calls ------------------------------------------------------
// GetChildren, GetRootEntities and GetEntityName: what they write with a
// small buffer, a null buffer or an unknown entity (the answers to the
// Doxygen "@todo confirm" notes in i_scene.hpp).

namespace {
    // Three roots, created out of order, with sibling orders 2, 0, 1
    struct Ordered {
        SceneManager scene;
        EntityID     a = INVALID_ENTITY, b = INVALID_ENTITY, c = INVALID_ENTITY;

        Ordered() {
            scene.Init();
            a = scene.CreateEntity("A");
            b = scene.CreateEntity("B");
            c = scene.CreateEntity("C");
            scene.SetSiblingOrder(a, 2);
            scene.SetSiblingOrder(b, 0);
            scene.SetSiblingOrder(c, 1);
        }

        // The same three as children of a parent
        EntityID Parent() {
            const EntityID parent = scene.CreateEntity("Parent");
            for (const EntityID e : {a, b, c}) scene.SetParent(e, parent);
            return parent;
        }
    };
}

TEST_SUITE("Scene - buffer calls") {

    TEST_CASE("GetRootEntities follows the buffer convention") {
        Ordered s;
        CHECK(s.scene.GetRootEntities(nullptr, 0) == 3);  // the total
        CHECK(s.scene.GetRootEntities(nullptr, 1) == 3);  // maxCount ignored

        std::vector<EntityID> roots(3);
        REQUIRE(s.scene.GetRootEntities(roots.data(), 3) == 3);
        CHECK(roots[0] == s.b); // sibling order
        CHECK(roots[1] == s.c);
        CHECK(roots[2] == s.a);
    }

    TEST_CASE("A small buffer gets the first roots in sibling order") {
        Ordered  s;
        EntityID first[2] = {INVALID_ENTITY, INVALID_ENTITY};
        CHECK(s.scene.GetRootEntities(first, 2) == 2);
        CHECK(first[0] == s.b);
        CHECK(first[1] == s.c);
    }

    TEST_CASE("GetChildren reports the total and writes the first children in order") {
        Ordered        s;
        const EntityID parent = s.Parent();

        uint32_t count = 0;
        s.scene.GetChildren(parent, nullptr, 0, &count);
        CHECK(count == 3);

        EntityID first[2] = {INVALID_ENTITY, INVALID_ENTITY};
        count             = 0;
        s.scene.GetChildren(parent, first, 2, &count);
        CHECK(count == 3); // the total, not the number written
        CHECK(first[0] == s.b);
        CHECK(first[1] == s.c);

        s.scene.GetChildren(parent, first, 2, nullptr); // outCount may be null
        CHECK(first[0] == s.b);
    }

    TEST_CASE("No children, an unknown parent or a zero capacity writes nothing") {
        Ordered        s;
        EntityID       out[1] = {12345};
        uint32_t       count  = 99;
        s.scene.GetChildren(s.a, out, 1, &count);
        CHECK(count == 0);
        CHECK(out[0] == 12345);

        s.scene.GetChildren(s.Parent(), out, 0, &count);
        CHECK(count == 3);
        CHECK(out[0] == 12345);
    }

    TEST_CASE("GetEntityName: empty for an unknown entity, nothing with no room") {
        SceneManager scene;
        scene.Init();
        char name[8];
        std::memset(name, 'x', sizeof(name));
        scene.GetEntityName(INVALID_ENTITY, name, sizeof(name));
        CHECK(name[0] == '\0');

        std::memset(name, 'x', sizeof(name));
        scene.GetEntityName(INVALID_ENTITY, name, 0); // size 0: not even the terminator
        CHECK(name[0] == 'x');
        scene.GetEntityName(scene.CreateEntity("E"), name, 0);
        CHECK(name[0] == 'x');
    }

    TEST_CASE("GetEntityName truncates to the buffer") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("LongerName");
        char           name[5];
        scene.GetEntityName(e, name, sizeof(name));
        CHECK(std::strcmp(name, "Long") == 0);
    }
}