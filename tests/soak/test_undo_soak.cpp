#include <doctest/doctest.h>
#include "editor_commands.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

// ── Undo / redo soak (Phase 20, Step 7) ────────────────────────────────────
//
// Thousands of random editor edits of every scene kind — create, create
// child, duplicate, delete subtree, rename, transform edits (Inspector path),
// gizmo drags (merged, already-applied), camera add / remove / edit (also
// values Validate rejects), mesh and material drops — mixed with random
// undos, redos (and new edits after an undo, which drop the redo branch) and
// Play → Stop cycles (stack frozen, edits applied and thrown away).
//
// The scene's serialized text after every step is remembered. Every undo
// and redo must land on exactly the remembered text for that position, and
// at the end: undo everything → the starting text, byte for byte; redo
// everything → the final text.
//
// Material asset edits are covered by test_material_editor.cpp (they need
// the watcher and a scratch asset tree). Fixed seeds: a failure reproduces.

namespace {

struct UndoSoak {
    SceneManager   scene;
    UndoStack      stack{1000000, size_t(1) << 40}; // no trimming: everything must undo
    EditorCommands commands;
    std::mt19937   rng;

    // texts[i]: the scene after i steps; position: steps applied right now
    std::vector<std::string> texts;
    size_t                   position = 0;

    // Counters for the report
    uint32_t steps = 0, undos = 0, redos = 0, branchDrops = 0, plays = 0, rejected = 0, noOps = 0;

    explicit UndoSoak(const uint32_t seed) : rng(seed) {
        commands.SetScene(&scene);
        commands.SetUndoStack(&stack);

        // A small starting scene that is not part of the history
        const EntityID floor = scene.CreateEntity("Floor");
        scene.SetMesh(floor, AssetID::Generate());
        const EntityID group = scene.CreateEntity("Group");
        scene.SetSiblingOrder(group, 1);
        const EntityID child = scene.CreateEntity("Child");
        scene.SetParent(child, group);
        texts.push_back(Text());
    }

    std::string Text() {
        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &scene).ok);
        return text;
    }

    uint32_t Random(const uint32_t n) { return std::uniform_int_distribution<uint32_t>(0, n - 1)(rng); }
    float RandomFloat(const float lo, const float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); }

    std::vector<EntityID> All() {
        std::vector<EntityID> all(scene.GetAllEntities(nullptr, 0));
        if (!all.empty()) all.resize(scene.GetAllEntities(all.data(), static_cast<uint32_t>(all.size())));
        return all;
    }

    EntityID AnyEntity() {
        const std::vector<EntityID> all = All();
        return all.empty() ? INVALID_ENTITY : all[Random(static_cast<uint32_t>(all.size()))];
    }

    const ComponentInfo& Info(const char* name) {
        const ComponentInfo* info = commands.FindInfo(name);
        REQUIRE(info != nullptr);
        return *info;
    }

    // ── One random edit ────────────────────────────────────────────────────

    void RandomEdit() {
        const size_t   before = stack.UndoCount();
        const EntityID target = AnyEntity();
        const bool     big    = scene.GetAllEntities(nullptr, 0) > 150; // keep the scene (and each save) small

        switch (Random(11)) {
            case 0: // create a root
                if (!big) commands.CreateEntity("Root");
                break;
            case 1: // create a child
                if (!big && target != INVALID_ENTITY) commands.CreateEntity("Child", target);
                break;
            case 2: // duplicate
                if (!big && target != INVALID_ENTITY) commands.Duplicate(target);
                break;
            case 3: // delete a subtree (keep at least a few entities around)
                if (target != INVALID_ENTITY && scene.GetAllEntities(nullptr, 0) > 3) commands.DeleteSubtree(target);
                break;
            case 4: { // rename — sometimes to the same name (records nothing)
                if (target == INVALID_ENTITY) break;
                char name[32];
                snprintf(name, sizeof(name), "E%u", Random(50));
                commands.RenameEntity(target, name);
                break;
            }
            case 5: { // Inspector: edit a transform field
                if (target == INVALID_ENTITY) break;
                const ComponentInfo& info = Info("nox.Transform");
                std::vector<unsigned char> value = commands.CaptureComponent(target, info);
                REQUIRE(!value.empty());
                const char* fields[] = {"position", "rotation", "scale"};
                const vec3  v        = {RandomFloat(-10.f, 10.f), RandomFloat(-10.f, 10.f), RandomFloat(0.1f, 3.f)};
                std::memcpy(FieldPtr(*FindField(info, fields[Random(3)]), value.data()), &v, sizeof(vec3));
                ValidationError error;
                commands.SetComponent(target, info, value.data(), error);
                break;
            }
            case 6: { // gizmo drag: several frames, applied directly, one merged step
                if (target == INVALID_ENTITY) break;
                const ComponentInfo& info = Info("nox.Transform");
                commands.BeginMerge(1ull << 40);
                const uint32_t frames = 1 + Random(8);
                for (uint32_t f = 0; f < frames; ++f) {
                    const std::vector<unsigned char> beforeFrame = commands.CaptureComponent(target, info);
                    scene.SetLocalPosition(target, {RandomFloat(-5.f, 5.f), RandomFloat(0.f, 5.f), RandomFloat(-5.f, 5.f)});
                    commands.RecordComponentEdit(target, info, beforeFrame, "Move");
                }
                commands.EndMerge();
                break;
            }
            case 7: { // camera: add, remove, or edit (sometimes invalid)
                if (target == INVALID_ENTITY) break;
                const ComponentInfo& camera = Info("nox.Camera");
                if (!scene.HasComponent(target, camera.id)) {
                    commands.AddComponent(target, camera);
                } else if (Random(3) == 0) {
                    commands.RemoveComponent(target, camera.id);
                } else {
                    CameraDesc desc;
                    REQUIRE(scene.GetCamera(target, &desc));
                    desc.fovYDegrees = RandomFloat(30.f, 100.f);
                    desc.farPlane    = Random(5) == 0 ? desc.nearPlane : RandomFloat(10.f, 1000.f); // 1 in 5: invalid
                    ValidationError error;
                    if (!commands.SetComponent(target, camera, &desc, error)) ++rejected;
                }
                break;
            }
            case 8: // mesh drop onto an entity
                if (target != INVALID_ENTITY) commands.SetMesh(target, AssetID::Generate());
                break;
            case 9: // material drop onto an entity
                if (target != INVALID_ENTITY) commands.AssignMaterial(target, AssetID::Generate());
                break;
            case 10: { // Scene view mesh drop: several entities created outside, recorded as one step
                if (big) break;
                std::vector<EntityID> created;
                const uint32_t count = 1 + Random(3);
                for (uint32_t i = 0; i < count; ++i) {
                    const EntityID e = scene.CreateEntity("Dropped");
                    scene.SetSiblingOrder(e, scene.GetRootEntities(nullptr, scene.GetAllEntities(nullptr, 0)) - 1);
                    scene.SetLocalPosition(e, {RandomFloat(-5.f, 5.f), 0.f, RandomFloat(-5.f, 5.f)});
                    scene.SetMesh(e, AssetID::Generate());
                    created.push_back(e);
                }
                REQUIRE(commands.RecordCreated(created, "Drop meshes"));
                break;
            }
        }

        if (stack.UndoCount() == before + 1) {
            // A new step: the redo branch (if any) is gone, the text after it is remembered
            if (texts.size() > position + 1) ++branchDrops;
            texts.resize(position + 1);
            texts.push_back(Text());
            ++position;
            ++steps;
        } else {
            REQUIRE(stack.UndoCount() == before); // never more than one step per edit
            ++noOps;
            CHECK(Text() == texts[position]); // and nothing changed
        }
    }

    // ── Undo / redo / Play ─────────────────────────────────────────────────

    void Undo() {
        REQUIRE(commands.Undo().status == UndoStack::Status::Done);
        --position;
        REQUIRE(Text() == texts[position]);
        ++undos;
    }

    void Redo() {
        REQUIRE(commands.Redo().status == UndoStack::Status::Done);
        ++position;
        REQUIRE(Text() == texts[position]);
        ++redos;
    }

    // Play: snapshot, frozen stack, edits that are applied but not recorded;
    // Stop: the snapshot comes back (same UUIDs) and the history still works
    void PlayStop() {
        const std::string snapshot = Text();
        stack.SetFrozen(true);
        for (int i = 0; i < 5; ++i) {
            const EntityID e = AnyEntity();
            if (e == INVALID_ENTITY) continue;
            commands.RenameEntity(e, "Playing");
            commands.SetMesh(e, AssetID::Generate());
        }
        CHECK(commands.Undo().status == UndoStack::Status::Nothing);
        REQUIRE(SceneSerializer::LoadFromString(snapshot.data(), snapshot.size(), &scene).ok);
        stack.SetFrozen(false);
        REQUIRE(Text() == texts[position]);
        ++plays;
    }

    void Run(const uint32_t operations) {
        for (uint32_t i = 0; i < operations; ++i) {
            const uint32_t roll = Random(100);
            if (roll < 12 && stack.CanUndo()) Undo();
            else if (roll < 18 && stack.CanRedo()) Redo();
            else if (roll < 19) PlayStop();
            else RandomEdit();
        }
    }
};

} // namespace

TEST_SUITE("Soak - undo / redo") {

    TEST_CASE("Random edits, undos, redos and Play cycles: every step exact, undo all = start, redo all = end") {
        for (const uint32_t seed : {20u, 2026u, 77777u}) {
            CAPTURE(seed);
            const auto started = std::chrono::steady_clock::now();

            UndoSoak soak(seed);
            soak.Run(4000);

            // Everything back, every intermediate state exact, ending at the start
            const std::string end    = soak.Text();
            const size_t      atEnd  = soak.position;
            while (soak.stack.CanUndo()) soak.Undo();
            REQUIRE(soak.position == 0);
            CHECK(soak.Text() == soak.texts.front());

            // Everything forward again — past where the run stopped, to the
            // end of the remembered branch
            while (soak.stack.CanRedo()) soak.Redo();
            CHECK(soak.position == soak.texts.size() - 1);
            CHECK(soak.Text() == soak.texts.back());
            if (atEnd == soak.texts.size() - 1) CHECK(soak.Text() == end);

            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - started).count();
            MESSAGE("seed " << seed << ": " << soak.steps << " steps, " << soak.undos << " undos, " << soak.redos
                            << " redos, " << soak.branchDrops << " redo branches dropped, " << soak.plays
                            << " Play cycles, " << soak.rejected << " rejected values, " << soak.noOps
                            << " edits that recorded nothing, " << soak.scene.GetAllEntities(nullptr, 0)
                            << " entities at the end, " << ms << " ms");
            CHECK(soak.steps > 2000);
        }
    }
}