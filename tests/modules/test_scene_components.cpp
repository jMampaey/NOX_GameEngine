#include <doctest/doctest.h>
#include "scene_manager.hpp"
#include "component_layout.hpp"
#include "animator_component.hpp"
#include "joint_attachment_component.hpp"

#include <cstring>
#include <initializer_list>

// Generic component storage in SceneManager (Phase 17, Step 3).
//
// The test components below define NoxComponentName by hand instead of using
// NOX_COMPONENT: that is all Add<T> / Get<T> need, and it keeps them out of
// engine.tests' component list, which test_reflection.cpp counts.

namespace scene_components_test {

    struct Health {
        float current = 100.f;
        float max     = 100.f;
    };
    constexpr const char* NoxComponentName(const Health*) { return "test.SceneHealth"; }

    struct Tag {
        int32_t value = 7;
    };
    constexpr const char* NoxComponentName(const Tag*) { return "test.SceneTag"; }

    // Exactly 32 bytes, so the alignment adds no padding (MSVC C4324 under /WX)
    struct alignas(32) OverAligned {
        float values[8] = {};
    };
    constexpr const char* NoxComponentName(const OverAligned*) { return "test.OverAligned"; }

    void ConstructInt(void* dst) { *static_cast<int32_t*>(dst) = 42; }
    void ConstructInt64(void* dst) { *static_cast<int64_t*>(dst) = 42; }

    // A hand-built description of the same type with a different layout —
    // what a rebuilt game.dll that changed the struct would register
    ComponentInfo IntInfo(const char* name, const uint32_t size) {
        ComponentInfo info;
        info.name      = name;
        info.id        = HashComponentName(name);
        info.size      = size;
        info.alignment = size;
        info.construct = size == 8 ? &ConstructInt64 : &ConstructInt;
        return info;
    }

} // namespace scene_components_test

using namespace scene_components_test;

TEST_SUITE("Scene - generic components") {
    TEST_CASE("Add constructs the default value and Get returns the same data") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("Player");

        Health* added = scene.Add<Health>(e);
        REQUIRE(added != nullptr);
        CHECK(added->current == 100.f);
        CHECK(added->max == 100.f);

        CHECK(scene.Get<Health>(e) == added);
        CHECK(scene.Has<Health>(e));
        CHECK(scene.HasComponent(e, ComponentID<Health>()));
        CHECK_FALSE(scene.Has<Tag>(e));
    }

    TEST_CASE("Adding a component the entity already has keeps its current value") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("Player");

        scene.Add<Health>(e)->current = 25.f;
        const Health* again = scene.Add<Health>(e);
        REQUIRE(again != nullptr);
        CHECK(again->current == 25.f);
        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 1);
    }

    TEST_CASE("Add fails for invalid and destroyed entities") {
        SceneManager scene;
        scene.Init();
        CHECK(scene.Add<Health>(INVALID_ENTITY) == nullptr);

        const EntityID e = scene.CreateEntity("Gone");
        scene.DestroyEntity(e);
        CHECK(scene.Add<Health>(e) == nullptr);
        CHECK(scene.Get<Health>(e) == nullptr);
    }

    TEST_CASE("Remove takes the component off one entity only") {
        SceneManager scene;
        scene.Init();
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.Add<Health>(a);
        scene.Add<Health>(b)->current = 5.f;

        CHECK(scene.Remove<Health>(a));
        CHECK_FALSE(scene.Has<Health>(a));
        CHECK_FALSE(scene.Remove<Health>(a)); // already gone
        REQUIRE(scene.Get<Health>(b) != nullptr);
        CHECK(scene.Get<Health>(b)->current == 5.f);
    }

    TEST_CASE("Removing from the middle keeps every other entity's data") {
        SceneManager scene;
        scene.Init();
        EntityID entities[5];
        for (auto i = 0; i < 5; ++i) {
            entities[i] = scene.CreateEntity("E");
            scene.Add<Health>(entities[i])->current = static_cast<float>(i);
        }

        scene.Remove<Health>(entities[1]); // the last one is swapped into its slot
        scene.Remove<Health>(entities[3]);

        CHECK(scene.Get<Health>(entities[0])->current == 0.f);
        CHECK(scene.Get<Health>(entities[2])->current == 2.f);
        CHECK(scene.Get<Health>(entities[4])->current == 4.f);
        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 3);
    }

    TEST_CASE("Values survive the pool growing") {
        SceneManager scene;
        scene.Init();
        constexpr auto kCount = 1000;
        static EntityID entities[kCount];
        for (auto i = 0; i < kCount; ++i) {
            entities[i] = scene.CreateEntity("E");
            scene.Add<Health>(entities[i])->current = static_cast<float>(i);
        }
        auto wrong = 0;
        for (auto i = 0; i < kCount; ++i) {
            if (scene.Get<Health>(entities[i])->current != static_cast<float>(i)) ++wrong;
        }
        CHECK(wrong == 0);
    }

    TEST_CASE("DestroyEntity removes its generic components") {
        SceneManager scene;
        scene.Init();
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.Add<Health>(a);
        scene.Add<Tag>(a);
        scene.Add<Health>(b);

        scene.DestroyEntity(a);
        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 1);
        CHECK(scene.GetEntitiesWith(ComponentID<Tag>(), nullptr, 0) == 0);
        CHECK(scene.Has<Health>(b));
    }

    TEST_CASE("Clear removes every instance but keeps the pool layouts") {
        SceneManager scene;
        scene.Init();
        scene.Add<Health>(scene.CreateEntity("A"));
        scene.Clear();

        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 0);
        uint32_t size = 0, alignment = 0;
        CHECK(scene.GetComponentLayout(ComponentID<Health>(), &size, &alignment));
        CHECK(size == sizeof(Health));
        CHECK(alignment == alignof(Health));

        const EntityID fresh = scene.CreateEntity("B");
        REQUIRE(scene.Add<Health>(fresh) != nullptr);
        CHECK(scene.Get<Health>(fresh)->current == 100.f);
    }

    TEST_CASE("GetComponentTypes lists engine components first, then pools in creation order") {
        SceneManager scene;
        scene.Init();
        const EntityID first  = scene.CreateEntity("First");
        const EntityID second = scene.CreateEntity("Second");
        scene.Add<Health>(first);  // Health pool created first
        scene.Add<Tag>(second);
        scene.Add<Tag>(first);

        const ComponentTypeID transform = HashComponentName("nox.Transform"); // every entity has one

        CHECK(scene.GetComponentTypes(first, nullptr, 0) == 3);
        ComponentTypeID types[4] = {};
        REQUIRE(scene.GetComponentTypes(first, types, 4) == 3);
        CHECK(types[0] == transform);
        CHECK(types[1] == ComponentID<Health>());
        CHECK(types[2] == ComponentID<Tag>());

        CHECK(scene.GetComponentTypes(first, types, 1) == 1); // capped by the buffer
        CHECK(types[0] == transform);
        REQUIRE(scene.GetComponentTypes(second, types, 4) == 2);
        CHECK(types[1] == ComponentID<Tag>());
    }

    TEST_CASE("GetEntitiesWith follows the GetAllEntities buffer convention") {
        SceneManager scene;
        scene.Init();
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        scene.CreateEntity("C"); // no Health
        scene.Add<Health>(a);
        scene.Add<Health>(b);

        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), nullptr, 0) == 2);
        EntityID out[4] = {};
        REQUIRE(scene.GetEntitiesWith(ComponentID<Health>(), out, 4) == 2);
        CHECK(((out[0] == a && out[1] == b) || (out[0] == b && out[1] == a)));
        CHECK(scene.GetEntitiesWith(ComponentID<Health>(), out, 1) == 1);
        CHECK(scene.GetEntitiesWith(HashComponentName("test.Unknown"), out, 4) == 0);
    }

    TEST_CASE("A different layout for the same type is refused") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");

        const ComponentInfo four  = IntInfo("test.Changing", 4);
        const ComponentInfo eight = IntInfo("test.Changing", 8);
        REQUIRE(scene.AddComponent(e, four) != nullptr);
        CHECK(*static_cast<int32_t*>(scene.GetComponentData(e, four.id, 4)) == 42);

        CHECK(scene.AddComponent(scene.CreateEntity("F"), eight) == nullptr);
        CHECK(scene.GetComponentData(e, four.id, 8) == nullptr); // stale size reads as absent
    }

    TEST_CASE("Invalid descriptions and over-aligned types are refused") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");

        ComponentInfo noConstruct = IntInfo("test.NoConstruct", 4);
        noConstruct.construct = nullptr;
        CHECK(scene.AddComponent(e, noConstruct) == nullptr);

        ComponentInfo zeroSize = IntInfo("test.ZeroSize", 4);
        zeroSize.size = 0;
        CHECK(scene.AddComponent(e, zeroSize) == nullptr);

        CHECK(scene.Add<OverAligned>(e) == nullptr);
        CHECK(scene.GetComponentTypes(e, nullptr, 0) == 1); // only its Transform
    }

    TEST_CASE("Component data does not depend on the ComponentInfo after Add") {
        // What a game.dll reload does: the info (in the DLL) goes away, the
        // scene's bytes stay readable by type ID and size
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");
        {
            const ComponentInfo info = IntInfo("test.Survivor", 4);
            *static_cast<int32_t*>(scene.AddComponent(e, info)) = 1234;
        }
        const auto* value = static_cast<int32_t*>(scene.GetComponentData(e, HashComponentName("test.Survivor"), 4));
        REQUIRE(value != nullptr);
        CHECK(*value == 1234);
    }

    TEST_CASE("RemoveComponentType removes every instance and forgets the layout") {
        SceneManager scene;
        scene.Init();
        scene.Add<Health>(scene.CreateEntity("A"));
        scene.Add<Health>(scene.CreateEntity("B"));
        scene.Add<Tag>(scene.CreateEntity("C"));

        CHECK(scene.RemoveComponentType(ComponentID<Health>()) == 2);
        CHECK_FALSE(scene.GetComponentLayout(ComponentID<Health>(), nullptr, nullptr));
        CHECK(scene.GetEntitiesWith(ComponentID<Tag>(), nullptr, 0) == 1);
        CHECK(scene.RemoveComponentType(ComponentID<Health>()) == 0);
    }
}

TEST_SUITE("Scene - component layout after reload") {
    TEST_CASE("DropMismatchedComponentTypes removes only types whose layout changed") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");

        // What the old game.dll put in the scene
        const ComponentInfo keptOld    = IntInfo("test.Kept", 4);
        const ComponentInfo changedOld = IntInfo("test.Changed", 4);
        const ComponentInfo goneOld    = IntInfo("test.NoLongerRegistered", 4);
        scene.AddComponent(e, keptOld);
        scene.AddComponent(e, changedOld);
        scene.AddComponent(e, goneOld);

        // What the new game.dll registered
        ComponentRegistry registry;
        const ComponentInfo keptNew    = IntInfo("test.Kept", 4);
        const ComponentInfo changedNew = IntInfo("test.Changed", 8);
        registry.Register(&keptNew, ComponentOwner::Game);
        registry.Register(&changedNew, ComponentOwner::Game);

        CHECK(DropMismatchedComponentTypes(scene, registry) == 1);
        CHECK(scene.HasComponent(e, keptNew.id));
        CHECK_FALSE(scene.HasComponent(e, changedNew.id));
        CHECK_FALSE(scene.GetComponentLayout(changedNew.id, nullptr, nullptr));
        CHECK(scene.HasComponent(e, goneOld.id)); // unregistered types are left alone

        // The changed type can be used again with its new layout
        CHECK(scene.AddComponent(e, changedNew) != nullptr);
        CHECK(DropMismatchedComponentTypes(scene, registry) == 0);
    }
}

// ── Engine components through the generic calls (Phase 17, Step 5b) ────────

TEST_SUITE("Scene - native components") {
    TEST_CASE("RegisterComponents registers the engine components as Engine, and only those") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;

        CHECK(scene.RegisterComponents(registry) >= 1);
        const ComponentInfo* transform = registry.Find("nox.Transform");
        REQUIRE(transform != nullptr);
        CHECK(registry.IsOwnedBy(transform->id, ComponentOwner::Engine));
        CHECK(transform->size == sizeof(TransformComponent));
        REQUIRE(transform->fieldCount == 3);
        CHECK((FindField(*transform, "rotation")->flags & FieldFlags::Angle) != 0);

        // This test executable's list also holds test components: none of them
        for (uint32_t i = 0; i < registry.Count(); ++i) CHECK(std::strncmp(registry.At(i)->name, "nox.", 4) == 0);
    }

    TEST_CASE("The generic data IS the transform the typed calls read and write") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");
        const ComponentTypeID id = HashComponentName("nox.Transform");

        auto* data = static_cast<TransformComponent*>(scene.GetComponentData(e, id, sizeof(TransformComponent)));
        REQUIRE(data != nullptr);
        CHECK(scene.HasComponent(e, id));

        // Typed write → generic read
        scene.SetLocalPosition(e, {1.f, 2.f, 3.f});
        CHECK(data->position == vec3(1.f, 2.f, 3.f));

        // Generic write → typed read
        data->rotation = {0.f, 90.f, 0.f};
        data->scale    = {2.f, 2.f, 2.f};
        vec3 pos, rot, scale;
        scene.GetLocalTransform(e, &pos, &rot, &scale);
        CHECK(rot == vec3(0.f, 90.f, 0.f));
        CHECK(scale == vec3(2.f, 2.f, 2.f));

        CHECK(scene.GetComponentData(e, id, sizeof(TransformComponent) + 4) == nullptr); // wrong size
        CHECK(scene.GetComponentData(INVALID_ENTITY, id, sizeof(TransformComponent)) == nullptr);
    }

    TEST_CASE("The transform can't be removed, and adding it returns the existing one") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);
        const ComponentInfo& info = *registry.Find("nox.Transform");

        const EntityID e = scene.CreateEntity("E");
        scene.SetLocalPosition(e, {5.f, 0.f, 0.f});

        CHECK_FALSE(scene.RemoveComponent(e, info.id));
        CHECK(scene.HasComponent(e, info.id));
        CHECK(scene.RemoveComponentType(info.id) == 0);
        CHECK(scene.HasComponent(e, info.id));

        auto* added = static_cast<TransformComponent*>(scene.AddComponent(e, info));
        REQUIRE(added != nullptr);
        CHECK(added->position.x == 5.f); // unchanged
    }

    TEST_CASE("GetEntitiesWith and GetComponentLayout cover engine components") {
        SceneManager scene;
        scene.Init();
        const EntityID a = scene.CreateEntity("A");
        const EntityID b = scene.CreateEntity("B");
        const ComponentTypeID id = HashComponentName("nox.Transform");

        CHECK(scene.GetEntitiesWith(id, nullptr, 0) == 2);
        EntityID out[4] = {};
        REQUIRE(scene.GetEntitiesWith(id, out, 4) == 2);
        CHECK(((out[0] == a && out[1] == b) || (out[0] == b && out[1] == a)));
        CHECK(scene.GetEntitiesWith(id, out, 1) == 1);

        uint32_t size = 0, alignment = 0;
        REQUIRE(scene.GetComponentLayout(id, &size, &alignment));
        CHECK(size == sizeof(TransformComponent));
        CHECK(alignment == alignof(TransformComponent));

        scene.DestroyEntity(a);
        CHECK(scene.GetEntitiesWith(id, nullptr, 0) == 1);
    }

    TEST_CASE("DropMismatchedComponentTypes never drops an engine component") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);
        const EntityID e = scene.CreateEntity("E");
        CHECK(DropMismatchedComponentTypes(scene, registry) == 0);
        CHECK(scene.HasComponent(e, HashComponentName("nox.Transform")));
    }

    TEST_CASE("nox.Mesh and nox.DebugShowcase are registered with their metadata") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);

        const ComponentInfo* mesh = registry.Find("nox.Mesh");
        REQUIRE(mesh != nullptr);
        CHECK(mesh->size == sizeof(MeshComponent));
        REQUIRE(mesh->fieldCount == 2); // mesh + castShadows (Shadows, step 2)
        CHECK(mesh->fields[0].type == FieldType::AssetID);
        CHECK(mesh->fields[0].hasAssetType);
        CHECK(mesh->fields[0].assetType == AssetType::Mesh);
        const FieldInfo* castShadows = FindField(*mesh, "castShadows");
        REQUIRE(castShadows != nullptr);
        CHECK(castShadows->type == FieldType::Bool);
        CHECK(MeshComponent{}.castShadows); // on by default

        const ComponentInfo* showcase = registry.Find("nox.DebugShowcase");
        REQUIRE(showcase != nullptr);
        CHECK(showcase->fieldCount == 0);
        CHECK(registry.IsOwnedBy(showcase->id, ComponentOwner::Engine));
    }

    TEST_CASE("A generic nox.Mesh and the typed mesh calls agree") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);
        const ComponentInfo& info = *registry.Find("nox.Mesh");
        const AssetID cube = {0x50f43bc6afc345a2ull, 0xb14d19633300de37ull};
        const EntityID e = scene.CreateEntity("E");

        // Added from the Inspector: present, but "(none)" — typed callers see no mesh
        auto* mesh = static_cast<MeshComponent*>(scene.AddComponent(e, info));
        REQUIRE(mesh != nullptr);
        CHECK(scene.HasComponent(e, info.id));
        CHECK_FALSE(scene.GetMesh(e, nullptr));
        CHECK(mesh->castShadows);

        // Generic write → typed read
        mesh->mesh = cube;
        AssetID read;
        REQUIRE(scene.GetMesh(e, &read));
        CHECK(read == cube);

        CHECK(scene.RemoveComponent(e, info.id));
        CHECK_FALSE(scene.GetMesh(e, nullptr));
        CHECK_FALSE(scene.RemoveComponent(e, info.id)); // already gone

        // Typed write → generic read
        scene.SetMesh(e, cube);
        REQUIRE(scene.HasComponent(e, info.id));
        CHECK(static_cast<MeshComponent*>(scene.GetComponentData(e, info.id, info.size))->mesh == cube);
        scene.SetMesh(e, INVALID_ASSET); // the typed call removes it
        CHECK_FALSE(scene.HasComponent(e, info.id));
    }

    TEST_CASE("A generic nox.DebugShowcase and the typed showcase calls agree") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);
        const ComponentInfo& info = *registry.Find("nox.DebugShowcase");
        const EntityID e = scene.CreateEntity("E");

        REQUIRE(scene.AddComponent(e, info) != nullptr);
        CHECK(scene.HasDebugShowcase(e));
        CHECK(scene.FindDebugShowcase() == e);

        CHECK(scene.RemoveComponent(e, info.id));
        CHECK_FALSE(scene.HasDebugShowcase(e));

        scene.SetDebugShowcase(e, true);
        CHECK(scene.HasComponent(e, info.id));
    }

    TEST_CASE("Engine components are listed in table order: Transform, Mesh, ..., DebugShowcase") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("E");
        scene.SetDebugShowcase(e, true); // added first...
        scene.SetMesh(e, {0x50f43bc6afc345a2ull, 0xb14d19633300de37ull});

        ComponentTypeID types[4] = {};
        REQUIRE(scene.GetComponentTypes(e, types, 4) == 3);
        CHECK(types[0] == HashComponentName("nox.Transform"));
        CHECK(types[1] == HashComponentName("nox.Mesh"));
        CHECK(types[2] == HashComponentName("nox.DebugShowcase")); // ...but listed last
    }

    TEST_CASE("nox.Camera is registered with its ranges and the far > near rule") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);

        const ComponentInfo* info = registry.Find("nox.Camera");
        REQUIRE(info != nullptr);
        CHECK(info->size == sizeof(CameraDesc));
        REQUIRE(info->fieldCount == 4);
        const FieldInfo* fov = FindField(*info, "fovYDegrees");
        REQUIRE(fov != nullptr);
        CHECK(fov->hasRange);
        CHECK((fov->flags & FieldFlags::Angle) != 0);
        CHECK(FindField(*info, "primary")->type == FieldType::Bool);

        CameraDesc good;
        ValidationError error;
        CHECK(ValidateComponent(*info, &good, error));

        CameraDesc bad;
        bad.nearPlane = 10.f;
        bad.farPlane  = 5.f;
        CHECK_FALSE(ValidateComponent(*info, &bad, error));
        CHECK(std::strcmp(error.message, "far must be greater than near") == 0);
    }

    TEST_CASE("A generic nox.Camera and the typed camera calls agree") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);
        const ComponentInfo& info = *registry.Find("nox.Camera");
        const EntityID e = scene.CreateEntity("Cam");

        // Added generically: CameraDesc defaults (primary)
        auto* camera = static_cast<CameraDesc*>(scene.AddComponent(e, info));
        REQUIRE(camera != nullptr);
        CHECK(scene.GetPrimaryCamera() == e);

        // Generic write → typed read
        camera->fovYDegrees = 75.f;
        CameraDesc read;
        REQUIRE(scene.GetCamera(e, &read));
        CHECK(read.fovYDegrees == 75.f);

        // Typed write → generic read
        read.primary = false;
        scene.SetCamera(e, &read);
        CHECK_FALSE(static_cast<CameraDesc*>(scene.GetComponentData(e, info.id, info.size))->primary);
        CHECK(scene.GetPrimaryCamera() == INVALID_ENTITY);

        CHECK(scene.RemoveComponent(e, info.id));
        CHECK_FALSE(scene.GetCamera(e, nullptr));
    }

    TEST_CASE("nox.Material is a material asset reference plus a colour") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);

        const ComponentInfo* info = registry.Find("nox.Material");
        REQUIRE(info != nullptr);
        REQUIRE(info->fieldCount == 2);
        CHECK(FindField(*info, "material")->type == FieldType::AssetID);
        CHECK(FindField(*info, "material")->assetType == AssetType::Material);
        CHECK(FindField(*info, "handle") == nullptr); // the pre-v3 name
        CHECK((FindField(*info, "tintOverride")->flags & FieldFlags::Color) != 0);
    }

    TEST_CASE("A generic nox.Material and the typed material calls agree") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);
        const ComponentInfo& info = *registry.Find("nox.Material");
        const EntityID e = scene.CreateEntity("E");

        // Added generically: no material yet, white tint
        auto* material = static_cast<MaterialComponent*>(scene.AddComponent(e, info));
        REQUIRE(material != nullptr);
        const AssetID three = {0x3333ull, 3ull};
        const AssetID five  = {0x5555ull, 5ull};
        AssetID       id    = three;
        uint32_t      tint  = 0;
        scene.GetMaterial(e, &id, &tint);
        CHECK(id == INVALID_ASSET);
        CHECK(tint == 0xFFFFFFFFu);

        // Generic write → typed read
        material->material     = three;
        material->tintOverride = 0x11223344;
        scene.GetMaterial(e, &id, &tint);
        CHECK(id == three);
        CHECK(tint == 0x11223344u);

        // Typed write → generic read
        scene.SetMaterial(e, five, 0xFF0000FF);
        CHECK(static_cast<MaterialComponent*>(scene.GetComponentData(e, info.id, info.size))->material == five);

        CHECK(scene.RemoveComponent(e, info.id));
        scene.GetMaterial(e, &id, nullptr);
        CHECK(id == INVALID_ASSET);
    }

    TEST_CASE("nox.RigidBody: enums by name, sizes and mass only where they apply") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);

        const ComponentInfo* info = registry.Find("nox.RigidBody");
        REQUIRE(info != nullptr);
        CHECK(info->size == sizeof(RigidBodyDesc));
        REQUIRE(info->fieldCount == 8); // offset: Demo scene, step 0b

        // Step 0b: the collider offset, always shown, zero by default
        const FieldInfo* offset = FindField(*info, "offset");
        REQUIRE(offset != nullptr);
        CHECK(offset->type == FieldType::Vec3);

        const FieldInfo* shape = FindField(*info, "shape");
        REQUIRE(shape->type == FieldType::Enum);
        CHECK(std::strcmp(shape->enumInfo->names[2], "Capsule") == 0);
        const FieldInfo* motion = FindField(*info, "motion");
        REQUIRE(motion->type == FieldType::Enum);
        CHECK(std::strcmp(motion->enumInfo->names[1], "Dynamic") == 0); // types.hpp order

        // Phase 29: collision layer, Auto by default and always shown
        const FieldInfo* layer = FindField(*info, "layer");
        REQUIRE(layer != nullptr);
        REQUIRE(layer->type == FieldType::Enum);
        CHECK(layer->enumInfo->count == 6);
        CHECK(std::strcmp(layer->enumInfo->names[2], "Character") == 0);
        CHECK(std::strcmp(layer->enumInfo->names[5], "Auto") == 0);

        const FieldInfo* halfExtents = FindField(*info, "halfExtents");
        const FieldInfo* radius      = FindField(*info, "radius");
        const FieldInfo* halfHeight  = FindField(*info, "halfHeight");
        const FieldInfo* mass        = FindField(*info, "mass");

        RigidBodyDesc body; // dynamic box
        CHECK(body.layer == CollisionLayer::Auto);
        CHECK(IsFieldActive(*halfExtents, &body));
        CHECK_FALSE(IsFieldActive(*radius, &body));
        CHECK_FALSE(IsFieldActive(*halfHeight, &body));
        CHECK(IsFieldActive(*mass, &body));
        CHECK(IsFieldActive(*layer, &body));

        body.shape = ShapeType::Capsule;
        CHECK_FALSE(IsFieldActive(*halfExtents, &body));
        CHECK(IsFieldActive(*radius, &body));
        CHECK(IsFieldActive(*halfHeight, &body));

        body.shape  = ShapeType::Sphere;
        body.motion = MotionType::Static;
        CHECK(IsFieldActive(*radius, &body));
        CHECK_FALSE(IsFieldActive(*halfHeight, &body));
        CHECK_FALSE(IsFieldActive(*mass, &body));
        CHECK(IsFieldActive(*layer, &body));
    }

    TEST_CASE("A generic nox.RigidBody and the typed rigidbody calls agree") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);
        const ComponentInfo& info = *registry.Find("nox.RigidBody");
        const EntityID e = scene.CreateEntity("Body");

        auto* body = static_cast<RigidBodyDesc*>(scene.AddComponent(e, info));
        REQUIRE(body != nullptr);
        RigidBodyDesc read;
        REQUIRE(scene.GetRigidBody(e, &read));
        CHECK(read.shape == ShapeType::Box);
        CHECK(read.motion == MotionType::Dynamic);

        body->shape  = ShapeType::Sphere;
        body->radius = 2.f;
        REQUIRE(scene.GetRigidBody(e, &read));
        CHECK(read.shape == ShapeType::Sphere);
        CHECK(read.radius == 2.f);

        read.motion = MotionType::Kinematic;
        scene.SetRigidBody(e, &read);
        CHECK(static_cast<RigidBodyDesc*>(scene.GetComponentData(e, info.id, info.size))->motion ==
              MotionType::Kinematic);

        CHECK(scene.RemoveComponent(e, info.id));
        CHECK_FALSE(scene.GetRigidBody(e, nullptr));
    }

    TEST_CASE("nox.CharacterController: authored fields saved, runtime fields transient") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);

        const ComponentInfo* info = registry.Find("nox.CharacterController");
        REQUIRE(info != nullptr);
        CHECK(info->id == ComponentID<CharacterControllerComponent>()); // the name in types.hpp
        CHECK(info->size == sizeof(CharacterControllerDesc));
        CHECK(registry.IsOwnedBy(info->id, ComponentOwner::Engine));
        REQUIRE(info->fieldCount == 10);

        for (const char* name : {"radius", "height", "maxSlope", "stepHeight", "snapDistance", "gravityScale"}) {
            CAPTURE(name);
            const FieldInfo* field = FindField(*info, name);
            REQUIRE(field != nullptr);
            CHECK(field->hasRange);
            CHECK((field->flags & (FieldFlags::Hidden | FieldFlags::Transient)) == 0);
        }
        CHECK((FindField(*info, "maxSlope")->flags & FieldFlags::Angle) != 0);

        for (const char* name : {"moveVelocity", "jumpSpeed", "velocity", "grounded"}) {
            CAPTURE(name);
            const FieldInfo* field = FindField(*info, name);
            REQUIRE(field != nullptr);
            CHECK((field->flags & FieldFlags::Transient) != 0);
            CHECK((field->flags & FieldFlags::Hidden) != 0); // Transient implies Hidden
        }

        CharacterControllerDesc good;
        ValidationError error;
        CHECK(ValidateComponent(*info, &good, error));
        CharacterControllerDesc squat;
        squat.radius = 1.f;
        squat.height = 1.5f;
        CHECK_FALSE(ValidateComponent(*info, &squat, error));
        CHECK(std::strcmp(error.message, "height must be at least twice the radius") == 0);
    }

    TEST_CASE("A generic nox.CharacterController is reachable through Get<T>") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("Player");

        CharacterControllerComponent* added = scene.Add<CharacterControllerComponent>(e);
        REQUIRE(added != nullptr);
        CHECK(added->height == 1.8f);
        added->moveVelocity = {1.f, 0.f, 2.f};
        REQUIRE(scene.Get<CharacterControllerComponent>(e) == added); // one storage, EnTT's
        CHECK(scene.HasComponent(e, HashComponentName("nox.CharacterController")));
        CHECK(scene.GetEntitiesWith(ComponentID<CharacterControllerComponent>(), nullptr, 0) == 1);
        CHECK(scene.Remove<CharacterControllerComponent>(e));
        CHECK_FALSE(scene.Has<CharacterControllerComponent>(e));
    }

    TEST_CASE("nox.Animator: clip, speed, loop and crossfade saved, playback state transient") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);

        const ComponentInfo* info = registry.Find("nox.Animator");
        REQUIRE(info != nullptr);
        CHECK(info->id == ComponentID<AnimatorComponent>()); // the name in animator_component.hpp
        CHECK(info->size == sizeof(AnimatorDesc));
        CHECK(registry.IsOwnedBy(info->id, ComponentOwner::Engine));
        REQUIRE(info->fieldCount == 12);

        const FieldInfo* clip = FindField(*info, "clip");
        REQUIRE(clip != nullptr);
        CHECK(clip->type == FieldType::AssetID);
        CHECK(clip->hasAssetType);
        CHECK(clip->assetType == AssetType::AnimationClip);
        for (const char* name : {"clip", "speed", "loop", "crossfade"}) {
            CAPTURE(name);
            const FieldInfo* field = FindField(*info, name);
            REQUIRE(field != nullptr);
            CHECK((field->flags & (FieldFlags::Hidden | FieldFlags::Transient)) == 0);
        }
        CHECK(FindField(*info, "speed")->hasRange);
        CHECK(FindField(*info, "crossfade")->hasRange);

        for (const char* name : {"playing", "time", "started", "fadingOut", "fadingOutTime", "fadingOutLoop",
                                 "fadeElapsed", "fadeDuration"}) {
            CAPTURE(name);
            const FieldInfo* field = FindField(*info, name);
            REQUIRE(field != nullptr);
            CHECK((field->flags & FieldFlags::Transient) != 0);
            CHECK((field->flags & FieldFlags::Hidden) != 0);
        }
    }

    TEST_CASE("A generic nox.Animator is reachable through Get<T>") {
        SceneManager scene;
        scene.Init();
        const EntityID e = scene.CreateEntity("Hero");

        AnimatorComponent* added = scene.Add<AnimatorComponent>(e);
        REQUIRE(added != nullptr);
        CHECK(added->speed == 1.f);
        CHECK(added->loop);
        CHECK_FALSE(added->clip.IsValid());
        REQUIRE(scene.Get<AnimatorComponent>(e) == added);
        CHECK(scene.HasComponent(e, HashComponentName("nox.Animator")));
        CHECK(scene.GetEntitiesWith(ComponentID<AnimatorComponent>(), nullptr, 0) == 1);
        CHECK(scene.Remove<AnimatorComponent>(e));
        CHECK_FALSE(scene.Has<AnimatorComponent>(e));
    }

    TEST_CASE("nox.JointAttachment: a joint name and an offset, reachable through Get<T>") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);

        const ComponentInfo* info = registry.Find("nox.JointAttachment");
        REQUIRE(info != nullptr);
        CHECK(info->id == ComponentID<JointAttachmentComponent>());
        CHECK(info->size == sizeof(JointAttachmentDesc));
        REQUIRE(info->fieldCount == 3);
        CHECK(FindField(*info, "joint")->type == FieldType::FixedString);
        CHECK((FindField(*info, "rotation")->flags & FieldFlags::Angle) != 0);

        const EntityID e = scene.CreateEntity("Sword");
        REQUIRE(scene.Add<JointAttachmentComponent>(e) != nullptr);
        CHECK(scene.Get<JointAttachmentComponent>(e)->joint[0] == '\0');
    }

    TEST_CASE("Every engine component is now registered, in table order") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        // + nox.CharacterController, nox.ThirdPersonCamera (Phase 29), nox.Animator, nox.JointAttachment (Skeletal animation),
        // nox.Trigger (Physics triggers and a first attack)
        CHECK(scene.RegisterComponents(registry) == 14);

        const EntityID e = scene.CreateEntity("Everything");
        const RigidBodyDesc body;
        const CameraDesc    camera;
        scene.SetDebugShowcase(e, true);
        scene.SetCamera(e, &camera);
        scene.SetRigidBody(e, &body);
        scene.SetMaterial(e, {0x9e27c1d0a3b84f11ull, 0x8a2f6c5e7d103b49ull});
        scene.SetMesh(e, {0x50f43bc6afc345a2ull, 0xb14d19633300de37ull});

        const char* expected[] = {"nox.Transform", "nox.Mesh",   "nox.Material",
                                  "nox.RigidBody", "nox.Camera", "nox.DebugShowcase"};
        ComponentTypeID types[8] = {};
        REQUIRE(scene.GetComponentTypes(e, types, 8) == 6);
        for (uint32_t i = 0; i < 6; ++i) {
            CAPTURE(expected[i]);
            CHECK(types[i] == HashComponentName(expected[i]));
            CHECK(registry.IsOwnedBy(types[i], ComponentOwner::Engine));
        }
    }

    TEST_CASE("The native table fills itself from the component headers, sorted by order") {
        // Each NOX_ENGINE_COMPONENT registers itself (components/*.hpp); the
        // order numbers, not file or link order, decide the sequence
        const std::span<const NativeComponent> natives = NativeComponents();
        REQUIRE(natives.size() == 14);
        for (size_t i = 1; i < natives.size(); ++i) CHECK(natives[i - 1].order < natives[i].order);

        CHECK(natives[0].id == HashComponentName("nox.Transform"));
        CHECK(natives[0].order == 10);
        CHECK(natives[4].id == HashComponentName("nox.Trigger"));             // order 42
        CHECK(natives[5].id == HashComponentName("nox.CharacterController")); // order 45
        CHECK(natives[6].id == HashComponentName("nox.Animator"));            // order 47
        CHECK(natives[7].id == HashComponentName("nox.JointAttachment"));     // order 48
        CHECK(natives[9].id == HashComponentName("nox.ThirdPersonCamera"));   // order 55
        CHECK(natives[10].id == HashComponentName("nox.DebugShowcase"));      // order 60
        CHECK(natives[11].id == HashComponentName("nox.DirectionalLight"));   // order 70
        CHECK(natives[12].id == HashComponentName("nox.PointLight"));         // order 71
        CHECK(natives[13].id == HashComponentName("nox.Environment"));        // order 72

        // Required = can't be removed; the others can
        SceneManager scene;
        const EntityID e = scene.CreateEntity("E");
        scene.SetMesh(e, {0x50f43bc6afc345a2ull, 0xb14d19633300de37ull});
        CHECK_FALSE(scene.RemoveComponent(e, HashComponentName("nox.Transform")));
        CHECK(scene.RemoveComponent(e, HashComponentName("nox.Mesh")));
    }
}