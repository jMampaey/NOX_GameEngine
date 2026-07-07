#include <doctest/doctest.h>
#include "scene_manager.hpp"
#include "math.hpp"
#include <cmath>
#include <cstring>

// ── Helpers ────────────────────────────────────────────────────────────────

static constexpr float k_epsilon = 1e-4f;

static bool Near(float a, float b) { return fabsf(a - b) < k_epsilon; }

static bool Near(const mat4& a, const mat4& b)
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (!Near(a.m[r][c], b.m[r][c])) return false;
    return true;
}

// Pull the translation out of a world-space TRS matrix.
// Our mat4 stores translation in row 3 (m[3][0..2]).
static vec3 ExtractPosition(const mat4& m)
{
    return { m.m[3][0], m.m[3][1], m.m[3][2] };
}

// ── Entity lifecycle ───────────────────────────────────────────────────────

TEST_SUITE("Scene — entity lifecycle")
{
    TEST_CASE("CreateEntity returns a valid entity")
    {
        SceneManager scene;
        scene.Init();
        EntityID e = scene.CreateEntity("Foo");
        CHECK(e != INVALID_ENTITY);
    }

    TEST_CASE("Entity name round-trips correctly")
    {
        SceneManager scene;
        scene.Init();
        EntityID e = scene.CreateEntity("MyEntity");

        char buf[64] = {};
        scene.GetEntityName(e, buf, sizeof(buf));
        CHECK(strcmp(buf, "MyEntity") == 0);
    }

    TEST_CASE("Null name falls back to default name and doesn't crash")
    {
        SceneManager scene;
        scene.Init();
        EntityID e = scene.CreateEntity(nullptr);

        char buf[64] = {};
        scene.GetEntityName(e, buf, sizeof(buf));
        // Should produce a non-empty string — the fallback is "Entity"
        CHECK(strlen(buf) > 0);
    }

    TEST_CASE("GetEntityName with null outBuffer doesn't crash")
    {
        SceneManager scene;
        scene.Init();
        EntityID e = scene.CreateEntity("Safe");
        // Must not crash — implementation guards against nullptr outBuffer
        scene.GetEntityName(e, nullptr, 64);
    }

    TEST_CASE("DestroyEntity re-parents children to grandparent")
    {
        // Hierarchy: root -> middle -> child
        // Destroying 'middle' should give 'child' to 'root'
        SceneManager scene;
        scene.Init();

        EntityID root   = scene.CreateEntity("Root");
        EntityID middle = scene.CreateEntity("Middle");
        EntityID child  = scene.CreateEntity("Child");

        scene.SetParent(middle, root);
        scene.SetParent(child, middle);

        scene.DestroyEntity(middle);

        // Child should now report 'root' as its parent via GetChildren
        EntityID children[8];
        uint32_t count = 0;
        scene.GetChildren(root, children, &count);

        REQUIRE(count == 1);
        CHECK(children[0] == child);
    }

    TEST_CASE("DestroyEntity on a leaf doesn't disturb siblings")
    {
        SceneManager scene;
        scene.Init();

        EntityID root  = scene.CreateEntity("Root");
        EntityID leaf1 = scene.CreateEntity("Leaf1");
        EntityID leaf2 = scene.CreateEntity("Leaf2");

        scene.SetParent(leaf1, root);
        scene.SetParent(leaf2, root);

        scene.DestroyEntity(leaf1);

        EntityID children[8];
        uint32_t count = 0;
        scene.GetChildren(root, children, &count);

        REQUIRE(count == 1);
        CHECK(children[0] == leaf2);
    }
}

// ── Hierarchy ──────────────────────────────────────────────────────────────

TEST_SUITE("Scene — hierarchy")
{
    TEST_CASE("New entities are roots by default")
    {
        SceneManager scene;
        scene.Init();

        EntityID a = scene.CreateEntity("A");
        EntityID b = scene.CreateEntity("B");

        EntityID roots[8];
        uint32_t count = scene.GetRootEntities(roots, 8);

        CHECK(count == 2);
    }

    TEST_CASE("SetParent removes entity from root list")
    {
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child  = scene.CreateEntity("Child");

        scene.SetParent(child, parent);

        EntityID roots[8];
        uint32_t count = scene.GetRootEntities(roots, 8);

        // Only the parent should be a root now
        REQUIRE(count == 1);
        CHECK(roots[0] == parent);
    }

    TEST_CASE("GetChildren returns correct children, none for a leaf")
    {
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID c1     = scene.CreateEntity("C1");
        EntityID c2     = scene.CreateEntity("C2");

        scene.SetParent(c1, parent);
        scene.SetParent(c2, parent);

        EntityID children[8];
        uint32_t count = 0;
        scene.GetChildren(parent, children, &count);
        CHECK(count == 2);

        // Leaf has no children
        uint32_t leaf_count = 0;
        scene.GetChildren(c1, nullptr, &leaf_count);
        CHECK(leaf_count == 0);
    }

    TEST_CASE("GetChildren is sorted by order field, not entity ID")
    {
        // Create children in one order, assign sibling order in reverse,
        // then verify GetChildren returns them by ascending order value.
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID first  = scene.CreateEntity("First");   // should appear first
        EntityID second = scene.CreateEntity("Second");
        EntityID third  = scene.CreateEntity("Third");

        scene.SetParent(first,  parent);
        scene.SetParent(second, parent);
        scene.SetParent(third,  parent);

        // Assign order values that disagree with creation order
        scene.SetSiblingOrder(third,  0);
        scene.SetSiblingOrder(first,  1);
        scene.SetSiblingOrder(second, 2);

        EntityID children[8];
        uint32_t count = 0;
        scene.GetChildren(parent, children, &count);

        REQUIRE(count == 3);
        CHECK(children[0] == third);
        CHECK(children[1] == first);
        CHECK(children[2] == second);
    }

    TEST_CASE("GetRootEntities respects maxCount limit")
    {
        SceneManager scene;
        scene.Init();

        for (int i = 0; i < 10; ++i)
            scene.CreateEntity("Root");

        EntityID roots[4];
        uint32_t count = scene.GetRootEntities(roots, 4);
        CHECK(count == 4);
    }

    TEST_CASE("SetParent to INVALID_ENTITY promotes entity back to root")
    {
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child  = scene.CreateEntity("Child");

        scene.SetParent(child, parent);

        // Verify it's not a root
        {
            EntityID roots[8];
            uint32_t count = scene.GetRootEntities(roots, 8);
            CHECK(count == 1);
        }

        // Detach
        scene.SetParent(child, INVALID_ENTITY);

        {
            EntityID roots[8];
            uint32_t count = scene.GetRootEntities(roots, 8);
            CHECK(count == 2);
        }
    }

    TEST_CASE("Three-level hierarchy: grandparent, parent, child")
    {
        SceneManager scene;
        scene.Init();

        EntityID grandparent = scene.CreateEntity("Grandparent");
        EntityID parent      = scene.CreateEntity("Parent");
        EntityID child       = scene.CreateEntity("Child");

        scene.SetParent(parent, grandparent);
        scene.SetParent(child, parent);

        // Grandparent is a root
        EntityID roots[8];
        uint32_t root_count = scene.GetRootEntities(roots, 8);
        REQUIRE(root_count == 1);
        CHECK(roots[0] == grandparent);

        // Parent is child of grandparent
        EntityID gp_children[8];
        uint32_t gp_child_count = 0;
        scene.GetChildren(grandparent, gp_children, &gp_child_count);
        REQUIRE(gp_child_count == 1);
        CHECK(gp_children[0] == parent);

        // Child is child of parent
        EntityID p_children[8];
        uint32_t p_child_count = 0;
        scene.GetChildren(parent, p_children, &p_child_count);
        REQUIRE(p_child_count == 1);
        CHECK(p_children[0] == child);
    }
}

// ── Transform queries ──────────────────────────────────────────────────────

TEST_SUITE("Scene — transforms")
{
    TEST_CASE("Root entity with no transform has an identity world transform")
    {
        SceneManager scene;
        scene.Init();

        EntityID e = scene.CreateEntity("Root");

        mat4 world = {};
        scene.GetWorldTransform(e, &world);

        CHECK(Near(world, Math::Identity()));
    }

    TEST_CASE("SetLocalPosition is reflected in world transform for a root entity")
    {
        SceneManager scene;
        scene.Init();

        EntityID e = scene.CreateEntity("Root");
        scene.SetLocalPosition(e, { 3.f, 5.f, 7.f });

        mat4 world = {};
        scene.GetWorldTransform(e, &world);
        vec3 pos = ExtractPosition(world);

        CHECK(Near(pos.x, 3.f));
        CHECK(Near(pos.y, 5.f));
        CHECK(Near(pos.z, 7.f));
    }

    TEST_CASE("Child world position equals parent position plus child local position")
    {
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child  = scene.CreateEntity("Child");

        scene.SetParent(child, parent);
        scene.SetLocalPosition(parent, { 10.f, 0.f,  0.f });
        scene.SetLocalPosition(child,  {  0.f, 5.f,  0.f });

        mat4 world = {};
        scene.GetWorldTransform(child, &world);
        vec3 pos = ExtractPosition(world);

        CHECK(Near(pos.x, 10.f));
        CHECK(Near(pos.y,  5.f));
        CHECK(Near(pos.z,  0.f));
    }

    TEST_CASE("Three-level chain accumulates translations correctly")
    {
        SceneManager scene;
        scene.Init();

        EntityID grandparent = scene.CreateEntity("Grandparent");
        EntityID parent      = scene.CreateEntity("Parent");
        EntityID child       = scene.CreateEntity("Child");

        scene.SetParent(parent, grandparent);
        scene.SetParent(child, parent);

        scene.SetLocalPosition(grandparent, { 1.f, 0.f, 0.f });
        scene.SetLocalPosition(parent,      { 0.f, 2.f, 0.f });
        scene.SetLocalPosition(child,       { 0.f, 0.f, 3.f });

        mat4 world = {};
        scene.GetWorldTransform(child, &world);
        vec3 pos = ExtractPosition(world);

        CHECK(Near(pos.x, 1.f));
        CHECK(Near(pos.y, 2.f));
        CHECK(Near(pos.z, 3.f));
    }

    TEST_CASE("Parent scale is inherited by child position")
    {
        // A parent scaled 2x on X should push the child's local X offset
        // out to twice the distance in world space.
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child  = scene.CreateEntity("Child");

        scene.SetParent(child, parent);
        scene.SetLocalScale(parent, { 2.f, 1.f, 1.f });
        scene.SetLocalPosition(child, { 5.f, 0.f, 0.f });

        mat4 world = {};
        scene.GetWorldTransform(child, &world);
        vec3 pos = ExtractPosition(world);

        CHECK(Near(pos.x, 10.f));  // 5 * 2
        CHECK(Near(pos.y,  0.f));
        CHECK(Near(pos.z,  0.f));
    }

    TEST_CASE("Root entity with uniform scale has identity rotation and correct diagonal")
    {
        SceneManager scene;
        scene.Init();

        EntityID e = scene.CreateEntity("Scaled");
        scene.SetLocalScale(e, { 3.f, 3.f, 3.f });

        mat4 world = {};
        scene.GetWorldTransform(e, &world);

        CHECK(Near(world.m[0][0], 3.f));
        CHECK(Near(world.m[1][1], 3.f));
        CHECK(Near(world.m[2][2], 3.f));
        CHECK(Near(world.m[3][3], 1.f));
    }

    TEST_CASE("GetWorldTransform with null out-pointer does not crash")
    {
        SceneManager scene;
        scene.Init();

        EntityID e = scene.CreateEntity("Safe");
        scene.GetWorldTransform(e, nullptr);
    }

    TEST_CASE("Detached entity world transform matches its local transform")
    {
        // After removing the parent link the child should behave like a root
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child  = scene.CreateEntity("Child");

        scene.SetParent(child, parent);
        scene.SetLocalPosition(parent, { 100.f, 0.f, 0.f });
        scene.SetLocalPosition(child,  {   5.f, 0.f, 0.f });

        // Detach
        scene.SetParent(child, INVALID_ENTITY);

        mat4 world = {};
        scene.GetWorldTransform(child, &world);
        vec3 pos = ExtractPosition(world);

        // Should now be just the child's own local position
        CHECK(Near(pos.x, 5.f));
        CHECK(Near(pos.y, 0.f));
        CHECK(Near(pos.z, 0.f));
    }
}