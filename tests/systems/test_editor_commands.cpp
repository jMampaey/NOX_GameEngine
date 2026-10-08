#include <doctest/doctest.h>
#include "editor_commands.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"

#include <cstring>
#include <string>
#include <vector>

// ── EditorCommands tests (Phase 20, Step 3) ────────────────────────────────
// Component commands on a real SceneManager with its engine components
// (nox.Transform, nox.Camera, …). Every test also checks the scene really is
// back where it was by comparing the serialized text.

namespace {

struct Fixture {
    SceneManager   scene;
    UndoStack      stack;
    EditorCommands commands;
    int            changes = 0;

    Fixture() {
        commands.SetScene(&scene);
        commands.SetUndoStack(&stack);
        commands.onChanged = [this] { ++changes; };
    }

    [[nodiscard]] const ComponentInfo& Info(const char* name) const {
        const ComponentInfo* info = commands.FindInfo(name);
        REQUIRE(info != nullptr);
        return *info;
    }

    std::string Text() {
        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &scene).ok);
        return text;
    }

    vec3 Position(const EntityID e) {
        vec3 p, r, s;
        scene.GetLocalTransform(e, &p, &r, &s);
        return p;
    }

    // A copy of the transform with a new position, edited through the Inspector path
    bool MoveTo(const EntityID e, const vec3& position) {
        const ComponentInfo& info = Info("nox.Transform");
        std::vector<unsigned char> value = commands.CaptureComponent(e, info);
        REQUIRE(!value.empty());
        std::memcpy(FieldPtr(*FindField(info, "position"), value.data()), &position, sizeof(vec3));
        ValidationError error;
        return commands.SetComponent(e, info, value.data(), error);
    }
};

bool Same(const vec3& a, const vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

} // namespace

TEST_SUITE("EditorCommands - component edits") {

    TEST_CASE("An edit is one step: undo restores, redo reapplies, onChanged follows every change") {
        Fixture f;
        const EntityID box = f.scene.CreateEntity("Box");
        const std::string start = f.Text();

        CHECK(f.MoveTo(box, {1.f, 2.f, 3.f}));
        CHECK(Same(f.Position(box), {1.f, 2.f, 3.f}));
        CHECK(f.stack.UndoLabel() == "Edit Transform on \"Box\"");
        CHECK(f.changes == 1);

        CHECK(f.commands.Undo().status == UndoStack::Status::Done);
        CHECK(f.Text() == start);
        CHECK(f.commands.Redo().status == UndoStack::Status::Done);
        CHECK(Same(f.Position(box), {1.f, 2.f, 3.f}));
        CHECK(f.changes == 3);
    }

    TEST_CASE("A value Validate rejects is not applied and not recorded") {
        Fixture f;
        const EntityID cam = f.scene.CreateEntity("Cam");
        CameraDesc desc;
        f.scene.SetCamera(cam, &desc);
        const std::string start = f.Text();

        const ComponentInfo& info = f.Info("nox.Camera");
        CameraDesc broken = desc;
        broken.farPlane   = broken.nearPlane; // far must be greater than near
        ValidationError error;
        CHECK_FALSE(f.commands.SetComponent(cam, info, &broken, error));
        CHECK(std::string(error.message).find("far") != std::string::npos);
        CHECK(f.stack.UndoCount() == 0);
        CHECK(f.changes == 0);
        CHECK(f.Text() == start);
    }

    TEST_CASE("An edit that changes nothing records nothing") {
        Fixture f;
        const EntityID box = f.scene.CreateEntity("Box");
        CHECK(f.MoveTo(box, {0.f, 0.f, 0.f}));
        CHECK(f.stack.UndoCount() == 0);
    }

    TEST_CASE("A merged drag is one step back to the value before the drag") {
        Fixture f;
        const EntityID box = f.scene.CreateEntity("Box");
        f.MoveTo(box, {5.f, 0.f, 0.f}); // a separate earlier step

        f.commands.BeginMerge(123);
        for (int i = 1; i <= 30; ++i) f.MoveTo(box, {5.f + static_cast<float>(i), 0.f, 0.f});
        f.commands.EndMerge();

        CHECK(f.stack.UndoCount() == 2);
        f.commands.Undo();
        CHECK(Same(f.Position(box), {5.f, 0.f, 0.f}));
        f.commands.Redo();
        CHECK(Same(f.Position(box), {35.f, 0.f, 0.f}));
    }

    TEST_CASE("A merge never folds edits of another entity or component together") {
        Fixture f;
        const EntityID a = f.scene.CreateEntity("A");
        const EntityID b = f.scene.CreateEntity("B");
        f.commands.BeginMerge(1);
        f.MoveTo(a, {1.f, 0.f, 0.f});
        f.MoveTo(b, {2.f, 0.f, 0.f});
        f.commands.EndMerge();
        CHECK(f.stack.UndoCount() == 2);
    }

    TEST_CASE("RecordComponentEdit: a change already applied (the gizmo) becomes a step") {
        Fixture f;
        const EntityID box = f.scene.CreateEntity("Box");
        const ComponentInfo& info = f.Info("nox.Transform");
        const std::string start = f.Text();

        // A gizmo drag over three frames
        f.commands.BeginMerge(1ull << 40);
        for (int frame = 1; frame <= 3; ++frame) {
            const std::vector<unsigned char> before = f.commands.CaptureComponent(box, info);
            f.scene.SetLocalPosition(box, {static_cast<float>(frame), 0.f, 0.f});
            CHECK(f.commands.RecordComponentEdit(box, info, before, "Move"));
        }
        f.commands.EndMerge();

        CHECK(f.stack.UndoCount() == 1);
        CHECK(f.stack.UndoLabel() == "Move \"Box\"");
        f.commands.Undo();
        CHECK(f.Text() == start);

        // Nothing changed: nothing recorded
        const std::vector<unsigned char> same = f.commands.CaptureComponent(box, info);
        CHECK_FALSE(f.commands.RecordComponentEdit(box, info, same, "Move"));
    }

    TEST_CASE("RecordComponentEdit: an invalid new value is reverted to the old one") {
        Fixture f;
        const EntityID cam = f.scene.CreateEntity("Cam");
        CameraDesc desc;
        f.scene.SetCamera(cam, &desc);
        const ComponentInfo& info   = f.Info("nox.Camera");
        const std::vector<unsigned char> before = f.commands.CaptureComponent(cam, info);

        CameraDesc broken = desc;
        broken.farPlane   = 0.f;
        f.scene.SetCamera(cam, &broken);
        CHECK_FALSE(f.commands.RecordComponentEdit(cam, info, before));
        CHECK(f.commands.CaptureComponent(cam, info) == before);
        CHECK(f.stack.UndoCount() == 0);
    }
}

TEST_SUITE("EditorCommands - add and remove") {

    TEST_CASE("Add -> undo removes it -> redo puts back the value it had, including changes made after the add") {
        Fixture f;
        const EntityID e = f.scene.CreateEntity("E");
        const ComponentInfo& info = f.Info("nox.Camera");
        const std::string start = f.Text();

        CHECK(f.commands.AddComponent(e, info));
        CHECK(f.stack.UndoLabel() == "Add Camera to \"E\"");
        CHECK_FALSE(f.commands.AddComponent(e, info)); // already there

        // What an onAdded hook does: change the fresh component outside the command
        CameraDesc desc;
        REQUIRE(f.scene.GetCamera(e, &desc));
        desc.primary = false;
        f.scene.SetCamera(e, &desc);
        const std::string added = f.Text();

        f.commands.Undo();
        CHECK_FALSE(f.scene.HasComponent(e, info.id));
        CHECK(f.Text() == start);
        f.commands.Redo();
        CHECK(f.Text() == added);
    }

    TEST_CASE("Remove -> undo restores the exact value") {
        Fixture f;
        const EntityID e = f.scene.CreateEntity("E");
        CameraDesc desc;
        desc.fovYDegrees = 72.5f;
        desc.primary     = false;
        f.scene.SetCamera(e, &desc);
        const std::string start = f.Text();

        CHECK(f.commands.RemoveComponent(e, f.Info("nox.Camera").id));
        CHECK_FALSE(f.scene.GetCamera(e, nullptr));
        CHECK(f.stack.UndoLabel() == "Remove Camera from \"E\"");
        f.commands.Undo();
        CHECK(f.Text() == start);
        f.commands.Redo();
        CHECK_FALSE(f.scene.GetCamera(e, nullptr));

        CHECK_FALSE(f.commands.RemoveComponent(e, f.Info("nox.Camera").id)); // not there any more
    }

    TEST_CASE("Removing an unresolved component is undoable") {
        Fixture f;
        const EntityID e = f.scene.CreateEntity("E");
        f.scene.SetUnresolvedComponent(e, "game.Gone", R"({"x":1})");

        CHECK(f.commands.RemoveUnresolvedComponent(e, "game.Gone"));
        CHECK(f.scene.GetUnresolvedComponentCount(e) == 0);
        f.commands.Undo();
        REQUIRE(f.scene.GetUnresolvedComponentCount(e) == 1);
        const char* name = nullptr;
        const char* json = nullptr;
        REQUIRE(f.scene.GetUnresolvedComponent(e, 0, &name, &json));
        CHECK(std::string(name) == "game.Gone");
        CHECK(std::string(json) == R"({"x":1})");

        CHECK_FALSE(f.commands.RemoveUnresolvedComponent(e, "game.Unknown"));
    }
}

TEST_SUITE("EditorCommands - entity identity") {

    TEST_CASE("A command still works after its entity was deleted and restored with the same UUID") {
        Fixture f;
        const EntityID box = f.scene.CreateEntity("Box");
        f.MoveTo(box, {4.f, 0.f, 0.f});

        // What Step 4's delete + undo will do
        std::string subtree;
        REQUIRE(SceneSerializer::SaveSubtreeToString(subtree, box, &f.scene).ok);
        f.scene.DestroyEntity(box);
        REQUIRE(SceneSerializer::LoadAdditiveFromString(subtree.data(), subtree.size(), &f.scene, INVALID_ENTITY,
                                                        nullptr, SceneSerializer::UUIDMode::Keep)
                    .ok);
        const EntityID restored = f.scene.FindEntityByName("Box");
        REQUIRE(restored != INVALID_ENTITY);

        CHECK(f.commands.Undo().status == UndoStack::Status::Done);
        CHECK(Same(f.Position(restored), {0.f, 0.f, 0.f}));
    }

    TEST_CASE("A command whose entity no longer exists fails cleanly and is dropped") {
        Fixture f;
        const EntityID box = f.scene.CreateEntity("Box");
        f.MoveTo(box, {4.f, 0.f, 0.f});
        f.scene.DestroyEntity(box);
        f.changes = 0;

        const UndoStack::Result result = f.commands.Undo();
        CHECK(result.status == UndoStack::Status::Failed);
        CHECK(result.label == "Edit Transform on \"Box\"");
        CHECK(f.stack.UndoCount() == 0);
        CHECK(f.stack.RedoCount() == 0);
    }

    TEST_CASE("Many mixed edits undo back to the exact starting text and redo to the exact end") {
        Fixture f;
        const EntityID a = f.scene.CreateEntity("A");
        const EntityID b = f.scene.CreateEntity("B");
        f.scene.SetParent(b, a);
        const std::string start = f.Text();

        const ComponentInfo& camera = f.Info("nox.Camera");
        f.MoveTo(a, {1.f, 0.f, 0.f});
        f.commands.AddComponent(b, camera);
        f.MoveTo(b, {0.f, 2.f, 0.f});
        f.commands.RemoveComponent(b, camera.id);
        f.commands.AddComponent(a, camera);
        f.MoveTo(a, {0.f, 0.f, 3.f});
        const std::string end = f.Text();
        const size_t steps = f.stack.UndoCount();
        CHECK(steps == 6);

        for (size_t i = 0; i < steps; ++i) CHECK(f.commands.Undo().status == UndoStack::Status::Done);
        CHECK(f.Text() == start);
        for (size_t i = 0; i < steps; ++i) CHECK(f.commands.Redo().status == UndoStack::Status::Done);
        CHECK(f.Text() == end);
    }
}