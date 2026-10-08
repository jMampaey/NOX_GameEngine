#include <doctest/doctest.h>
#include "scene_manager.hpp"
#include "math.hpp"
#include <cstring>

// ── Helpers ────────────────────────────────────────────────────────────────

static constexpr auto EPSILON = 1e-4f;

static bool Near(const float a, const float b) { return fabsf(a - b) < EPSILON; }

static bool Near(const mat4& a, const mat4& b) {
    for (auto r = 0; r < 4; ++r) for (auto c = 0; c < 4; ++c) if (!Near(a.m[r][c], b.m[r][c])) return false;
    return true;
}

// Pull the translation out of a world-space TRS matrix.
// Our mat4 stores translation in row 3 (m[3][0..2]).
static vec3 ExtractPosition(const mat4& m) { return {m.m[3][0], m.m[3][1], m.m[3][2]}; }

// ── Entity lifecycle ───────────────────────────────────────────────────────

TEST_SUITE("Scene - entity lifecycle") {
    TEST_CASE("CreateEntity returns a valid entity") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("Foo");
        CHECK(e != INVALID_ENTITY);
    }

    TEST_CASE("Entity name round-trips correctly") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("MyEntity");

        char buf[64] = {};
        scene.GetEntityName(e, buf, sizeof(buf));
        CHECK(strcmp(buf, "MyEntity") == 0);
    }

    TEST_CASE("Null name falls back to default name and doesn't crash") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity(nullptr);

        char buf[64] = {};
        scene.GetEntityName(e, buf, sizeof(buf));
        // Should produce a non-empty string - the fallback is "Entity"
        CHECK(strlen(buf) > 0);
    }

    TEST_CASE("GetEntityName with null outBuffer doesn't crash") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("Safe");
        // Must not crash - implementation guards against nullptr outBuffer
        scene.GetEntityName(e, nullptr, 64);
    }

    TEST_CASE("DestroyEntity re-parents children to grandparent") {
        // Hierarchy: root -> middle -> child
        // Destroying 'middle' should give 'child' to 'root'
        SceneManager scene;
        scene.Init();

        EntityID root = scene.CreateEntity("Root");
        EntityID middle = scene.CreateEntity("Middle");
        EntityID child = scene.CreateEntity("Child");

        scene.SetParent(middle, root);
        scene.SetParent(child, middle);

        scene.DestroyEntity(middle);

        // Child should now report 'root' as its parent via GetChildren
        EntityID children[8];
        uint32_t count = 0;
        scene.GetChildren(root, children, 8, &count);

        REQUIRE(count == 1);
        CHECK(children[0] == child);
    }

    TEST_CASE("DestroyEntity on a leaf doesn't disturb siblings") {
        SceneManager scene;
        scene.Init();

        EntityID root = scene.CreateEntity("Root");
        EntityID leaf1 = scene.CreateEntity("Leaf1");
        EntityID leaf2 = scene.CreateEntity("Leaf2");

        scene.SetParent(leaf1, root);
        scene.SetParent(leaf2, root);

        scene.DestroyEntity(leaf1);

        EntityID children[8];
        uint32_t count = 0;
        scene.GetChildren(root, children, 8, &count);

        REQUIRE(count == 1);
        CHECK(children[0] == leaf2);
    }
}

// ── Hierarchy ──────────────────────────────────────────────────────────────

TEST_SUITE("Scene - hierarchy") {
    TEST_CASE("New entities are roots by default") {
        SceneManager scene;
        scene.Init();

        scene.CreateEntity("A");
        scene.CreateEntity("B");

        EntityID roots[8];
        const uint32_t count = scene.GetRootEntities(roots, 8);

        CHECK(count == 2);
    }

    TEST_CASE("SetParent removes entity from root list") {
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child = scene.CreateEntity("Child");

        scene.SetParent(child, parent);

        EntityID roots[8];
        uint32_t count = scene.GetRootEntities(roots, 8);

        // Only the parent should be a root now
        REQUIRE(count == 1);
        CHECK(roots[0] == parent);
    }

    TEST_CASE("GetChildren returns correct children, none for a leaf") {
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID c1 = scene.CreateEntity("C1");
        EntityID c2 = scene.CreateEntity("C2");

        scene.SetParent(c1, parent);
        scene.SetParent(c2, parent);

        EntityID children[8];
        uint32_t count = 0;
        scene.GetChildren(parent, children, 8, &count);
        CHECK(count == 2);

        // Leaf has no children
        uint32_t leaf_count = 0;
        scene.GetChildren(c1, nullptr, 0, &leaf_count);
        CHECK(leaf_count == 0);
    }

    TEST_CASE("GetChildren is sorted by order field, not entity ID") {
        // Create children in one order, assign sibling order in reverse,
        // then verify GetChildren returns them by ascending order value.
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID first = scene.CreateEntity("First"); // should appear first
        EntityID second = scene.CreateEntity("Second");
        EntityID third = scene.CreateEntity("Third");

        scene.SetParent(first, parent);
        scene.SetParent(second, parent);
        scene.SetParent(third, parent);

        // Assign order values that disagree with creation order
        scene.SetSiblingOrder(third, 0);
        scene.SetSiblingOrder(first, 1);
        scene.SetSiblingOrder(second, 2);

        EntityID children[8];
        uint32_t count = 0;
        scene.GetChildren(parent, children, 8, &count);

        REQUIRE(count == 3);
        CHECK(children[0] == third);
        CHECK(children[1] == first);
        CHECK(children[2] == second);
    }

    TEST_CASE("GetChildren respects capacity and still returns true count") {
        // Create more children than the buffer can hold and verify:
        //   - only 'capacity' entries are written (no buffer overrun)
        //   - outCount reflects the real total, not the clamped write count
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        for (auto i = 0; i < 5; ++i) {
            EntityID child = scene.CreateEntity("Child");
            scene.SetParent(child, parent);
        }

        EntityID buf[3];
        uint32_t count = 0;
        scene.GetChildren(parent, buf, 3, &count);

        // True child count is 5 even though the buffer only holds 3
        CHECK(count == 5);
        // Each written slot must be a valid entity (not INVALID_ENTITY)
        for (unsigned int i : buf)
            CHECK(i != INVALID_ENTITY);
    }

    TEST_CASE("GetRootEntities respects maxCount limit") {
        SceneManager scene;
        scene.Init();

        for (auto i = 0; i < 10; ++i) scene.CreateEntity("Root");

        EntityID roots[4];
        const uint32_t count = scene.GetRootEntities(roots, 4);
        CHECK(count == 4);
    }

    TEST_CASE("SetParent rejects a direct cycle (child parented to itself)") {
        SceneManager scene;
        scene.Init();

        EntityID a = scene.CreateEntity("A");
        scene.SetParent(a, a); // would make A its own parent

        // A must still be a root — the call should have been silently rejected
        EntityID roots[8];
        const uint32_t count = scene.GetRootEntities(roots, 8);
        REQUIRE(count == 1);
        CHECK(roots[0] == a);
    }

    TEST_CASE("SetParent rejects an indirect cycle (descendant reparented to ancestor)") {
        SceneManager scene;
        scene.Init();

        EntityID grandparent = scene.CreateEntity("Grandparent");
        EntityID parent = scene.CreateEntity("Parent");
        EntityID child = scene.CreateEntity("Child");

        scene.SetParent(parent, grandparent);
        scene.SetParent(child, parent);

        // Attempting to make grandparent a child of child would create a cycle
        scene.SetParent(grandparent, child);

        // Grandparent must still be a root
        EntityID roots[8];
        const uint32_t count = scene.GetRootEntities(roots, 8);
        REQUIRE(count == 1);
        CHECK(roots[0] == grandparent);
    }

    TEST_CASE("SetParent to INVALID_ENTITY promotes entity back to root") {
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child = scene.CreateEntity("Child");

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

    TEST_CASE("Three-level hierarchy: grandparent, parent, child") {
        SceneManager scene;
        scene.Init();

        EntityID grandparent = scene.CreateEntity("Grandparent");
        EntityID parent = scene.CreateEntity("Parent");
        EntityID child = scene.CreateEntity("Child");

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
        scene.GetChildren(grandparent, gp_children, 8, &gp_child_count);
        REQUIRE(gp_child_count == 1);
        CHECK(gp_children[0] == parent);

        // Child is child of parent
        EntityID p_children[8];
        uint32_t p_child_count = 0;
        scene.GetChildren(parent, p_children, 8, &p_child_count);
        REQUIRE(p_child_count == 1);
        CHECK(p_children[0] == child);
    }
}

    TEST_CASE("Node with children followed by a sibling: sibling returns its own children (F2 regression)") {
        // This is the data-layer invariant that the F2 panel bug violates.
        // SceneTreePanel::DrawEntityNode used a `static EntityID children[256]`
        // buffer. When NodeA's children were fetched into it, recursing into
        // child B would overwrite the buffer. On return, the loop continued
        // iterating the now-corrupt buffer, drawing wrong entities for sibling C.
        //
        // The fix is trivial (remove `static`), but the bug survived a phantom-fix
        // commit because there was no test for this shape of hierarchy.
        //
        // Layout:
        //   root
        //   ├── nodeA
        //   │   ├── childA1
        //   │   └── childA2
        //   └── nodeB          ← sibling of nodeA
        //       └── childB1    ← must be returned when querying nodeB, not childA*
        SceneManager scene;
        scene.Init();

        const EntityID root   = scene.CreateEntity("Root");
        const EntityID nodeA  = scene.CreateEntity("NodeA");
        const EntityID childA1 = scene.CreateEntity("ChildA1");
        const EntityID childA2 = scene.CreateEntity("ChildA2");
        const EntityID nodeB  = scene.CreateEntity("NodeB");
        const EntityID childB1 = scene.CreateEntity("ChildB1");

        scene.SetParent(nodeA,   root);
        scene.SetParent(childA1, nodeA);
        scene.SetParent(childA2, nodeA);
        scene.SetParent(nodeB,   root);
        scene.SetParent(childB1, nodeB);

        // Verify nodeA's children first (ensures the scene data is correct)
        EntityID bufA[8];
        uint32_t countA = 0;
        scene.GetChildren(nodeA, bufA, 8, &countA);
        REQUIRE(countA == 2);

        // Now query nodeB — must return childB1, not anything from nodeA's subtree
        EntityID bufB[8];
        uint32_t countB = 0;
        scene.GetChildren(nodeB, bufB, 8, &countB);
        REQUIRE(countB == 1);
        CHECK(bufB[0] == childB1);
    }

// ── Transform queries ──────────────────────────────────────────────────────

TEST_SUITE("Scene - transforms") {
    TEST_CASE("Root entity with no transform has an identity world transform") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("Root");

        mat4 world = {};
        scene.GetWorldTransform(e, &world);

        CHECK(Near(world, Math::Identity()));
    }

    TEST_CASE("SetLocalPosition is reflected in world transform for a root entity") {
        SceneManager scene;
        scene.Init();

        EntityID e = scene.CreateEntity("Root");
        scene.SetLocalPosition(e, {3.f, 5.f, 7.f});

        mat4 world = {};
        scene.GetWorldTransform(e, &world);
        vec3 pos = ExtractPosition(world);

        CHECK(Near(pos.x, 3.f));
        CHECK(Near(pos.y, 5.f));
        CHECK(Near(pos.z, 7.f));
    }

    TEST_CASE("Child world position equals parent position plus child local position") {
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child = scene.CreateEntity("Child");

        scene.SetParent(child, parent);
        scene.SetLocalPosition(parent, {10.f, 0.f, 0.f});
        scene.SetLocalPosition(child, {0.f, 5.f, 0.f});

        mat4 world = {};
        scene.GetWorldTransform(child, &world);
        vec3 pos = ExtractPosition(world);

        CHECK(Near(pos.x, 10.f));
        CHECK(Near(pos.y, 5.f));
        CHECK(Near(pos.z, 0.f));
    }

    TEST_CASE("Three-level chain accumulates translations correctly") {
        SceneManager scene;
        scene.Init();

        EntityID grandparent = scene.CreateEntity("Grandparent");
        EntityID parent = scene.CreateEntity("Parent");
        EntityID child = scene.CreateEntity("Child");

        scene.SetParent(parent, grandparent);
        scene.SetParent(child, parent);

        scene.SetLocalPosition(grandparent, {1.f, 0.f, 0.f});
        scene.SetLocalPosition(parent, {0.f, 2.f, 0.f});
        scene.SetLocalPosition(child, {0.f, 0.f, 3.f});

        mat4 world = {};
        scene.GetWorldTransform(child, &world);
        vec3 pos = ExtractPosition(world);

        CHECK(Near(pos.x, 1.f));
        CHECK(Near(pos.y, 2.f));
        CHECK(Near(pos.z, 3.f));
    }

    TEST_CASE("Parent scale is inherited by child position") {
        // A parent scaled 2x on X should push the child's local X offset
        // out to twice the distance in world space.
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child = scene.CreateEntity("Child");

        scene.SetParent(child, parent);
        scene.SetLocalScale(parent, {2.f, 1.f, 1.f});
        scene.SetLocalPosition(child, {5.f, 0.f, 0.f});

        mat4 world = {};
        scene.GetWorldTransform(child, &world);
        vec3 pos = ExtractPosition(world);

        CHECK(Near(pos.x, 10.f)); // 5 * 2
        CHECK(Near(pos.y, 0.f));
        CHECK(Near(pos.z, 0.f));
    }

    TEST_CASE("Root entity with uniform scale has identity rotation and correct diagonal") {
        SceneManager scene;
        scene.Init();

        EntityID e = scene.CreateEntity("Scaled");
        scene.SetLocalScale(e, {3.f, 3.f, 3.f});

        mat4 world = {};
        scene.GetWorldTransform(e, &world);

        CHECK(Near(world.m[0][0], 3.f));
        CHECK(Near(world.m[1][1], 3.f));
        CHECK(Near(world.m[2][2], 3.f));
        CHECK(Near(world.m[3][3], 1.f));
    }

    TEST_CASE("GetWorldTransform with null out-pointer does not crash") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("Safe");
        scene.GetWorldTransform(e, nullptr);
    }

    TEST_CASE("Detached entity world transform matches its local transform") {
        // After removing the parent link the child should behave like a root
        SceneManager scene;
        scene.Init();

        EntityID parent = scene.CreateEntity("Parent");
        EntityID child = scene.CreateEntity("Child");

        scene.SetParent(child, parent);
        scene.SetLocalPosition(parent, {100.f, 0.f, 0.f});
        scene.SetLocalPosition(child, {5.f, 0.f, 0.f});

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

// ── Materials ──────────────────────────────────────────────────────────────
// nox.Material refers to a material ASSET by AssetID (Phase 19). The scene
// doesn't care whether the asset exists or is loaded — only the ID is stored.

namespace {
    AssetID Mat(const uint64_t n) { return AssetID{0x4D41540000000000ull + n, n}; }
}

TEST_SUITE("Scene - materials") {
    TEST_CASE("Entity with no MaterialComponent returns INVALID_ASSET") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("A");
        AssetID material = Mat(42);
        auto tint = 0u;
        scene.GetMaterial(e, &material, &tint);

        CHECK(material == INVALID_ASSET);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("SetMaterial / GetMaterial round-trip preserves the asset ID and tint") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("A");
        scene.SetMaterial(e, Mat(7), 0xFF0000FF);

        AssetID material;
        auto tint = 0u;
        scene.GetMaterial(e, &material, &tint);

        CHECK(material == Mat(7));
        CHECK(tint == 0xFF0000FF);
    }

    TEST_CASE("SetMaterial overwrites a previous assignment") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("A");
        scene.SetMaterial(e, Mat(1), 0xFFFFFFFF);
        scene.SetMaterial(e, Mat(2), 0xFF0000FF); // overwrite

        AssetID material;
        auto tint = 0u;
        scene.GetMaterial(e, &material, &tint);

        CHECK(material == Mat(2));
        CHECK(tint == 0xFF0000FF);
    }

    TEST_CASE("SetMaterial with INVALID_ASSET removes the component") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("A");
        scene.SetMaterial(e, Mat(5), 0xAABBCCDD);
        scene.SetMaterial(e, INVALID_ASSET); // remove

        AssetID material = Mat(99);
        auto tint = 0u;
        scene.GetMaterial(e, &material, &tint);

        CHECK(material == INVALID_ASSET);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("SetMaterial with INVALID_ASSET on entity with no component is a no-op") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("A");
        // Must not crash — entity never had a MaterialComponent
        scene.SetMaterial(e, INVALID_ASSET);

        AssetID material = Mat(99);
        auto tint = 0u;
        scene.GetMaterial(e, &material, &tint);

        CHECK(material == INVALID_ASSET);
        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("Default tint override is 0xFFFFFFFF when not specified") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("A");
        scene.SetMaterial(e, Mat(3)); // no tint arg — should default to 0xFFFFFFFF

        auto tint = 0u;
        scene.GetMaterial(e, nullptr, &tint);

        CHECK(tint == 0xFFFFFFFF);
    }

    TEST_CASE("GetMaterial with null out-pointers does not crash") {
        SceneManager scene;
        scene.Init();

        const EntityID e = scene.CreateEntity("A");
        scene.SetMaterial(e, Mat(1), 0xFF0000FF);
        scene.GetMaterial(e, nullptr, nullptr); // must not crash
    }

    TEST_CASE("Two entities can use the same material asset independently") {
        SceneManager scene;
        scene.Init();

        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");

        // Both use material 4, with different tint overrides
        scene.SetMaterial(a, Mat(4), 0xFF0000FF);
        scene.SetMaterial(b, Mat(4), 0xFF00FF00);

        AssetID materialA, materialB;
        auto tintA = 0u, tintB = 0u;
        scene.GetMaterial(a, &materialA, &tintA);
        scene.GetMaterial(b, &materialB, &tintB);

        CHECK(materialA == Mat(4));
        CHECK(materialB == Mat(4));
        CHECK(tintA == 0xFF0000FF);
        CHECK(tintB == 0xFF00FF00);
    }
}
// ── Phase 14: names, queries, meshes, rigidbodies, Clear ───────────────────

TEST_SUITE("Scene - components and queries") {
    TEST_CASE("SetEntityName renames, null is ignored, long names are truncated") {
        SceneManager scene;
        const EntityID e = scene.CreateEntity("Old");

        scene.SetEntityName(e, "New");
        char name[64];
        scene.GetEntityName(e, name, sizeof(name));
        CHECK(strcmp(name, "New") == 0);

        scene.SetEntityName(e, nullptr);
        scene.GetEntityName(e, name, sizeof(name));
        CHECK(strcmp(name, "New") == 0);

        char longName[100];
        memset(longName, 'x', sizeof(longName) - 1);
        longName[sizeof(longName) - 1] = '\0';
        scene.SetEntityName(e, longName);
        scene.GetEntityName(e, name, sizeof(name));
        CHECK(strlen(name) == 63);
    }

    TEST_CASE("GetAllEntities: null buffer returns the total, a buffer is filled up to maxCount") {
        SceneManager scene;
        const EntityID root  = scene.CreateEntity("Root");
        const EntityID child = scene.CreateEntity("Child");
        scene.CreateEntity("Other");
        scene.SetParent(child, root); // children count too, not only roots

        CHECK(scene.GetAllEntities(nullptr, 0) == 3);

        EntityID all[8] = {};
        REQUIRE(scene.GetAllEntities(all, 8) == 3);
        bool sawChild = false;
        for (uint32_t i = 0; i < 3; ++i) sawChild |= all[i] == child;
        CHECK(sawChild);

        EntityID two[2] = {};
        CHECK(scene.GetAllEntities(two, 2) == 2);
    }

    TEST_CASE("FindEntityByName finds an exact match or returns INVALID_ENTITY") {
        SceneManager scene;
        scene.CreateEntity("Floor");
        const EntityID box = scene.CreateEntity("Box");

        CHECK(scene.FindEntityByName("Box") == box);
        CHECK(scene.FindEntityByName("box") == INVALID_ENTITY); // case-sensitive
        CHECK(scene.FindEntityByName("Bo") == INVALID_ENTITY);
        CHECK(scene.FindEntityByName(nullptr) == INVALID_ENTITY);
    }

    TEST_CASE("Mesh: set, get, overwrite and remove with INVALID_ASSET") {
        SceneManager scene;
        const EntityID e = scene.CreateEntity("E");

        AssetID mesh = AssetID::Generate();
        CHECK_FALSE(scene.GetMesh(e, &mesh)); // no component yet — output untouched
        CHECK(mesh.IsValid());

        const AssetID first  = AssetID::Generate();
        const AssetID second = AssetID::Generate();
        scene.SetMesh(e, first);
        AssetID out;
        REQUIRE(scene.GetMesh(e, &out));
        CHECK(out == first);

        scene.SetMesh(e, second);
        REQUIRE(scene.GetMesh(e, &out));
        CHECK(out == second);

        scene.SetMesh(e, INVALID_ASSET);
        CHECK_FALSE(scene.GetMesh(e, nullptr));
    }

    TEST_CASE("Mesh calls on an invalid entity are safe") {
        SceneManager scene;
        scene.SetMesh(INVALID_ENTITY, AssetID::Generate());
        CHECK_FALSE(scene.GetMesh(INVALID_ENTITY, nullptr));
    }

    TEST_CASE("RigidBody: every field round-trips, nullptr removes") {
        SceneManager scene;
        const EntityID e = scene.CreateEntity("E");
        CHECK_FALSE(scene.GetRigidBody(e, nullptr));

        RigidBodyDesc desc;
        desc.shape       = ShapeType::Capsule;
        desc.motion      = MotionType::Kinematic;
        desc.halfExtents = {1.f, 2.f, 3.f};
        desc.radius      = 0.25f;
        desc.halfHeight  = 0.75f;
        desc.mass        = 12.5f;
        scene.SetRigidBody(e, &desc);

        RigidBodyDesc out;
        REQUIRE(scene.GetRigidBody(e, &out));
        CHECK(out.shape == ShapeType::Capsule);
        CHECK(out.motion == MotionType::Kinematic);
        CHECK(out.halfExtents == vec3{1.f, 2.f, 3.f});
        CHECK(out.radius == 0.25f);
        CHECK(out.halfHeight == 0.75f);
        CHECK(out.mass == 12.5f);

        desc.motion = MotionType::Static; // overwrite in place
        scene.SetRigidBody(e, &desc);
        REQUIRE(scene.GetRigidBody(e, &out));
        CHECK(out.motion == MotionType::Static);

        scene.SetRigidBody(e, nullptr);
        CHECK_FALSE(scene.GetRigidBody(e, &out));
    }

    TEST_CASE("Components are independent of each other") {
        SceneManager scene;
        const EntityID e = scene.CreateEntity("E");
        const RigidBodyDesc desc;
        scene.SetMesh(e, AssetID::Generate());
        scene.SetRigidBody(e, &desc);
        scene.SetMaterial(e, Mat(3));

        scene.SetMesh(e, INVALID_ASSET); // removing the mesh keeps the rest
        CHECK(scene.GetRigidBody(e, nullptr));
        AssetID material;
        scene.GetMaterial(e, &material, nullptr);
        CHECK(material == Mat(3));
    }

    TEST_CASE("GetParent returns the parent, INVALID_ENTITY for roots and unknown entities") {
        SceneManager scene;
        const EntityID root  = scene.CreateEntity("Root");
        const EntityID child = scene.CreateEntity("Child");
        scene.SetParent(child, root);

        CHECK(scene.GetParent(child) == root);
        CHECK(scene.GetParent(root) == INVALID_ENTITY);
        CHECK(scene.GetParent(INVALID_ENTITY) == INVALID_ENTITY);

        scene.SetParent(child, INVALID_ENTITY);
        CHECK(scene.GetParent(child) == INVALID_ENTITY);
    }

    TEST_CASE("Clear removes every entity and CreateEntity keeps working") {
        SceneManager scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.SetParent(b, a);
        scene.SetMesh(a, AssetID::Generate());

        scene.Clear();
        CHECK(scene.GetAllEntities(nullptr, 0) == 0);
        CHECK(scene.GetRootEntities(nullptr, 16) == 0);
        CHECK(scene.FindEntityByName("A") == INVALID_ENTITY);

        const EntityID c = scene.CreateEntity("C");
        CHECK(c != INVALID_ENTITY);
        CHECK(scene.GetAllEntities(nullptr, 0) == 1);
        CHECK_FALSE(scene.GetMesh(c, nullptr)); // no component carried over
    }
}


// ── Cameras ────────────────────────────────────────────────────────────────

TEST_SUITE("Scene - cameras") {
    TEST_CASE("SetCamera / GetCamera round-trip, nullptr removes the component") {
        SceneManager scene;
        const EntityID e = scene.CreateEntity("Camera");
        CHECK_FALSE(scene.GetCamera(e, nullptr));

        CameraDesc desc;
        desc.fovYDegrees = 75.f;
        desc.nearPlane   = 0.25f;
        desc.farPlane    = 500.f;
        desc.primary     = false;
        scene.SetCamera(e, &desc);

        CameraDesc out;
        REQUIRE(scene.GetCamera(e, &out));
        CHECK(out.fovYDegrees == 75.f);
        CHECK(out.nearPlane == 0.25f);
        CHECK(out.farPlane == 500.f);
        CHECK_FALSE(out.primary);

        scene.SetCamera(e, nullptr);
        CHECK_FALSE(scene.GetCamera(e, nullptr));
    }

    TEST_CASE("GetPrimaryCamera: none, one, several (lowest ID wins), non-primary ignored") {
        SceneManager scene;
        uint32_t count = 99;
        CHECK(scene.GetPrimaryCamera(&count) == INVALID_ENTITY);
        CHECK(count == 0);

        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        const EntityID c = scene.CreateEntity("C");

        CameraDesc secondary;
        secondary.primary = false;
        scene.SetCamera(a, &secondary);
        CHECK(scene.GetPrimaryCamera(&count) == INVALID_ENTITY);
        CHECK(count == 0);

        const CameraDesc primary; // primary by default
        scene.SetCamera(c, &primary);
        CHECK(scene.GetPrimaryCamera(&count) == c);
        CHECK(count == 1);

        scene.SetCamera(b, &primary);
        CHECK(scene.GetPrimaryCamera(&count) == (b < c ? b : c));
        CHECK(count == 2);
    }

    TEST_CASE("Destroying the primary camera's entity clears it") {
        SceneManager scene;
        const EntityID e = scene.CreateEntity("Camera");
        const CameraDesc desc;
        scene.SetCamera(e, &desc);
        REQUIRE(scene.GetPrimaryCamera() == e);

        scene.DestroyEntity(e);
        CHECK(scene.GetPrimaryCamera() == INVALID_ENTITY);
    }
}


// ── Debug showcase ─────────────────────────────────────────────────────────

TEST_SUITE("Scene - debug showcase") {
    TEST_CASE("Set / has / remove, and setting twice is harmless") {
        SceneManager scene;
        const EntityID e = scene.CreateEntity("Showcase");
        CHECK_FALSE(scene.HasDebugShowcase(e));

        scene.SetDebugShowcase(e, true);
        scene.SetDebugShowcase(e, true);
        CHECK(scene.HasDebugShowcase(e));

        scene.SetDebugShowcase(e, false);
        scene.SetDebugShowcase(e, false);
        CHECK_FALSE(scene.HasDebugShowcase(e));
    }

    TEST_CASE("FindDebugShowcase: none, one, several (lowest ID), destroyed") {
        SceneManager scene;
        CHECK(scene.FindDebugShowcase() == INVALID_ENTITY);

        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.SetDebugShowcase(b, true);
        CHECK(scene.FindDebugShowcase() == b);

        scene.SetDebugShowcase(a, true);
        CHECK(scene.FindDebugShowcase() == (a < b ? a : b));

        scene.DestroyEntity(a);
        scene.DestroyEntity(b);
        CHECK(scene.FindDebugShowcase() == INVALID_ENTITY);
    }
}