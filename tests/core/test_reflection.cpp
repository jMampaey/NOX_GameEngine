#include <doctest/doctest.h>
#include "component_registry.hpp"

#include <cstddef>
#include <cstring>

// Test components live in their own namespace: the NOX_ macros must work
// outside the global namespace (game components will use one).
namespace reflection_test {

    enum class TestShape : uint8_t { Box, Sphere, Capsule };
    NOX_REFLECT_ENUM(TestShape, "Box", "Sphere", "Capsule")

    struct TestBasic {
        bool      flag  = true;
        int32_t   count = -3;
        uint32_t  mask  = 7;
        float     speed = 2.5f;
        vec3      dir   = vec3(0.f, 1.f, 0.f);
        vec4      tint  = vec4(1.f, 0.5f, 0.25f, 1.f);
        AssetID   mesh;
        TestShape shape = TestShape::Sphere;
        char      label[16] = "hello";
    };
    NOX_COMPONENT(TestBasic, "test.Basic", flag, count, mask, speed, dir, tint, mesh, shape, label)

    struct TestMeta {
        float     fov    = 60.f;
        float     nearZ  = 0.1f;
        float     farZ   = 1000.f;
        uint32_t  colour = 0xFFFFFFFF;
        AssetID   mesh;
        TestShape shape  = TestShape::Box;
        float     radius = 0.5f;
        int32_t   secret = 0;
    };
    NOX_COMPONENT(TestMeta, "test.Meta", fov, nearZ, farZ, colour, mesh, shape, radius, secret)

    NOX_META(TestMeta) {
        r.Meta(&TestMeta::fov).Range(1.f, 179.f).Angle().Tooltip("Vertical field of view");
        r.Meta(&TestMeta::colour).Color().ReadOnly();
        r.Meta(&TestMeta::mesh).Asset(AssetType::Mesh);
        r.Meta(&TestMeta::radius).VisibleIf([](const TestMeta& m) { return m.shape != TestShape::Box; });
        r.Meta(&TestMeta::secret).Hidden();
        r.Validate([](const TestMeta& m, ValidationError& e) {
            if (m.farZ <= m.nearZ) {
                e.Set("far must be greater than near");
                return false;
            }
            return true;
        });
    }

    // A material reference: an AssetID of type Material (Phase 19; until then
    // a uint32_t MaterialHandle marked .Material())
    struct TestMaterialRef {
        AssetID  material = INVALID_ASSET;
        uint32_t tint     = 0xFFFFFFFF;
    };
    NOX_COMPONENT(TestMaterialRef, "test.MaterialRef", material, tint)
    NOX_META(TestMaterialRef) {
        r.Meta(&TestMaterialRef::material).Asset(AssetType::Material);
        r.Meta(&TestMaterialRef::tint).Color();
    }

    struct TestTag {};
    NOX_TAG_COMPONENT(TestTag, "test.Tag")

    struct TestWide {
        float f0 = 0.f;
        float f1 = 1.f;
        float f2 = 2.f;
        float f3 = 3.f;
        float f4 = 4.f;
        float f5 = 5.f;
        float f6 = 6.f;
        float f7 = 7.f;
        float f8 = 8.f;
        float f9 = 9.f;
        float f10 = 10.f;
        float f11 = 11.f;
        float f12 = 12.f;
        float f13 = 13.f;
        float f14 = 14.f;
        float f15 = 15.f;
        float f16 = 16.f;
        float f17 = 17.f;
        float f18 = 18.f;
        float f19 = 19.f;
        float f20 = 20.f;
        float f21 = 21.f;
        float f22 = 22.f;
        float f23 = 23.f;
        float f24 = 24.f;
        float f25 = 25.f;
        float f26 = 26.f;
        float f27 = 27.f;
        float f28 = 28.f;
        float f29 = 29.f;
        float f30 = 30.f;
        float f31 = 31.f;
    };
    NOX_COMPONENT(TestWide, "test.Wide", f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27, f28, f29, f30, f31)

    // Invalid on purpose: Range() on a bool. Must fail to build, alone.
    struct TestBadMeta {
        bool enabled = false;
    };
    NOX_COMPONENT(TestBadMeta, "test.BadMeta", enabled)
    NOX_META(TestBadMeta) {
        r.Meta(&TestBadMeta::enabled).Range(0.f, 1.f);
    }

    // Invalid on purpose: metadata for a field NOX_COMPONENT doesn't list
    struct TestUnlisted {
        float listed   = 0.f;
        float unlisted = 0.f;
    };
    NOX_COMPONENT(TestUnlisted, "test.Unlisted", listed)
    NOX_META(TestUnlisted) {
        r.Meta(&TestUnlisted::unlisted).Tooltip("not listed");
    }

} // namespace reflection_test

using namespace reflection_test;

namespace {

    // A hand-built description, for registry tests that need odd names or ids
    void ConstructNothing(void*) {}

    ComponentInfo MakeInfo(const char* name, const ComponentTypeID id) {
        ComponentInfo info;
        info.name      = name;
        info.id        = id;
        info.size      = 4;
        info.alignment = 4;
        info.construct = &ConstructNothing;
        return info;
    }

    ComponentInfo MakeInfo(const char* name) {
        return MakeInfo(name, HashComponentName(name));
    }

    const ComponentInfo* Build(const ComponentInfo* (*build)(ValidationError&)) {
        ValidationError error;
        const ComponentInfo* info = build(error);
        REQUIRE(info != nullptr);
        CHECK_FALSE(error.HasError());
        return info;
    }

} // namespace

// ── Identity ───────────────────────────────────────────────────────────────

TEST_SUITE("Reflection") {
    TEST_CASE("HashComponentName is FNV-1a 64 and usable at compile time") {
        static_assert(HashComponentName("a") == 0xaf63dc4c8601ec8cull);
        static_assert(HashComponentName("test.Basic") != HashComponentName("test.Meta"));
        static_assert(ComponentID<TestBasic>() == HashComponentName("test.Basic"));
        CHECK(HashComponentName(nullptr) == INVALID_COMPONENT_TYPE);
        CHECK(std::strcmp(ComponentName<TestBasic>(), "test.Basic") == 0);
    }

    // ── NOX_COMPONENT ──────────────────────────────────────────────────────

    TEST_CASE("NOX_COMPONENT lists fields in order with names, types, offsets and sizes") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestBasic>);

        CHECK(std::strcmp(info->name, "test.Basic") == 0);
        CHECK(info->id == ComponentID<TestBasic>());
        CHECK(info->size == sizeof(TestBasic));
        CHECK(info->alignment == alignof(TestBasic));
        REQUIRE(info->fieldCount == 9);

        struct Expected {
            const char* name;
            FieldType   type;
            size_t      offset;
            size_t      size;
        };
        const Expected expected[] = {
            {"flag",  FieldType::Bool,        offsetof(TestBasic, flag),  sizeof(bool)},
            {"count", FieldType::Int32,       offsetof(TestBasic, count), sizeof(int32_t)},
            {"mask",  FieldType::UInt32,      offsetof(TestBasic, mask),  sizeof(uint32_t)},
            {"speed", FieldType::Float,       offsetof(TestBasic, speed), sizeof(float)},
            {"dir",   FieldType::Vec3,        offsetof(TestBasic, dir),   sizeof(vec3)},
            {"tint",  FieldType::Vec4,        offsetof(TestBasic, tint),  sizeof(vec4)},
            {"mesh",  FieldType::AssetID,     offsetof(TestBasic, mesh),  sizeof(AssetID)},
            {"shape", FieldType::Enum,        offsetof(TestBasic, shape), sizeof(TestShape)},
            {"label", FieldType::FixedString, offsetof(TestBasic, label), 16},
        };
        for (uint32_t i = 0; i < info->fieldCount; ++i) {
            CAPTURE(i);
            const FieldInfo& field = info->fields[i];
            CHECK(std::strcmp(field.name, expected[i].name) == 0);
            CHECK(field.type == expected[i].type);
            CHECK(field.offset == expected[i].offset);
            CHECK(field.size == expected[i].size);
            CHECK(field.flags == FieldFlags::None);
            CHECK_FALSE(field.hasRange);
            CHECK(IsFieldActive(field, nullptr));
        }
    }

    TEST_CASE("Enum fields carry their names, count and size") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestBasic>);
        const FieldInfo* shape = FindField(*info, "shape");
        REQUIRE(shape != nullptr);
        REQUIRE(shape->enumInfo != nullptr);
        CHECK(shape->enumInfo->count == 3);
        CHECK(shape->enumInfo->size == 1);
        CHECK(std::strcmp(shape->enumInfo->names[0], "Box") == 0);
        CHECK(std::strcmp(shape->enumInfo->names[2], "Capsule") == 0);

        CHECK(FindField(*info, "flag")->enumInfo == nullptr);
    }

    TEST_CASE("construct writes the default value") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestBasic>);

        alignas(TestBasic) unsigned char buffer[sizeof(TestBasic)];
        std::memset(buffer, 0xCD, sizeof(buffer));
        info->construct(buffer);

        const auto* value = reinterpret_cast<const TestBasic*>(buffer);
        CHECK(value->flag);
        CHECK(value->count == -3);
        CHECK(value->speed == 2.5f);
        CHECK(value->dir.y == 1.f);
        CHECK(value->shape == TestShape::Sphere);
        CHECK(std::strcmp(value->label, "hello") == 0);
        CHECK_FALSE(value->mesh.IsValid());
    }

    TEST_CASE("FieldPtr reads and writes through the offset") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestBasic>);
        TestBasic value;

        *static_cast<float*>(FieldPtr(*FindField(*info, "speed"), &value)) = 9.f;
        CHECK(value.speed == 9.f);

        const TestBasic& constValue = value;
        const auto* dir = static_cast<const vec3*>(FieldPtr(*FindField(*info, "dir"), &constValue));
        CHECK(dir->y == 1.f);
    }

    TEST_CASE("A tag component has no fields") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestTag>);
        CHECK(info->fieldCount == 0);
        CHECK(std::strcmp(info->name, "test.Tag") == 0);
    }

    TEST_CASE("NOX_COMPONENT handles the 32-field maximum") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestWide>);
        REQUIRE(info->fieldCount == kMaxComponentFields);
        CHECK(std::strcmp(info->fields[0].name, "f0") == 0);
        CHECK(std::strcmp(info->fields[31].name, "f31") == 0);
        CHECK(info->fields[31].offset == offsetof(TestWide, f31));
    }

    TEST_CASE("FindField returns nullptr for an unknown name") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestBasic>);
        CHECK(FindField(*info, "nope") == nullptr);
        CHECK(FindField(*info, nullptr) == nullptr);
    }

    // ── NOX_META ───────────────────────────────────────────────────────────

    TEST_CASE("NOX_META attaches to the right field and leaves the others alone") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestMeta>);

        const FieldInfo* fov = FindField(*info, "fov");
        REQUIRE(fov != nullptr);
        CHECK(fov->hasRange);
        CHECK(fov->rangeMin == 1.f);
        CHECK(fov->rangeMax == 179.f);
        CHECK((fov->flags & FieldFlags::Angle) != 0);
        CHECK(std::strcmp(fov->tooltip, "Vertical field of view") == 0);

        const FieldInfo* colour = FindField(*info, "colour");
        CHECK(colour->flags == (FieldFlags::Color | FieldFlags::ReadOnly));

        const FieldInfo* mesh = FindField(*info, "mesh");
        CHECK(mesh->hasAssetType);
        CHECK(mesh->assetType == AssetType::Mesh);

        CHECK(FindField(*info, "secret")->flags == FieldFlags::Hidden);

        // Untouched neighbours of fov
        const FieldInfo* nearZ = FindField(*info, "nearZ");
        CHECK_FALSE(nearZ->hasRange);
        CHECK(nearZ->flags == FieldFlags::None);
        CHECK(nearZ->tooltip == nullptr);
        CHECK_FALSE(FindField(*info, "farZ")->hasRange);
    }

    TEST_CASE("VisibleIf follows the component's current values") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestMeta>);
        const FieldInfo* radius = FindField(*info, "radius");
        REQUIRE(radius != nullptr);

        TestMeta value;
        value.shape = TestShape::Box;
        CHECK_FALSE(IsFieldActive(*radius, &value));
        value.shape = TestShape::Sphere;
        CHECK(IsFieldActive(*radius, &value));

        // Fields without a condition are always active
        CHECK(IsFieldActive(*FindField(*info, "fov"), &value));
    }

    TEST_CASE("Validate accepts good values and reports bad ones") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestMeta>);

        TestMeta good;
        ValidationError error;
        CHECK(ValidateComponent(*info, &good, error));
        CHECK_FALSE(error.HasError());

        TestMeta bad;
        bad.farZ = 0.01f;
        CHECK_FALSE(ValidateComponent(*info, &bad, error));
        CHECK(std::strcmp(error.message, "far must be greater than near") == 0);

        // No Validate callback means always valid
        const ComponentInfo* basic = Build(&BuildComponentInfo<TestBasic>);
        TestBasic anything;
        ValidationError none;
        CHECK(ValidateComponent(*basic, &anything, none));
    }

    TEST_CASE("Metadata of the wrong kind fails the build and names the field") {
        ValidationError error;
        CHECK(BuildComponentInfo<TestBadMeta>(error) == nullptr);
        CHECK(std::strstr(error.message, "enabled") != nullptr);
        CHECK(std::strstr(error.message, "Range()") != nullptr);
    }

    TEST_CASE("A material reference is an AssetID field of asset type Material") {
        const ComponentInfo* info = Build(&BuildComponentInfo<TestMaterialRef>);
        CHECK(FindField(*info, "material")->type == FieldType::AssetID);
        CHECK(FindField(*info, "material")->assetType == AssetType::Material);
        CHECK(FindField(*info, "material")->flags == FieldFlags::None);
        CHECK(FindField(*info, "tint")->flags == FieldFlags::Color);

        // Asset() on anything but an AssetID is a build error (same path as Range() on a bool)
        FieldInfo floatField;
        floatField.name = "speed";
        floatField.type = FieldType::Float;
        ValidationError error;
        FieldMeta<TestBasic>(&floatField, &error).Asset(AssetType::Material);
        CHECK(std::strstr(error.message, "Asset()") != nullptr);
    }

    TEST_CASE("Metadata for an unlisted field fails the build") {
        ValidationError error;
        CHECK(BuildComponentInfo<TestUnlisted>(error) == nullptr);
        CHECK(std::strstr(error.message, "not listed") != nullptr);
    }

    TEST_CASE("Rebuilding a description gives the same result") {
        const ComponentInfo* first = Build(&BuildComponentInfo<TestMeta>);
        const uint32_t count = first->fieldCount;
        const ComponentInfo* second = Build(&BuildComponentInfo<TestMeta>);
        CHECK(first == second);
        CHECK(second->fieldCount == count);
        CHECK(FindField(*second, "fov")->hasRange);
    }

    TEST_CASE("ValidationError truncates long messages safely") {
        char longText[400];
        std::memset(longText, 'x', sizeof(longText) - 1);
        longText[sizeof(longText) - 1] = '\0';

        ValidationError error;
        error.Set(longText);
        CHECK(std::strlen(error.message) == ValidationError::kSize - 1);
        error.Set(nullptr);
        CHECK_FALSE(error.HasError());
    }
}

// ── ComponentRegistry ──────────────────────────────────────────────────────

TEST_SUITE("ComponentRegistry") {
    TEST_CASE("Registered components are found by id, name and type") {
        ComponentRegistry registry;
        const ComponentInfo* info = Build(&BuildComponentInfo<TestBasic>);

        CHECK(registry.Register(info, ComponentOwner::Engine) == RegisterResult::Ok);
        CHECK(registry.Count() == 1);
        CHECK(registry.Find(ComponentID<TestBasic>()) == info);
        CHECK(registry.Find("test.Basic") == info);
        CHECK(registry.Find<TestBasic>() == info);

        CHECK(registry.Find("test.Missing") == nullptr);
        CHECK(registry.Find(nullptr) == nullptr);
        CHECK(registry.Find(INVALID_COMPONENT_TYPE) == nullptr);
    }

    TEST_CASE("Registering the same name twice is rejected") {
        ComponentRegistry registry;
        const ComponentInfo a = MakeInfo("test.Same");
        const ComponentInfo b = MakeInfo("test.Same");

        CHECK(registry.Register(&a, ComponentOwner::Engine) == RegisterResult::Ok);
        CHECK(registry.Register(&b, ComponentOwner::Game) == RegisterResult::DuplicateName);
        CHECK(registry.Count() == 1);
        CHECK(registry.Find("test.Same") == &a);
    }

    TEST_CASE("A different name with the same id is a hash collision") {
        ComponentRegistry registry;
        const ComponentInfo a = MakeInfo("test.First");
        const ComponentInfo b = MakeInfo("test.Second", a.id);  // forced collision

        CHECK(registry.Register(&a, ComponentOwner::Engine) == RegisterResult::Ok);
        CHECK(registry.Register(&b, ComponentOwner::Engine) == RegisterResult::HashCollision);
        CHECK(registry.Count() == 1);
    }

    TEST_CASE("Invalid descriptions are rejected") {
        ComponentRegistry registry;
        CHECK(registry.Register(nullptr, ComponentOwner::Engine) == RegisterResult::InvalidInfo);

        ComponentInfo noConstruct = MakeInfo("test.NoConstruct");
        noConstruct.construct = nullptr;
        CHECK(registry.Register(&noConstruct, ComponentOwner::Engine) == RegisterResult::InvalidInfo);

        ComponentInfo noFields = MakeInfo("test.NoFields");
        noFields.fieldCount = 2;
        CHECK(registry.Register(&noFields, ComponentOwner::Engine) == RegisterResult::InvalidInfo);

        const ComponentInfo wrongId = MakeInfo("test.WrongId", 12345);
        CHECK(registry.Register(&wrongId, ComponentOwner::Engine) == RegisterResult::InvalidInfo);

        const ComponentInfo noName = MakeInfo(nullptr, 1);
        CHECK(registry.Register(&noName, ComponentOwner::Engine) == RegisterResult::InvalidName);

        const ComponentInfo empty = MakeInfo("");
        CHECK(registry.Register(&empty, ComponentOwner::Engine) == RegisterResult::InvalidName);

        const ComponentInfo spaces = MakeInfo("test.Has Space");
        CHECK(registry.Register(&spaces, ComponentOwner::Engine) == RegisterResult::InvalidName);

        CHECK(registry.Count() == 0);
    }

    TEST_CASE("Iteration follows registration order, also after Unregister") {
        ComponentRegistry registry;
        const ComponentInfo a = MakeInfo("test.A");
        const ComponentInfo b = MakeInfo("test.B");
        const ComponentInfo c = MakeInfo("test.C");
        registry.Register(&a, ComponentOwner::Engine);
        registry.Register(&b, ComponentOwner::Game);
        registry.Register(&c, ComponentOwner::Engine);

        REQUIRE(registry.Count() == 3);
        CHECK(registry.At(0) == &a);
        CHECK(registry.At(1) == &b);
        CHECK(registry.At(2) == &c);
        CHECK(registry.OwnerAt(1) == ComponentOwner::Game);
        CHECK(registry.At(3) == nullptr);

        CHECK(registry.Unregister(b.id));
        REQUIRE(registry.Count() == 2);
        CHECK(registry.At(0) == &a);
        CHECK(registry.At(1) == &c);
        CHECK(registry.Find("test.B") == nullptr);

        CHECK_FALSE(registry.Unregister(b.id));
    }

    TEST_CASE("A component can be registered again after Unregister") {
        ComponentRegistry registry;
        const ComponentInfo a = MakeInfo("test.Again");
        CHECK(registry.Register(&a, ComponentOwner::Game) == RegisterResult::Ok);
        CHECK(registry.Unregister(a.id));
        CHECK(registry.Register(&a, ComponentOwner::Game) == RegisterResult::Ok);
        CHECK(registry.Count() == 1);
    }

    TEST_CASE("UnregisterAllOwnedBy removes only that owner and keeps order") {
        ComponentRegistry registry;
        const ComponentInfo e1 = MakeInfo("nox.One");
        const ComponentInfo g1 = MakeInfo("game.One");
        const ComponentInfo e2 = MakeInfo("nox.Two");
        const ComponentInfo g2 = MakeInfo("game.Two");
        registry.Register(&e1, ComponentOwner::Engine);
        registry.Register(&g1, ComponentOwner::Game);
        registry.Register(&e2, ComponentOwner::Engine);
        registry.Register(&g2, ComponentOwner::Game);

        CHECK(registry.UnregisterAllOwnedBy(ComponentOwner::Game) == 2);
        REQUIRE(registry.Count() == 2);
        CHECK(registry.At(0) == &e1);
        CHECK(registry.At(1) == &e2);
        CHECK(registry.Find("game.One") == nullptr);

        CHECK(registry.UnregisterAllOwnedBy(ComponentOwner::Game) == 0);
    }

    TEST_CASE("The registry reports Full at capacity") {
        ComponentRegistry registry;
        static char names[ComponentRegistry::kCapacity + 1][16];
        static ComponentInfo infos[ComponentRegistry::kCapacity + 1];

        for (uint32_t i = 0; i <= ComponentRegistry::kCapacity; ++i) {
            // "test.c000" .. "test.c256"
            std::memcpy(names[i], "test.c", 6);
            names[i][6] = static_cast<char>('0' + i / 100);
            names[i][7] = static_cast<char>('0' + i / 10 % 10);
            names[i][8] = static_cast<char>('0' + i % 10);
            names[i][9] = '\0';
            infos[i] = MakeInfo(names[i]);
        }
        for (uint32_t i = 0; i < ComponentRegistry::kCapacity; ++i) {
            REQUIRE(registry.Register(&infos[i], ComponentOwner::Engine) == RegisterResult::Ok);
        }
        CHECK(registry.Register(&infos[ComponentRegistry::kCapacity], ComponentOwner::Engine) == RegisterResult::Full);
        CHECK(registry.Count() == ComponentRegistry::kCapacity);
    }

    TEST_CASE("Clear removes everything") {
        ComponentRegistry registry;
        const ComponentInfo a = MakeInfo("test.Clear");
        registry.Register(&a, ComponentOwner::Engine);
        registry.Clear();
        CHECK(registry.Count() == 0);
        CHECK(registry.Find("test.Clear") == nullptr);
    }

    TEST_CASE("ToString covers every result") {
        CHECK(std::strcmp(ToString(RegisterResult::Ok), "ok") == 0);
        CHECK(std::strlen(ToString(RegisterResult::InvalidInfo)) > 0);
        CHECK(std::strlen(ToString(RegisterResult::InvalidName)) > 0);
        CHECK(std::strlen(ToString(RegisterResult::DuplicateName)) > 0);
        CHECK(std::strlen(ToString(RegisterResult::HashCollision)) > 0);
        CHECK(std::strlen(ToString(RegisterResult::Full)) > 0);
    }

    // ── RegisterAllComponents ──────────────────────────────────────────────
    // This test executable's local list holds every NOX_COMPONENT above —
    // four valid ones and two broken on purpose (TestBadMeta, TestUnlisted) —
    // plus whatever else engine.tests links (engine.scene.objects declares the
    // nox.* engine components, Phase 17 Step 5). So these tests look up their
    // own components by name and never count the whole list.

    TEST_CASE("RegisterAllComponents registers the valid ones and skips the broken ones") {
        ComponentRegistry registry;
        const RegisterAllResult result = RegisterAllComponents(registry, ComponentOwner::Game);

        CHECK(result.registered >= 4);
        CHECK(result.failed == 2); // only the two broken ones fail
        CHECK(registry.Find<TestBasic>() != nullptr);
        CHECK(registry.Find<TestMeta>() != nullptr);
        CHECK(registry.Find<TestTag>() != nullptr);
        CHECK(registry.Find<TestWide>() != nullptr);
        CHECK(registry.Find("test.BadMeta") == nullptr);
        CHECK(registry.Find("test.Unlisted") == nullptr);
        CHECK(registry.OwnerAt(0) == ComponentOwner::Game);
        CHECK(registry.Count() == result.registered);
    }

    TEST_CASE("RegisterAllComponents works again after UnregisterAllOwnedBy (reload path)") {
        ComponentRegistry registry;
        const RegisterAllResult first = RegisterAllComponents(registry, ComponentOwner::Game);
        CHECK(registry.UnregisterAllOwnedBy(ComponentOwner::Game) == first.registered);
        CHECK(registry.Count() == 0);

        const RegisterAllResult again = RegisterAllComponents(registry, ComponentOwner::Game);
        CHECK(again.registered == first.registered);
        CHECK(registry.Count() == first.registered);
        CHECK(FindField(*registry.Find<TestMeta>(), "fov")->hasRange);
    }

    TEST_CASE("RegisterAllComponents twice reports duplicates, keeps the first") {
        ComponentRegistry registry;
        const RegisterAllResult first  = RegisterAllComponents(registry, ComponentOwner::Engine);
        const RegisterAllResult second = RegisterAllComponents(registry, ComponentOwner::Engine);
        CHECK(second.registered == 0);
        CHECK(registry.Count() == first.registered);
    }
}