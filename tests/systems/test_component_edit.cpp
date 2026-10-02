#include <doctest/doctest.h>
#include "component_edit.hpp"
#include "scene_manager.hpp"

#include <cstring>

// ── ComponentEdit (Phase 17, Step 4b) ──────────────────────────────────────
// The Inspector's editing logic without ImGui. Test components define
// NoxComponentName / NoxDescribeFields by hand instead of NOX_COMPONENT, to
// stay out of engine.tests' component list (test_reflection.cpp counts it).

namespace component_edit_test {

    struct Health {
        float current = 100.f;
        float max     = 100.f;
    };
    constexpr const char* NoxComponentName(const Health*) { return "test.EditHealth"; }
    inline void NoxDescribeFields(const Health*, ComponentFieldList<Health>& f) {
        f.Add("current", &Health::current);
        f.Add("max", &Health::max);
    }
    NOX_META(Health) {
        r.Validate([](const Health& h, ValidationError& e) {
            if (h.current > h.max) {
                e.Set("current must not exceed max");
                return false;
            }
            return true;
        });
    }

    struct Armor {
        int32_t value = 3;
    };
    constexpr const char* NoxComponentName(const Armor*) { return "test.EditArmor"; }
    inline void NoxDescribeFields(const Armor*, ComponentFieldList<Armor>& f) { f.Add("value", &Armor::value); }

    template <typename T>
    const ComponentInfo* RegisterType(ComponentRegistry& registry) {
        ValidationError error;
        const ComponentInfo* info = BuildComponentInfo<T>(error);
        REQUIRE(info != nullptr);
        REQUIRE(registry.Register(info, ComponentOwner::Game) == RegisterResult::Ok);
        return info;
    }

    struct World {
        SceneManager         scene;
        ComponentRegistry    registry;
        const ComponentInfo* health = nullptr;
        const ComponentInfo* armor  = nullptr;

        World() {
            scene.Init();
            health = RegisterType<Health>(registry);
            armor  = RegisterType<Armor>(registry);
            scene.SetComponentRegistry(&registry);
        }
    };

} // namespace component_edit_test

using namespace component_edit_test;

TEST_SUITE("ComponentEdit") {
    TEST_CASE("Addable lists the registered components the entity doesn't have, in registry order") {
        World world;
        const EntityID e = world.scene.CreateEntity("E");

        std::vector<const ComponentInfo*> addable = ComponentEdit::Addable(world.scene, e);
        REQUIRE(addable.size() == 2);
        CHECK(addable[0] == world.health);
        CHECK(addable[1] == world.armor);

        world.scene.Add<Health>(e);
        addable = ComponentEdit::Addable(world.scene, e);
        REQUIRE(addable.size() == 1);
        CHECK(addable[0] == world.armor);

        world.scene.Add<Armor>(e);
        CHECK(ComponentEdit::Addable(world.scene, e).empty());
    }

    TEST_CASE("Without the editor's registry, Addable offers the scene's own engine components") {
        // SceneManager always has the engine components (Phase 17, Step 5c)
        SceneManager scene;
        scene.Init();
        const std::vector<const ComponentInfo*> addable = ComponentEdit::Addable(scene, scene.CreateEntity("E"));
        CHECK_FALSE(addable.empty());
        for (const ComponentInfo* info : addable) {
            CHECK(std::strncmp(info->name, "nox.", 4) == 0);
            CHECK(std::strcmp(info->name, "nox.Transform") != 0); // the entity already has one
        }
    }

    TEST_CASE("Commit writes a valid edit into the scene") {
        World world;
        const EntityID e = world.scene.CreateEntity("E");
        world.scene.Add<Health>(e);

        Health edited = *world.scene.Get<Health>(e);
        edited.current = 40.f;
        ValidationError error;
        CHECK(ComponentEdit::Commit(world.scene, e, *world.health, &edited, error));
        CHECK_FALSE(error.HasError());
        CHECK(world.scene.Get<Health>(e)->current == 40.f);
    }

    TEST_CASE("Commit rejects an edit that breaks Validate and leaves the scene unchanged") {
        World world;
        const EntityID e = world.scene.CreateEntity("E");
        world.scene.Add<Health>(e)->current = 50.f;

        Health edited = *world.scene.Get<Health>(e);
        edited.current = 150.f; // > max
        ValidationError error;
        CHECK_FALSE(ComponentEdit::Commit(world.scene, e, *world.health, &edited, error));
        CHECK(std::strcmp(error.message, "current must not exceed max") == 0);
        CHECK(world.scene.Get<Health>(e)->current == 50.f);
    }

    TEST_CASE("Commit fails when the entity no longer has the component") {
        World world;
        const EntityID e = world.scene.CreateEntity("E");
        world.scene.Add<Armor>(e);
        const Armor edited{9};
        world.scene.Remove<Armor>(e);

        ValidationError error;
        CHECK_FALSE(ComponentEdit::Commit(world.scene, e, *world.armor, &edited, error));
        CHECK(error.HasError());
        CHECK_FALSE(world.scene.Has<Armor>(e));
    }

    TEST_CASE("Commit resets the error it is given") {
        World world;
        const EntityID e = world.scene.CreateEntity("E");
        world.scene.Add<Health>(e);

        ValidationError error;
        Health bad;
        bad.current = 200.f;
        CHECK_FALSE(ComponentEdit::Commit(world.scene, e, *world.health, &bad, error));
        CHECK(error.HasError());

        Health good;
        good.current = 10.f;
        CHECK(ComponentEdit::Commit(world.scene, e, *world.health, &good, error));
        CHECK_FALSE(error.HasError()); // Commit resets the error it is given
        CHECK(world.scene.Get<Health>(e)->current == 10.f);
    }
}