#include <doctest/doctest.h>
#include "group_transform.hpp"
#include "editor_commands.hpp"
#include "component_registry.hpp"
#include "scene_manager.hpp"
#include "math.hpp"

#include <cmath>
#include <vector>

// ── Group gizmo maths (roadmap: Multi-select, step 5) ──────────────────────
// The pivot at the group's centre, and moving / rotating / scaling every
// top-most entity around it. ImGuizmo itself isn't run: a test changes the
// pivot matrix the way a drag would and applies the delta.

namespace {

bool Near(const float a, const float b) { return std::fabs(a - b) < 1e-4f; }
bool Near(const vec3& a, const vec3& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }

vec3 WorldPosition(SceneManager& scene, const EntityID e) {
    mat4 world;
    scene.GetWorldTransform(e, &world);
    return {world.m[3][0], world.m[3][1], world.m[3][2]};
}

vec3 LocalPosition(SceneManager& scene, const EntityID e) {
    vec3 p, r, s;
    scene.GetLocalTransform(e, &p, &r, &s);
    return p;
}

float Length(const vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

// What a drag does to the pivot: starts at `start`, ends at `start` then `change`
// applied around the pivot's own origin
mat4 Dragged(const mat4& start, const mat4& change) { return Math::MatMul(change, start); }

// A scene with the engine components registered, so nox.Transform exists for undo
struct RegisteredScene {
    SceneManager      scene;
    ComponentRegistry registry;
    UndoStack         stack;
    EditorCommands    commands;

    RegisteredScene() {
        scene.Init();
        scene.RegisterComponents(registry);
        scene.SetComponentRegistry(&registry);
        commands.SetScene(&scene);
        commands.SetUndoStack(&stack);
    }
};

} // namespace

TEST_SUITE("Group gizmo") {

    TEST_CASE("The pivot is the average world position of the top-most entities") {
        SceneManager   scene;
        const EntityID a      = scene.CreateEntity("A");
        const EntityID b      = scene.CreateEntity("B");
        const EntityID bChild = scene.CreateEntity("BChild");
        scene.SetParent(bChild, b);
        scene.SetLocalPosition(a, {2.f, 0.f, 0.f});
        scene.SetLocalPosition(b, {0.f, 4.f, 0.f});
        scene.SetLocalPosition(bChild, {100.f, 0.f, 0.f}); // far away, but under a selected parent

        const std::vector<EntityID> top = GroupTransform::TopMost(&scene, {bChild, a, b});
        CHECK(top == std::vector<EntityID>{a, b});
        CHECK(Near(GroupTransform::Pivot(&scene, top), vec3{1.f, 2.f, 0.f}));

        // One entity: the pivot is that entity
        CHECK(Near(GroupTransform::Pivot(&scene, {a}), vec3{2.f, 0.f, 0.f}));
    }

    TEST_CASE("Local axes come from the primary's rotation, without its scale") {
        const mat4 primary = Math::TRS({5.f, 5.f, 5.f}, {0.f, 90.f, 0.f}, {3.f, 3.f, 3.f});
        const mat4 frame   = GroupTransform::PivotFrame({1.f, 2.f, 3.f}, &primary);
        vec3 position, rotation, scale;
        Math::DecomposeTRS(frame, &position, &rotation, &scale);
        CHECK(Near(position, vec3{1.f, 2.f, 3.f}));
        CHECK(Near(scale, vec3{1.f, 1.f, 1.f}));
        CHECK(Near(rotation.y, 90.f));

        const mat4 world = GroupTransform::PivotFrame({1.f, 2.f, 3.f});
        Math::DecomposeTRS(world, nullptr, &rotation, nullptr);
        CHECK(Near(rotation, vec3{0.f, 0.f, 0.f}));
    }

    TEST_CASE("Move: every entity moves by the pivot's offset") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.SetLocalPosition(a, {1.f, 0.f, 0.f});
        scene.SetLocalPosition(b, {-1.f, 2.f, 0.f});

        const std::vector<EntityID> group  = {a, b};
        const auto                  starts = GroupTransform::Capture(&scene, group);
        const mat4 start = GroupTransform::PivotFrame(GroupTransform::Pivot(&scene, group));
        const mat4 moved = Dragged(start, Math::Translate({0.f, 0.f, 5.f}));

        GroupTransform::Apply(&scene, starts, GroupTransform::Delta(start, moved), true, false, false);
        CHECK(Near(WorldPosition(scene, a), vec3{1.f, 0.f, 5.f}));
        CHECK(Near(WorldPosition(scene, b), vec3{-1.f, 2.f, 5.f}));
    }

    TEST_CASE("Rotate: entities orbit the centre, distances kept, the centre stays") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.SetLocalPosition(a, {3.f, 0.f, 0.f});
        scene.SetLocalPosition(b, {1.f, 0.f, 0.f}); // centre at x = 2

        const std::vector<EntityID> group  = {a, b};
        const auto                  starts = GroupTransform::Capture(&scene, group);
        const mat4 start   = GroupTransform::PivotFrame(GroupTransform::Pivot(&scene, group));
        const mat4 rotated = Dragged(start, Math::TRS({}, {0.f, 90.f, 0.f}, {1.f, 1.f, 1.f}));

        GroupTransform::Apply(&scene, starts, GroupTransform::Delta(start, rotated), true, true, false);

        const vec3 centre = {2.f, 0.f, 0.f};
        const vec3 pa = WorldPosition(scene, a), pb = WorldPosition(scene, b);
        const vec3 da = {pa.x - centre.x, pa.y - centre.y, pa.z - centre.z};
        const vec3 db = {pb.x - centre.x, pb.y - centre.y, pb.z - centre.z};
        CHECK(Near(Length(da), 1.f));
        CHECK(Near(Length(db), 1.f));
        CHECK(Near(da.x, 0.f)); // 90 degrees: off the X axis, onto Z
        CHECK(Near(da.z, -db.z));
        CHECK(Near(GroupTransform::Pivot(&scene, group), centre));

        // Each entity turned with the group
        vec3 p, r, s;
        scene.GetLocalTransform(a, &p, &r, &s);
        CHECK(Near(r.y, 90.f));
    }

    TEST_CASE("Scale: entities move away from the centre and grow") {
        SceneManager   scene;
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.SetLocalPosition(a, {1.f, 0.f, 0.f});
        scene.SetLocalPosition(b, {-1.f, 0.f, 0.f});

        const std::vector<EntityID> group  = {a, b};
        const auto                  starts = GroupTransform::Capture(&scene, group);
        const mat4 start  = GroupTransform::PivotFrame(GroupTransform::Pivot(&scene, group));
        const mat4 scaled = Dragged(start, Math::Scale({2.f, 2.f, 2.f}));

        GroupTransform::Apply(&scene, starts, GroupTransform::Delta(start, scaled), true, false, true);
        CHECK(Near(WorldPosition(scene, a), vec3{2.f, 0.f, 0.f}));
        CHECK(Near(WorldPosition(scene, b), vec3{-2.f, 0.f, 0.f}));
        vec3 p, r, s;
        scene.GetLocalTransform(a, &p, &r, &s);
        CHECK(Near(s, vec3{2.f, 2.f, 2.f}));
    }

    TEST_CASE("Children of a moved parent keep their local transform") {
        SceneManager   scene;
        const EntityID parent = scene.CreateEntity("Parent");
        const EntityID child  = scene.CreateEntity("Child");
        const EntityID other  = scene.CreateEntity("Other");
        scene.SetParent(child, parent);
        scene.SetLocalPosition(child, {0.f, 1.f, 0.f});
        scene.SetLocalPosition(other, {4.f, 0.f, 0.f});

        // The child is selected too, but only the top-most ones are moved
        const std::vector<EntityID> group  = GroupTransform::TopMost(&scene, {parent, child, other});
        const auto                  starts = GroupTransform::Capture(&scene, group);
        const mat4 start = GroupTransform::PivotFrame(GroupTransform::Pivot(&scene, group));
        GroupTransform::Apply(&scene, starts, GroupTransform::Delta(start, Dragged(start, Math::Translate({0.f, 3.f, 0.f}))),
                              true, false, false);

        CHECK(Near(LocalPosition(scene, child), vec3{0.f, 1.f, 0.f}));
        CHECK(Near(WorldPosition(scene, child), vec3{0.f, 4.f, 0.f})); // moved once, with its parent
    }

    TEST_CASE("An entity under an unselected, moved parent is placed by its world position") {
        SceneManager   scene;
        const EntityID parent = scene.CreateEntity("Parent");
        const EntityID child  = scene.CreateEntity("Child");
        const EntityID other  = scene.CreateEntity("Other");
        scene.SetParent(child, parent);
        scene.SetLocalPosition(parent, {10.f, 0.f, 0.f});
        scene.SetLocalScale(parent, {2.f, 2.f, 2.f});
        scene.SetLocalPosition(child, {1.f, 0.f, 0.f}); // world x = 12

        const std::vector<EntityID> group  = {child, other};
        const auto                  starts = GroupTransform::Capture(&scene, group);
        const mat4 start = GroupTransform::PivotFrame(GroupTransform::Pivot(&scene, group));
        GroupTransform::Apply(&scene, starts, GroupTransform::Delta(start, Dragged(start, Math::Translate({0.f, 0.f, 2.f}))),
                              true, false, false);

        CHECK(Near(WorldPosition(scene, child), vec3{12.f, 0.f, 2.f}));
        CHECK(Near(LocalPosition(scene, child), vec3{1.f, 0.f, 1.f})); // through the parent's scale
    }

    TEST_CASE("A group drag is one undo step that restores every entity") {
        RegisteredScene f;
        const EntityID  a = f.scene.CreateEntity("A");
        const EntityID  b = f.scene.CreateEntity("B");
        f.scene.SetLocalPosition(a, {1.f, 0.f, 0.f});
        f.scene.SetLocalPosition(b, {-1.f, 0.f, 0.f});

        const ComponentInfo* transform = f.commands.FindInfo("nox.Transform");
        REQUIRE(transform != nullptr);
        const std::vector<EntityID> group = {a, b};
        std::vector<EditorCommands::ComponentBefore> befores;
        for (const EntityID e : group) befores.push_back({e, f.commands.CaptureComponent(e, *transform)});

        // The drag, frame by frame: always from the captured start
        const auto starts = GroupTransform::Capture(&f.scene, group);
        const mat4 start  = GroupTransform::PivotFrame(GroupTransform::Pivot(&f.scene, group));
        for (int frame = 1; frame <= 10; ++frame) {
            const mat4 now = Dragged(start, Math::Translate({0.f, static_cast<float>(frame), 0.f}));
            GroupTransform::Apply(&f.scene, starts, GroupTransform::Delta(start, now), true, false, false);
        }
        CHECK(Near(WorldPosition(f.scene, a), vec3{1.f, 10.f, 0.f}));

        CHECK(f.commands.RecordComponentEdits(befores, *transform, "Move 2 entities"));
        CHECK(f.stack.UndoCount() == 1);
        CHECK(f.stack.UndoLabel() == "Move 2 entities");

        f.commands.Undo();
        CHECK(Near(WorldPosition(f.scene, a), vec3{1.f, 0.f, 0.f}));
        CHECK(Near(WorldPosition(f.scene, b), vec3{-1.f, 0.f, 0.f}));
        f.commands.Redo();
        CHECK(Near(WorldPosition(f.scene, b), vec3{-1.f, 10.f, 0.f}));

        // Nothing changed: nothing recorded
        befores.clear();
        for (const EntityID e : group) befores.push_back({e, f.commands.CaptureComponent(e, *transform)});
        CHECK_FALSE(f.commands.RecordComponentEdits(befores, *transform, "Move 2 entities"));
        CHECK(f.stack.UndoCount() == 1);
    }
}