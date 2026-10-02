#include <doctest/doctest.h>
#include "scene_serializer.hpp"
#include "scene_manager.hpp"
#include "material_registry.hpp"
#include "component_registry.hpp"

#include <cstring>
#include <string>

// ── Generic components in .noxscene (Phase 17, Step 4a) ────────────────────
// Real SceneManager + MaterialRegistry + ComponentRegistry. The test
// components define NoxComponentName / NoxDescribeFields by hand instead of
// using NOX_COMPONENT, which keeps them out of engine.tests' component list
// (test_reflection.cpp counts it). NOX_META is fine: it only adds metadata.

namespace serializer_components_test {

    enum class Mood : uint16_t { Calm, Angry, Sleepy };
    NOX_REFLECT_ENUM(Mood, "Calm", "Angry", "Sleepy")

    struct Stats {
        bool     alive     = true;
        int32_t  level     = 1;
        uint32_t coins     = 0;
        uint32_t colour    = 0xFFFFFFFF;
        float    speed     = 1.5f;
        vec3     offset    = vec3(0.f, 0.f, 0.f);
        vec4     weights   = vec4(1.f, 1.f, 1.f, 1.f);
        AssetID  icon;
        Mood     mood      = Mood::Calm;
        char     title[16] = "none";
        float    radius    = 0.5f; // only saved when mood != Calm
    };
    constexpr const char* NoxComponentName(const Stats*) { return "test.Stats"; }
    inline void NoxDescribeFields(const Stats*, ComponentFieldList<Stats>& f) {
        f.Add("alive", &Stats::alive);
        f.Add("level", &Stats::level);
        f.Add("coins", &Stats::coins);
        f.Add("colour", &Stats::colour);
        f.Add("speed", &Stats::speed);
        f.Add("offset", &Stats::offset);
        f.Add("weights", &Stats::weights);
        f.Add("icon", &Stats::icon);
        f.Add("mood", &Stats::mood);
        f.Add("title", &Stats::title);
        f.Add("radius", &Stats::radius);
    }
    NOX_META(Stats) {
        r.Meta(&Stats::level).Range(1.f, 99.f);
        r.Meta(&Stats::colour).Color();
        r.Meta(&Stats::radius).VisibleIf([](const Stats& s) { return s.mood != Mood::Calm; });
        r.Validate([](const Stats& s, ValidationError& e) {
            if (s.speed < 0.f) {
                e.Set("speed must not be negative");
                return false;
            }
            return true;
        });
    }

    struct Marker {
        int32_t value = 0;
    };
    constexpr const char* NoxComponentName(const Marker*) { return "test.Marker"; }
    inline void NoxDescribeFields(const Marker*, ComponentFieldList<Marker>& f) { f.Add("value", &Marker::value); }

    // A component that references a material (Phase 17, Step 5a)
    struct Paint {
        uint32_t material = INVALID_MATERIAL;
        uint32_t tint     = 0xFFFFFFFF;
    };
    constexpr const char* NoxComponentName(const Paint*) { return "test.Paint"; }
    inline void NoxDescribeFields(const Paint*, ComponentFieldList<Paint>& f) {
        f.Add("material", &Paint::material);
        f.Add("tint", &Paint::tint);
    }
    NOX_META(Paint) {
        r.Meta(&Paint::material).Material();
        r.Meta(&Paint::tint).Color();
    }

    const AssetID k_icon = {0x50f43bc6afc345a2ull, 0xb14d19633300de37ull};

    template <typename T>
    void RegisterType(ComponentRegistry& registry) {
        ValidationError error;
        const ComponentInfo* info = BuildComponentInfo<T>(error);
        REQUIRE(info != nullptr);
        REQUIRE(registry.Register(info, ComponentOwner::Game) == RegisterResult::Ok);
    }

    // A scene whose registry knows Stats and Marker
    struct World {
        SceneManager      scene;
        MaterialRegistry  materials;
        ComponentRegistry registry;

        World() {
            scene.Init();
            scene.RegisterComponents(registry); // nox.* first, like the editor
            RegisterType<Stats>(registry);
            RegisterType<Marker>(registry);
            RegisterType<Paint>(registry);
            scene.SetComponentRegistry(&registry);
        }
    };

    // Wraps one entity's "components" object in a minimal valid scene file
    std::string SceneWith(const std::string& components) {
        return R"({"format": "noxscene", "version": 1, "materials": [], "entities": [)"
               R"({"name": "E", "parent": -1, "order": 0,)"
               R"( "transform": {"position": [0, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1]},)"
               R"( "components": )" + components + "}]}";
    }

    SceneResult Load(World& world, const std::string& text) {
        return SceneSerializer::LoadFromString(text.data(), text.size(), &world.scene, &world.materials);
    }

    EntityID OnlyEntity(SceneManager& scene) {
        EntityID entity = INVALID_ENTITY;
        REQUIRE(scene.GetAllEntities(&entity, 1) == 1);
        return entity;
    }

} // namespace serializer_components_test

using namespace serializer_components_test;

TEST_SUITE("SceneSerializer - components") {
    TEST_CASE("Every field type round-trips exactly") {
        World source;
        const EntityID e = source.scene.CreateEntity("Hero");
        Stats* stats = source.scene.Add<Stats>(e);
        REQUIRE(stats != nullptr);
        stats->alive   = false;
        stats->level   = 42;
        stats->coins   = 4000000000u;
        stats->colour  = 0x11223344;
        stats->speed   = 0.1f;
        stats->offset  = vec3(1.5f, -2.25f, 3.f);
        stats->weights = vec4(0.1f, 0.2f, 0.3f, 0.4f);
        stats->icon    = k_icon;
        stats->mood    = Mood::Sleepy;
        strcpy_s(stats->title, "Lord of Slash");
        stats->radius  = 7.5f;
        source.scene.Add<Marker>(e)->value = -17;

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &source.scene, &source.materials).ok);

        World target;
        const SceneResult loaded = Load(target, text);
        REQUIRE_MESSAGE(loaded.ok, loaded.message);

        const EntityID copy = OnlyEntity(target.scene);
        const Stats* s = target.scene.Get<Stats>(copy);
        REQUIRE(s != nullptr);
        CHECK(s->alive == false);
        CHECK(s->level == 42);
        CHECK(s->coins == 4000000000u);
        CHECK(s->colour == 0x11223344u);
        CHECK(s->speed == 0.1f);
        CHECK(s->offset == vec3(1.5f, -2.25f, 3.f));
        CHECK(s->weights.x == 0.1f);
        CHECK(s->weights.w == 0.4f);
        CHECK(s->icon == k_icon);
        CHECK(s->mood == Mood::Sleepy);
        CHECK(std::strcmp(s->title, "Lord of Slash") == 0);
        CHECK(s->radius == 7.5f);
        REQUIRE(target.scene.Get<Marker>(copy) != nullptr);
        CHECK(target.scene.Get<Marker>(copy)->value == -17);
    }

    TEST_CASE("Components are written by name, enums by name and colours as hex") {
        World world;
        Stats* stats = world.scene.Add<Stats>(world.scene.CreateEntity("Hero"));
        stats->mood   = Mood::Angry;
        stats->colour = 0xFF8000FF;

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &world.scene, &world.materials).ok);
        CHECK(text.find(R"("components")") != std::string::npos);
        CHECK(text.find(R"("test.Stats")") != std::string::npos);
        CHECK(text.find(R"("mood": "Angry")") != std::string::npos);
        CHECK(text.find(R"("colour": "FF8000FF")") != std::string::npos);
        CHECK(text.find(R"("icon": null)") != std::string::npos);
    }

    TEST_CASE("A plain entity is saved with just its nox.Transform") {
        World world;
        world.scene.CreateEntity("Plain");
        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &world.scene, &world.materials).ok);
        CHECK(text.find(R"("nox.Transform")") != std::string::npos);
        CHECK(text.find(R"("nox.Mesh")") == std::string::npos);
        CHECK(text.find(R"("test.)") == std::string::npos);
    }

    TEST_CASE("Fields hidden by VisibleIf are not written") {
        World world;
        world.scene.Add<Stats>(world.scene.CreateEntity("Calm")); // mood Calm → radius inactive
        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &world.scene, &world.materials).ok);
        CHECK(text.find(R"("radius")") == std::string::npos);
        CHECK(text.find(R"("speed")") != std::string::npos);
    }

    TEST_CASE("Fields missing from the file get their defaults") {
        World world;
        const SceneResult loaded = Load(world, SceneWith(R"({"test.Stats": {"level": 5}})"));
        REQUIRE_MESSAGE(loaded.ok, loaded.message);

        const Stats* s = world.scene.Get<Stats>(OnlyEntity(world.scene));
        REQUIRE(s != nullptr);
        CHECK(s->level == 5);
        CHECK(s->alive);
        CHECK(s->speed == 1.5f);
        CHECK(std::strcmp(s->title, "none") == 0);
    }

    TEST_CASE("An unknown field of a known component is ignored") {
        World world;
        const SceneResult loaded = Load(world, SceneWith(R"({"test.Marker": {"value": 3, "removedField": 1}})"));
        REQUIRE_MESSAGE(loaded.ok, loaded.message);
        CHECK(world.scene.Get<Marker>(OnlyEntity(world.scene))->value == 3);
    }

    TEST_CASE("Invalid component values reject the file and name the field") {
        struct Bad {
            const char* components;
            const char* expected; // part of the error message
        };
        const Bad cases[] = {
            {R"({"test.Stats": {"level": 500}})",            "test.Stats.level"},
            {R"({"test.Stats": {"level": 1.5}})",            "test.Stats.level"},
            {R"({"test.Stats": {"alive": 1}})",              "test.Stats.alive"},
            {R"({"test.Stats": {"coins": -1}})",             "test.Stats.coins"},
            {R"({"test.Stats": {"colour": "XYZ"}})",         "test.Stats.colour"},
            {R"({"test.Stats": {"offset": [1, 2]}})",        "test.Stats.offset"},
            {R"({"test.Stats": {"weights": [1, 2, 3]}})",    "test.Stats.weights"},
            {R"({"test.Stats": {"icon": "not-a-uuid"}})",    "test.Stats.icon"},
            {R"({"test.Stats": {"mood": "Happy"}})",         "test.Stats.mood"},
            {R"({"test.Stats": {"title": "much too long for sixteen"}})", "test.Stats.title"},
            {R"({"test.Stats": {"speed": -1}})",             "speed must not be negative"},
            {R"({"test.Stats": 5})",                         "test.Stats"},
            {R"([1, 2])",                                    "components"},
        };

        for (const Bad& bad : cases) {
            CAPTURE(bad.components);
            World world;
            const EntityID existing = world.scene.CreateEntity("Existing");
            world.scene.Add<Marker>(existing)->value = 9;

            const SceneResult loaded = Load(world, SceneWith(bad.components));
            CHECK_FALSE(loaded.ok);
            CHECK(std::strstr(loaded.message, bad.expected) != nullptr);
            CHECK(std::strstr(loaded.message, "entities[0]") != nullptr);

            // Transactional: the live scene is untouched
            CHECK(world.scene.GetAllEntities(nullptr, 0) == 1);
            REQUIRE(world.scene.Get<Marker>(existing) != nullptr);
            CHECK(world.scene.Get<Marker>(existing)->value == 9);
        }
    }

    TEST_CASE("A component that isn't registered is kept and written back") {
        World world;
        const std::string original = R"({"game.Removed": {"armor": 12, "tags": ["a", "b"]}, "test.Marker": {"value": 4}})";
        const SceneResult loaded = Load(world, SceneWith(original));
        REQUIRE_MESSAGE(loaded.ok, loaded.message);

        const EntityID e = OnlyEntity(world.scene);
        CHECK(world.scene.Get<Marker>(e)->value == 4);
        REQUIRE(world.scene.GetUnresolvedComponentCount(e) == 1);
        const char* name = nullptr;
        const char* json = nullptr;
        REQUIRE(world.scene.GetUnresolvedComponent(e, 0, &name, &json));
        CHECK(std::strcmp(name, "game.Removed") == 0);

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &world.scene, &world.materials).ok);
        CHECK(text.find(R"("game.Removed")") != std::string::npos);
        CHECK(text.find(R"("armor": 12)") != std::string::npos);
        CHECK(text.find(R"("a")") != std::string::npos);
    }

    TEST_CASE("An unresolved component becomes real once its type is registered") {
        // Saved without game.dll: kept as JSON...
        SceneManager     bare;
        MaterialRegistry bareMaterials;
        bare.Init();
        const std::string file = SceneWith(R"({"test.Marker": {"value": 21}})");
        REQUIRE(SceneSerializer::LoadFromString(file.data(), file.size(), &bare, &bareMaterials).ok);
        const EntityID e = OnlyEntity(bare);
        CHECK(bare.GetUnresolvedComponentCount(e) == 1);
        CHECK_FALSE(bare.HasComponent(e, ComponentID<Marker>()));

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &bare, &bareMaterials).ok);

        // ...and loaded with the type registered: a real component again
        World world;
        REQUIRE(Load(world, text).ok);
        const EntityID copy = OnlyEntity(world.scene);
        CHECK(world.scene.GetUnresolvedComponentCount(copy) == 0);
        REQUIRE(world.scene.Get<Marker>(copy) != nullptr);
        CHECK(world.scene.Get<Marker>(copy)->value == 21);
    }

    TEST_CASE("ResolveUnresolvedComponents turns them into real components once registered") {
        // The editor's startup order: the scene loads BEFORE game.dll registers
        SceneManager      scene;
        MaterialRegistry  materials;
        ComponentRegistry registry;
        scene.Init();
        scene.SetComponentRegistry(&registry); // still empty

        const std::string file = SceneWith(
            R"({"test.Marker": {"value": 5}, "test.Stats": {"level": 500}, "game.Other": {"x": 1}})");
        REQUIRE(SceneSerializer::LoadFromString(file.data(), file.size(), &scene, &materials).ok);
        const EntityID e = OnlyEntity(scene);
        REQUIRE(scene.GetUnresolvedComponentCount(e) == 3);
        CHECK(SceneSerializer::ResolveUnresolvedComponents(&scene) == 0); // nothing registered yet

        // "game.dll loaded"
        RegisterType<Stats>(registry);
        RegisterType<Marker>(registry);

        CHECK(SceneSerializer::ResolveUnresolvedComponents(&scene) == 1);
        REQUIRE(scene.Get<Marker>(e) != nullptr);
        CHECK(scene.Get<Marker>(e)->value == 5);
        // Stats fails validation (level 500 > 99) and game.Other isn't registered: both stay as JSON
        CHECK_FALSE(scene.Has<Stats>(e));
        CHECK(scene.GetUnresolvedComponentCount(e) == 2);

        CHECK(SceneSerializer::ResolveUnresolvedComponents(&scene) == 0); // idempotent
        CHECK(SceneSerializer::ResolveUnresolvedComponents(nullptr) == 0);
    }

    TEST_CASE("A material field is saved as an index into the materials table and loads as a handle") {
        World source;
        const MaterialHandle stone = source.materials.Create("Stone", INVALID_ASSET, 0xFF0000FF);
        source.materials.Create("Unused");
        Paint* paint = source.scene.Add<Paint>(source.scene.CreateEntity("Wall"));
        paint->material = stone;

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &source.scene, &source.materials).ok);
        CHECK(text.find(R"("material": 0)") != std::string::npos); // first (and only) material used
        CHECK(text.find(R"("Stone")") != std::string::npos);
        CHECK(text.find(R"("Unused")") == std::string::npos);      // only used materials are saved

        World target;
        const SceneResult loaded = Load(target, text);
        REQUIRE_MESSAGE(loaded.ok, loaded.message);
        const Paint* copy = target.scene.Get<Paint>(OnlyEntity(target.scene));
        REQUIRE(copy != nullptr);
        const MaterialAsset* asset = target.materials.Get(copy->material);
        REQUIRE(asset != nullptr);
        CHECK(std::strcmp(asset->name, "Stone") == 0);
        CHECK(asset->tint == 0xFF0000FFu);
    }

    TEST_CASE("No material and a deleted material are saved as null") {
        World world;
        const EntityID none    = world.scene.CreateEntity("None");
        const EntityID deleted = world.scene.CreateEntity("Deleted");
        world.scene.Add<Paint>(none); // INVALID_MATERIAL by default
        world.scene.Add<Paint>(deleted)->material = 1234; // not a material in the registry

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &world.scene, &world.materials).ok);
        CHECK(text.find(R"("material": null)") != std::string::npos);
        CHECK(text.find(R"("material": 0)") == std::string::npos);

        World target;
        REQUIRE(Load(target, text).ok);
        EntityID entities[2];
        REQUIRE(target.scene.GetAllEntities(entities, 2) == 2);
        for (const EntityID e : entities) CHECK(target.scene.Get<Paint>(e)->material == INVALID_MATERIAL);
    }

    TEST_CASE("A material index outside the file's materials table rejects the file") {
        World world;
        const SceneResult loaded = Load(world, SceneWith(R"({"test.Paint": {"material": 0}})")); // no materials
        CHECK_FALSE(loaded.ok);
        CHECK(std::strstr(loaded.message, "test.Paint.material") != nullptr);
        CHECK(std::strstr(loaded.message, "out of range") != nullptr);
    }

    TEST_CASE("Resolving later accepts a null material but not an index (no table to look it up in)") {
        SceneManager      scene;
        MaterialRegistry  materials;
        ComponentRegistry registry;
        scene.Init();
        scene.SetComponentRegistry(&registry);

        const std::string file = R"({"format": "noxscene", "version": 1, "materials": [{"name": "M"}], "entities": [)"
                                 R"({"name": "A", "parent": -1, "transform": {"position": [0,0,0], "rotation": [0,0,0], "scale": [1,1,1]},)"
                                 R"( "components": {"test.Paint": {"material": null}}},)"
                                 R"({"name": "B", "parent": -1, "transform": {"position": [0,0,0], "rotation": [0,0,0], "scale": [1,1,1]},)"
                                 R"( "components": {"test.Paint": {"material": 0}}}]})";
        REQUIRE(SceneSerializer::LoadFromString(file.data(), file.size(), &scene, &materials).ok);

        RegisterType<Paint>(registry);
        CHECK(SceneSerializer::ResolveUnresolvedComponents(&scene) == 1);

        const EntityID a = scene.FindEntityByName("A");
        const EntityID b = scene.FindEntityByName("B");
        REQUIRE(scene.Get<Paint>(a) != nullptr);
        CHECK(scene.Get<Paint>(a)->material == INVALID_MATERIAL);
        CHECK_FALSE(scene.Has<Paint>(b));
        CHECK(scene.GetUnresolvedComponentCount(b) == 1);
    }

    TEST_CASE("A nox.Mesh without an asset is saved as null and loads as an empty nox.Mesh") {
        // "(none)" must not become an all-zero UUID, which the loader rejects
        World world;
        const EntityID e = world.scene.CreateEntity("Empty");
        REQUIRE(world.scene.AddComponent(e, *world.registry.Find("nox.Mesh")) != nullptr);

        std::string text;
        REQUIRE(SceneSerializer::SaveToString(text, &world.scene, &world.materials).ok);
        CHECK(text.find(R"("mesh": null)") != std::string::npos);

        World target;
        const SceneResult loaded = Load(target, text);
        REQUIRE_MESSAGE(loaded.ok, loaded.message);
        const EntityID copy = OnlyEntity(target.scene);
        CHECK(target.scene.HasComponent(copy, HashComponentName("nox.Mesh")));
        CHECK_FALSE(target.scene.GetMesh(copy, nullptr));
    }

    TEST_CASE("Duplicate (subtree save + additive load) copies components") {
        World world;
        const EntityID original = world.scene.CreateEntity("Original");
        world.scene.Add<Marker>(original)->value = 77;
        world.scene.SetUnresolvedComponent(original, "game.Later", R"({"x":1})");

        std::string text;
        REQUIRE(SceneSerializer::SaveSubtreeToString(text, original, &world.scene, &world.materials).ok);
        EntityID copy = INVALID_ENTITY;
        REQUIRE(SceneSerializer::LoadAdditiveFromString(text.data(), text.size(), &world.scene, &world.materials,
                                                        INVALID_ENTITY, &copy).ok);
        REQUIRE(copy != INVALID_ENTITY);
        REQUIRE(world.scene.Get<Marker>(copy) != nullptr);
        CHECK(world.scene.Get<Marker>(copy)->value == 77);
        CHECK(world.scene.GetUnresolvedComponentCount(copy) == 1);

        world.scene.Get<Marker>(copy)->value = 1; // independent copies
        CHECK(world.scene.Get<Marker>(original)->value == 77);
    }

    TEST_CASE("The Play snapshot round trip keeps components (what Stop restores)") {
        World world;
        const EntityID e = world.scene.CreateEntity("Hero");
        world.scene.Add<Stats>(e)->level = 12;

        std::string snapshot;
        REQUIRE(SceneSerializer::SaveToString(snapshot, &world.scene, &world.materials).ok);
        world.scene.Get<Stats>(e)->level = 99; // "gameplay" changes it
        REQUIRE(SceneSerializer::LoadFromString(snapshot.data(), snapshot.size(), &world.scene, &world.materials).ok);

        const Stats* restored = world.scene.Get<Stats>(OnlyEntity(world.scene));
        REQUIRE(restored != nullptr);
        CHECK(restored->level == 12);
    }
}

TEST_SUITE("Scene - unresolved components") {
    TEST_CASE("Set, replace, remove, and cleanup on destroy and clear") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");

        scene.SetUnresolvedComponent(e, "game.A", "{}");
        scene.SetUnresolvedComponent(e, "game.B", R"({"x":1})");
        CHECK(scene.GetUnresolvedComponentCount(e) == 2);

        scene.SetUnresolvedComponent(e, "game.B", R"({"x":2})"); // replaces
        CHECK(scene.GetUnresolvedComponentCount(e) == 2);
        const char* json = nullptr;
        REQUIRE(scene.GetUnresolvedComponent(e, 1, nullptr, &json));
        CHECK(std::strcmp(json, R"({"x":2})") == 0);
        CHECK_FALSE(scene.GetUnresolvedComponent(e, 2, nullptr, &json));

        scene.SetUnresolvedComponent(e, "game.A", nullptr); // removes
        CHECK(scene.GetUnresolvedComponentCount(e) == 1);

        scene.DestroyEntity(e);
        CHECK(scene.GetUnresolvedComponentCount(e) == 0);

        const EntityID f = scene.CreateEntity("F");
        scene.SetUnresolvedComponent(f, "game.C", "{}");
        scene.Clear();
        CHECK(scene.GetUnresolvedComponentCount(f) == 0);

        scene.SetUnresolvedComponent(INVALID_ENTITY, "game.D", "{}"); // ignored
        CHECK(scene.GetUnresolvedComponentCount(INVALID_ENTITY) == 0);
    }
}