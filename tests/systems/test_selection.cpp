#include <doctest/doctest.h>
#include "selection.hpp"
#include "scene_manager.hpp"

#include <vector>

// ── Selection tests (roadmap: Multi-select, step 1) ────────────────────────
// The selection model only: clicks become calls in step 2.

TEST_SUITE("Selection") {
    TEST_CASE("Set selects only that entity and makes it primary") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");

        Selection sel;
        sel.Set(a);
        sel.Set(b);
        CHECK(sel.Count() == 1);
        CHECK(sel.Primary() == b);
        CHECK_FALSE(sel.Contains(a));

        sel.Set(INVALID_ENTITY);
        CHECK(sel.IsEmpty());
        CHECK(sel.Primary() == INVALID_ENTITY);
    }

    TEST_CASE("Toggle adds and removes, and moves the primary") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        const EntityID c = scene.CreateEntity("C");

        Selection sel;
        sel.Set(a);
        sel.Toggle(b);
        sel.Toggle(c);
        CHECK(sel.Count() == 3);
        CHECK(sel.Primary() == c);

        sel.Toggle(c); // removing the primary: the last remaining entry takes over
        CHECK_FALSE(sel.Contains(c));
        CHECK(sel.Primary() == b);

        sel.Toggle(a); // removing a non-primary keeps the primary
        CHECK(sel.Primary() == b);
        CHECK(sel.Count() == 1);

        sel.Toggle(b);
        CHECK(sel.IsEmpty());
        CHECK(sel.Primary() == INVALID_ENTITY);
    }

    TEST_CASE("Add does not duplicate an entity") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");

        Selection sel;
        sel.Add(a);
        sel.Add(b);
        sel.Add(a);
        CHECK(sel.Count() == 2);
        CHECK(sel.Primary() == a);
    }

    TEST_CASE("Range follows the given tree order, in either direction") {
        SceneManager                scene;
        const std::vector<EntityID> rows = {scene.CreateEntity("R0"), scene.CreateEntity("R1"),
                                            scene.CreateEntity("R2"), scene.CreateEntity("R3"),
                                            scene.CreateEntity("R4")};

        Selection sel;
        sel.Set(rows[1]);
        sel.SelectRange(rows[3], rows);
        CHECK(sel.Entities() == std::vector<EntityID>{rows[1], rows[2], rows[3]});
        CHECK(sel.Primary() == rows[3]);

        // The anchor stays at row 1: a second Shift+click re-ranges from it
        sel.SelectRange(rows[0], rows);
        CHECK(sel.Entities() == std::vector<EntityID>{rows[0], rows[1]});
        CHECK(sel.Primary() == rows[0]);
    }

    TEST_CASE("Range without an anchor in the order acts like a click") {
        SceneManager                scene;
        const EntityID              hidden = scene.CreateEntity("Hidden");
        const std::vector<EntityID> rows   = {scene.CreateEntity("R0"), scene.CreateEntity("R1")};

        Selection sel;
        sel.SelectRange(rows[1], rows); // nothing selected yet
        CHECK(sel.Entities() == std::vector<EntityID>{rows[1]});

        sel.Set(hidden); // anchor not among the visible rows
        sel.SelectRange(rows[0], rows);
        CHECK(sel.Entities() == std::vector<EntityID>{rows[0]});
    }

    TEST_CASE("SetAll selects every entity once, the last one primary") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");

        Selection sel;
        sel.SetAll({a, b, a, INVALID_ENTITY});
        CHECK(sel.Count() == 2);
        CHECK(sel.Primary() == b);
    }

    TEST_CASE("Prune drops deleted entities and reassigns the primary") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        const EntityID c = scene.CreateEntity("C");

        Selection sel;
        sel.SetAll({a, b, c});
        CHECK_FALSE(sel.Prune(&scene)); // nothing gone

        scene.DestroyEntity(c);
        CHECK(sel.Prune(&scene));
        CHECK(sel.Count() == 2);
        CHECK(sel.Primary() == b);

        scene.Clear();
        CHECK(sel.Prune(&scene));
        CHECK(sel.IsEmpty());
        CHECK(sel.Primary() == INVALID_ENTITY);
    }

    TEST_CASE("TopMost drops entities with a selected ancestor") {
        SceneManager   scene;
        const EntityID root       = scene.CreateEntity("Root");
        const EntityID child      = scene.CreateEntity("Child");
        const EntityID grandchild = scene.CreateEntity("Grandchild");
        const EntityID other      = scene.CreateEntity("Other");
        scene.SetParent(child, root);
        scene.SetParent(grandchild, child);

        Selection sel;
        sel.SetAll({grandchild, other, root});
        CHECK(sel.TopMost(&scene) == std::vector<EntityID>{other, root}); // grandchild via root, two levels up

        sel.SetAll({grandchild, child});
        CHECK(sel.TopMost(&scene) == std::vector<EntityID>{child});

        sel.SetAll({grandchild});
        CHECK(sel.TopMost(&scene) == std::vector<EntityID>{grandchild});
    }

    TEST_CASE("Clear empties the selection") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");

        Selection sel;
        sel.Set(a);
        sel.Clear();
        CHECK(sel.IsEmpty());
        CHECK(sel.Primary() == INVALID_ENTITY);
        CHECK(sel.TopMost(&scene).empty());
    }
}