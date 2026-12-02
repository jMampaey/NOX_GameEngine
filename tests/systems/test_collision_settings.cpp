#include <doctest/doctest.h>
#include "play_session.hpp"
#include "project_settings.hpp"
#include "scene_manager.hpp"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

// ── Collision settings (Physics triggers and a first attack, step 2) ────────
// settings.Project.Collision, its conversion to a CollisionMatrix, and
// PlaySession handing the matrix to the physics world.

namespace {

struct MatrixPhysics : IPhysics {
    std::vector<CollisionMatrix> matrixCalls;

    bool     Init(const vec3&) override { return true; }
    void     Shutdown() override {}
    void     Step(float) override {}
    BodyID   CreateBody(const BodyDesc&) override { return INVALID_BODY; }
    void     DestroyBody(BodyID) override {}
    void     SetVelocity(BodyID, const vec3&) override {}
    void     GetTransform(BodyID, vec3*, vec3*) override {}
    void     SetTransform(BodyID, const vec3&, const vec3&) override {}
    void     SetGravity(const vec3&) override {}
    uint32_t GetDebugBodies(DebugBodyInfo*, uint32_t) override { return 0; }
    bool     RayCast(const vec3&, const vec3&, float, LayerMask, RayHit*) override { return false; }
    bool     SphereCast(const vec3&, const vec3&, float, float, LayerMask, RayHit*) override { return false; }
    CharacterID CreateCharacter(const CharacterDesc&) override { return INVALID_CHARACTER; }
    void     DestroyCharacter(CharacterID) override {}
    void     MoveCharacter(CharacterID, const vec3&, float) override {}
    void     GetCharacterState(CharacterID, CharacterState*) override {}
    void     SetCharacterPosition(CharacterID, const vec3&) override {}
    void     SetCollisionMatrix(const CollisionMatrix& matrix) override { matrixCalls.push_back(matrix); }
};

constexpr CollisionLayer kLayers[] = {CollisionLayer::World, CollisionLayer::Dynamic, CollisionLayer::Character,
                                      CollisionLayer::Enemy, CollisionLayer::Trigger};

} // namespace

TEST_SUITE("ProjectSettings - collision") {
    TEST_CASE("Registered in the Project scope, under Project/Physics") {
        SettingsRegistry settings;
        settings.RegisterAll();
        const SettingsEntry* entry = settings.Find("settings.Project.Collision");
        REQUIRE(entry != nullptr);
        CHECK(entry->scope == SettingsScope::Project);
        CHECK(std::string(entry->category) == "Project/Physics");
    }

    TEST_CASE("The defaults are the engine's default matrix") {
        const ProjectCollisionSettings defaults;
        CHECK(ProjectSettings::CollisionMatrixFrom(defaults) == CollisionMatrix::Default());
    }

    TEST_CASE("Every pair has one bool, found in either order - Auto has none") {
        ProjectCollisionSettings collision;
        std::vector<const bool*> seen;
        for (const CollisionLayer a : kLayers)
            for (const CollisionLayer b : kLayers) {
                bool* ab = ProjectSettings::CollisionPair(collision, a, b);
                REQUIRE(ab != nullptr);
                CHECK(ab == ProjectSettings::CollisionPair(collision, b, a));
                if (std::find(seen.begin(), seen.end(), ab) == seen.end()) seen.push_back(ab);
            }
        CHECK(seen.size() == 15); // 5 x 5, each pair once
        CHECK(ProjectSettings::CollisionPair(collision, CollisionLayer::Auto, CollisionLayer::World) == nullptr);
    }

    TEST_CASE("A cleared pair is cleared both ways in the matrix") {
        ProjectCollisionSettings collision;
        collision.characterEnemy = false;
        const CollisionMatrix m = ProjectSettings::CollisionMatrixFrom(collision);
        CHECK(m.IsSymmetric());
        CHECK_FALSE(m.Collides(CollisionLayer::Character, CollisionLayer::Enemy));
        CHECK_FALSE(m.Collides(CollisionLayer::Enemy, CollisionLayer::Character));
        CHECK(m.Collides(CollisionLayer::Character, CollisionLayer::Dynamic));
    }

    TEST_CASE("Round trip through the project file") {
        SettingsRegistry settings;
        settings.RegisterAll();
        settings.Get<ProjectCollisionSettings>().dynamicEnemy = false;
        settings.Get<ProjectCollisionSettings>().worldWorld   = true;
        const std::string text = SettingsFile::SaveToString(settings, SettingsScope::Project);
        CHECK(text.find("settings.Project.Collision") != std::string::npos);
        CHECK(text.find(R"("dynamicEnemy": false)") != std::string::npos);

        SettingsRegistry loaded;
        loaded.RegisterAll();
        CHECK(SettingsFile::LoadFromString(text.data(), text.size(), loaded, SettingsScope::Project).warnings == 0);
        CHECK_FALSE(loaded.Get<ProjectCollisionSettings>().dynamicEnemy);
        CHECK(loaded.Get<ProjectCollisionSettings>().worldWorld);
    }

    TEST_CASE("A project file without the section loads the defaults") {
        SettingsRegistry settings;
        settings.RegisterAll();
        const char* text = R"({ "format": "noxsettings", "version": 1, "scope": "project", "settings": {} })";
        SettingsFile::LoadFromString(text, std::strlen(text), settings, SettingsScope::Project);
        CHECK(ProjectSettings::CollisionMatrixFrom(settings.Get<ProjectCollisionSettings>()) ==
              CollisionMatrix::Default());
    }
}

TEST_SUITE("PlaySession - collision matrix") {
    TEST_CASE("Nothing is sent before a matrix is set") {
        MatrixPhysics physics;
        SceneManager  scene;
        PlaySession   session;
        session.Begin(&scene, &physics);
        CHECK(physics.matrixCalls.empty());
    }

    TEST_CASE("Applied on Begin, again only when it changes while active, never while stopped") {
        MatrixPhysics physics;
        SceneManager  scene;
        PlaySession   session;

        CollisionMatrix m = CollisionMatrix::Default();
        session.SetCollisionMatrix(m);
        CHECK(physics.matrixCalls.empty()); // not active yet

        session.Begin(&scene, &physics);
        REQUIRE(physics.matrixCalls.size() == 1);
        CHECK(physics.matrixCalls.back() == m);

        session.SetCollisionMatrix(m); // unchanged (the editor sets it every frame)
        CHECK(physics.matrixCalls.size() == 1);

        m.Set(CollisionLayer::Dynamic, CollisionLayer::Enemy, false);
        session.SetCollisionMatrix(m);
        REQUIRE(physics.matrixCalls.size() == 2);
        CHECK(physics.matrixCalls.back() == m);

        session.End();
        m.Set(CollisionLayer::Dynamic, CollisionLayer::Enemy, true);
        session.SetCollisionMatrix(m);
        CHECK(physics.matrixCalls.size() == 2);
    }
}