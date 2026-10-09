#pragma once

#include "asset_id.hpp"
#include "entity_uuid.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>

// ── reflection.hpp ─────────────────────────────────────────────────────────
//
// Runtime description of components (Phase 17, Step 1). A component is a
// plain struct plus one macro that lists its fields once:
//
//     struct Health {
//         float current = 100.f;
//         float max     = 100.f;
//         bool  invulnerable = false;
//     };
//     NOX_COMPONENT(Health, "game.Health", current, max, invulnerable)
//
// Optional metadata, only where a component needs it. Fields are referenced
// by member pointer, never listed a second time:
//
//     NOX_META(Health) {
//         r.Meta(&Health::current).Range(0.f, 100000.f);
//         r.Meta(&Health::max).Range(1.f, 100000.f).Tooltip("Maximum hit points");
//         r.Validate([](const Health& h, ValidationError& e) {
//             if (h.current > h.max) { e.Set("current must not exceed max"); return false; }
//             return true;
//         });
//     }
//
// Enums are reflected by name; values must be 0..N-1 in declaration order:
//
//     enum class ShapeType : uint32_t { Box, Sphere, Capsule };
//     NOX_REFLECT_ENUM(ShapeType, "Box", "Sphere", "Capsule")
//
// A component without fields: NOX_TAG_COMPONENT(DebugShowcase, "nox.DebugShowcase")
//
// A component whose name is declared elsewhere (next to the struct in a
// shared header, so code that can't see the field list can still use
// Get<T> — Phase 29): NOX_COMPONENT_FIELDS(Type, field, ...) after
//     constexpr const char* NoxComponentName(const Type*) { return "nox.Name"; }
//
// ── Rules ──────────────────────────────────────────────────────────────────
//   - Use the macros at namespace scope, in the SAME namespace as the type,
//     with the type's unqualified name (the name is pasted into identifiers).
//     They may go in a header: everything they define is inline.
//   - Components are plain data: trivially copyable, trivially destructible,
//     default-constructible. Default member initialisers are the defaults.
//   - Field types: bool, int32_t, uint32_t, float, vec3, vec4, AssetID,
//     EntityUUID (EntityRef, Phase 29), char[N] (FixedString) and enums with
//     NOX_REFLECT_ENUM. Anything else is
//     a static_assert. At most kMaxComponentFields (32) fields.
//   - The name string is the save-file key and the source of the
//     ComponentTypeID. Never derive it from the C++ type name, never change it
//     for a component that has been saved.
//
// ── How registration works ─────────────────────────────────────────────────
// NOX_COMPONENT / NOX_META add an entry to a list that is LOCAL TO THE DLL
// (GetLocalComponentList is an inline function with a static, and it is never
// exported, so each DLL and executable has its own). Nothing touches the
// engine during static initialisation. Each DLL later calls
// RegisterAllComponents (component_registry.hpp) once, explicitly — the game
// from GameModule::Init — which builds every ComponentInfo and registers it.
//
// The ComponentInfo, its FieldInfo array, the name strings and the function
// pointers all live in the DLL that declared the component. The registry
// only borrows them, so a DLL must unregister its components before it is
// unloaded (Phase 17, Step 6).

// ── Identity ───────────────────────────────────────────────────────────────

using ComponentTypeID = uint64_t;
constexpr ComponentTypeID INVALID_COMPONENT_TYPE = 0;

// FNV-1a 64 of the component name. Never returns INVALID_COMPONENT_TYPE.
constexpr ComponentTypeID HashComponentName(const char* name) {
    if (name == nullptr) return INVALID_COMPONENT_TYPE;
    uint64_t hash = 14695981039346656037ull;
    for (; *name != '\0'; ++name) {
        hash ^= static_cast<uint8_t>(*name);
        hash *= 1099511628211ull;
    }
    return hash == INVALID_COMPONENT_TYPE ? 1 : hash;
}

// ── Field description ──────────────────────────────────────────────────────

enum class FieldType : uint8_t {
    Bool,
    Int32,
    UInt32,
    Float,
    Vec3,
    Vec4,
    AssetID,
    Enum,
    FixedString,   // char[N], always NUL-terminated; FieldInfo::size is N
    EntityRef,     // EntityUUID: another entity of the same scene (Phase 29). Saved as its
                   // UUID string or null; resolve with IScene::FindEntityByUUID
};

namespace FieldFlags {
    constexpr uint32_t None      = 0;
    constexpr uint32_t Hidden    = 1u << 0;  // not drawn by the Inspector, still saved
    constexpr uint32_t ReadOnly  = 1u << 1;  // drawn but not editable
    constexpr uint32_t Angle     = 1u << 2;  // Float / Vec3, stored and shown in degrees
    constexpr uint32_t Color     = 1u << 3;  // UInt32 as packed RGBA8, or Vec4 as RGBA
    // 1u << 4 was Material (a MaterialHandle saved as a table index) until
    // Phase 19 made materials assets: material fields are AssetID + Asset(Material)
    constexpr uint32_t Transient = 1u << 5;  // runtime state (Phase 29): never written to scene or
                                             // settings files, kept by the hot-reload snapshot.
                                             // Always set together with Hidden.
}

struct EnumInfo {
    const char* const* names = nullptr;  // names[value], value 0..count-1
    uint32_t           count = 0;
    uint32_t           size  = 0;        // sizeof the enum: 1, 2 or 4
};

// Error text from a Validate callback or from building a ComponentInfo.
struct ValidationError {
    static constexpr uint32_t kSize = 160;
    char message[kSize] = {};

    void Set(const char* text) {
        uint32_t i = 0;
        if (text != nullptr) {
            for (; i + 1 < kSize && text[i] != '\0'; ++i) message[i] = text[i];
        }
        message[i] = '\0';
    }

    [[nodiscard]] bool HasError() const { return message[0] != '\0'; }
};

// Typed callbacks are stored type-erased: the user's function pointer as a
// RawFn plus a per-type thunk that casts it back. Converting a function
// pointer to another function-pointer type and back is well defined.
using RawFn = void (*)();

struct FieldInfo {
    const char*     name         = nullptr;
    FieldType       type         = FieldType::Bool;
    uint32_t        offset       = 0;
    uint32_t        size         = 0;
    uint32_t        flags        = FieldFlags::None;
    bool            hasRange     = false;
    float           rangeMin     = 0.f;   // Int32 / UInt32 / Float / Vec3 / Vec4 (per component)
    float           rangeMax     = 0.f;
    bool            hasAssetType = false;
    AssetType       assetType    = AssetType::Mesh;
    const char*     tooltip      = nullptr;
    const EnumInfo* enumInfo     = nullptr;  // FieldType::Enum only

    bool (*activeThunk)(RawFn fn, const void* component) = nullptr;
    RawFn activeFn = nullptr;
};

// False when the field's VisibleIf condition fails for this component's
// current values: the Inspector hides it and the serializer skips it.
// (FieldFlags::Hidden is different: Inspector only, always saved.)
inline bool IsFieldActive(const FieldInfo& field, const void* component) {
    return field.activeThunk == nullptr || field.activeThunk(field.activeFn, component);
}

inline void* FieldPtr(const FieldInfo& field, void* component) {
    return static_cast<unsigned char*>(component) + field.offset;
}

inline const void* FieldPtr(const FieldInfo& field, const void* component) {
    return static_cast<const unsigned char*>(component) + field.offset;
}

// ── Component description ──────────────────────────────────────────────────

constexpr uint32_t kMaxComponentFields = 32;

struct ComponentInfo {
    const char*      name       = nullptr;
    ComponentTypeID  id         = INVALID_COMPONENT_TYPE;
    uint32_t         size       = 0;
    uint32_t         alignment  = 0;
    const FieldInfo* fields     = nullptr;
    uint32_t         fieldCount = 0;

    // Placement-constructs the default value (T{}) at dst
    void (*construct)(void* dst) = nullptr;

    bool (*validateThunk)(RawFn fn, const void* component, ValidationError& error) = nullptr;
    RawFn validateFn = nullptr;
};

// Runs the component's Validate callback, if it has one.
inline bool ValidateComponent(const ComponentInfo& info, const void* component, ValidationError& error) {
    return info.validateThunk == nullptr || info.validateThunk(info.validateFn, component, error);
}

inline const FieldInfo* FindField(const ComponentInfo& info, const char* name) {
    if (name == nullptr) return nullptr;
    for (uint32_t i = 0; i < info.fieldCount; ++i) {
        if (std::strcmp(info.fields[i].name, name) == 0) return &info.fields[i];
    }
    return nullptr;
}

// ── Compile-time access ────────────────────────────────────────────────────
// NoxComponentName is defined by NOX_COMPONENT next to the type and found by
// argument-dependent lookup, which is what lets the macro live in any namespace.

template <typename T>
constexpr const char* ComponentName() {
    return NoxComponentName(static_cast<const T*>(nullptr));
}

template <typename T>
constexpr ComponentTypeID ComponentID() {
    return HashComponentName(ComponentName<T>());
}

// ═══════════════════════════════════════════════════════════════════════════
// Implementation details used by the macros
// ═══════════════════════════════════════════════════════════════════════════

namespace reflection_detail {

template <typename M, typename Enable = void>
struct FieldTraits {
    static constexpr bool kSupported = false;
};

#define NOX_REFLECTION_SIMPLE_FIELD(CppType, Tag)                     \
    template <>                                                       \
    struct FieldTraits<CppType, void> {                               \
        static constexpr bool      kSupported = true;                 \
        static constexpr FieldType kType      = FieldType::Tag;       \
        static const EnumInfo* Enum() { return nullptr; }             \
    };

NOX_REFLECTION_SIMPLE_FIELD(bool,     Bool)
NOX_REFLECTION_SIMPLE_FIELD(int32_t,  Int32)
NOX_REFLECTION_SIMPLE_FIELD(uint32_t, UInt32)
NOX_REFLECTION_SIMPLE_FIELD(float,    Float)
NOX_REFLECTION_SIMPLE_FIELD(vec3,     Vec3)
NOX_REFLECTION_SIMPLE_FIELD(vec4,     Vec4)
NOX_REFLECTION_SIMPLE_FIELD(::AssetID, AssetID)
NOX_REFLECTION_SIMPLE_FIELD(::EntityUUID, EntityRef)

#undef NOX_REFLECTION_SIMPLE_FIELD

template <size_t N>
struct FieldTraits<char[N], void> {
    static constexpr bool      kSupported = true;
    static constexpr FieldType kType      = FieldType::FixedString;
    static const EnumInfo* Enum() { return nullptr; }
};

template <typename E>
struct FieldTraits<E, std::enable_if_t<std::is_enum_v<E>>> {
    static_assert(sizeof(E) == 1 || sizeof(E) == 2 || sizeof(E) == 4,
                  "Reflected enums must be 1, 2 or 4 bytes");
    static constexpr bool      kSupported = true;
    static constexpr FieldType kType      = FieldType::Enum;
    // A compile error here means the enum has no NOX_REFLECT_ENUM
    static const EnumInfo* Enum() { return &NoxEnumInfo(static_cast<const E*>(nullptr)); }
};

// One default-constructed instance per component type, used to measure
// field offsets from member pointers
template <typename T>
const T& Probe() {
    static const T probe{};
    return probe;
}

template <typename T, typename M>
uint32_t FieldOffset(M T::* member) {
    const T& probe = Probe<T>();
    return static_cast<uint32_t>(reinterpret_cast<const unsigned char*>(&(probe.*member)) -
                                 reinterpret_cast<const unsigned char*>(&probe));
}

template <typename T>
bool ActiveThunk(const RawFn fn, const void* component) {
    return reinterpret_cast<bool (*)(const T&)>(fn)(*static_cast<const T*>(component));
}

template <typename T>
bool ValidateThunk(const RawFn fn, const void* component, ValidationError& error) {
    return reinterpret_cast<bool (*)(const T&, ValidationError&)>(fn)(*static_cast<const T*>(component), error);
}

template <typename T>
void Construct(void* dst) {
    ::new (dst) T{};
}

template <typename T>
constexpr void CheckComponentType() {
    static_assert(std::is_trivially_copyable_v<T>, "Components must be trivially copyable (plain data)");
    static_assert(std::is_trivially_destructible_v<T>, "Components must be trivially destructible (plain data)");
    static_assert(std::is_default_constructible_v<T>, "Components must be default-constructible");
}

// Storage for one component's description, per type and per DLL
template <typename T>
struct ComponentStorage {
    static inline FieldInfo     fields[kMaxComponentFields] = {};
    static inline ComponentInfo info                        = {};
};

} // namespace reflection_detail

// ── Builders (what NOX_COMPONENT / NOX_META bodies talk to) ────────────────

template <typename T>
class ComponentFieldList {
public:
    explicit ComponentFieldList(FieldInfo* storage) : m_fields(storage) {}

    template <typename M>
    void Add(const char* name, M T::* member) {
        using Traits = reflection_detail::FieldTraits<M>;
        static_assert(Traits::kSupported,
                      "NOX_COMPONENT: unsupported field type. Supported: bool, int32_t, uint32_t, float, "
                      "vec3, vec4, AssetID, EntityUUID, char[N], and enums with NOX_REFLECT_ENUM");
        if constexpr (Traits::kSupported) {
            if (m_count >= kMaxComponentFields) {
                m_overflow = true;
                return;
            }
            FieldInfo& field = m_fields[m_count++];
            field          = {};
            field.name     = name;
            field.type     = Traits::kType;
            field.offset   = reflection_detail::FieldOffset(member);
            field.size     = static_cast<uint32_t>(sizeof(M));
            field.enumInfo = Traits::Enum();
        }
    }

    [[nodiscard]] uint32_t Count() const { return m_count; }
    [[nodiscard]] bool Overflowed() const { return m_overflow; }

private:
    FieldInfo* m_fields   = nullptr;
    uint32_t   m_count    = 0;
    bool       m_overflow = false;
};

template <typename T>
class FieldMeta {
public:
    FieldMeta(FieldInfo* field, ValidationError* error) : m_field(field), m_error(error) {}

    FieldMeta& Range(const float min, const float max) {
        if (!IsOneOf(FieldType::Int32, FieldType::UInt32, FieldType::Float, FieldType::Vec3, FieldType::Vec4)) {
            return Fail("Range() needs an int32_t, uint32_t, float, vec3 or vec4 field");
        }
        if (min > max) return Fail("Range() min is greater than max");
        m_field->hasRange = true;
        m_field->rangeMin = min;
        m_field->rangeMax = max;
        return *this;
    }

    FieldMeta& Angle() {
        if (!IsOneOf(FieldType::Float, FieldType::Vec3)) return Fail("Angle() needs a float or vec3 field");
        m_field->flags |= FieldFlags::Angle;
        return *this;
    }

    FieldMeta& Color() {
        if (!IsOneOf(FieldType::UInt32, FieldType::Vec4)) return Fail("Color() needs a uint32_t or vec4 field");
        m_field->flags |= FieldFlags::Color;
        return *this;
    }

    FieldMeta& Asset(const AssetType type) {
        if (!IsOneOf(FieldType::AssetID)) return Fail("Asset() needs an AssetID field");
        m_field->hasAssetType = true;
        m_field->assetType    = type;
        return *this;
    }

    FieldMeta& Tooltip(const char* text) {
        m_field->tooltip = text;
        return *this;
    }

    FieldMeta& Hidden() {
        m_field->flags |= FieldFlags::Hidden;
        return *this;
    }

    FieldMeta& ReadOnly() {
        m_field->flags |= FieldFlags::ReadOnly;
        return *this;
    }

    // Runtime state, not authored data (Phase 29): hidden in the Inspector,
    // left out of scene and settings files, kept by the hot-reload snapshot.
    // A loaded entity always starts with the field's default.
    FieldMeta& Transient() {
        m_field->flags |= FieldFlags::Hidden | FieldFlags::Transient;
        return *this;
    }

    // Captureless lambdas convert to this function pointer
    FieldMeta& VisibleIf(bool (*condition)(const T&)) {
        if (condition == nullptr) return Fail("VisibleIf() needs a function");
        m_field->activeThunk = &reflection_detail::ActiveThunk<T>;
        m_field->activeFn    = reinterpret_cast<RawFn>(condition);
        return *this;
    }

private:
    template <typename... Types>
    bool IsOneOf(Types... types) const {
        return ((m_field->type == types) || ...);
    }

    FieldMeta& Fail(const char* reason) {
        // Keep the first error; it names the field
        if (!m_error->HasError()) {
            char text[ValidationError::kSize] = {};
            const char* name = m_field->name != nullptr ? m_field->name : "?";
            uint32_t n = 0;
            for (const char* p = "field '"; *p != '\0' && n + 1 < sizeof(text); ++p) text[n++] = *p;
            for (const char* p = name; *p != '\0' && n + 1 < sizeof(text); ++p) text[n++] = *p;
            for (const char* p = "': "; *p != '\0' && n + 1 < sizeof(text); ++p) text[n++] = *p;
            for (const char* p = reason; *p != '\0' && n + 1 < sizeof(text); ++p) text[n++] = *p;
            m_error->Set(text);
        }
        return *this;
    }

    FieldInfo*       m_field;
    ValidationError* m_error;
};

template <typename T>
class ComponentMetaBuilder {
public:
    ComponentMetaBuilder(FieldInfo* fields, const uint32_t count, ComponentInfo* info, ValidationError* error)
        : m_fields(fields), m_count(count), m_info(info), m_error(error) {}

    template <typename M>
    FieldMeta<T> Meta(M T::* member) {
        const uint32_t offset = reflection_detail::FieldOffset(member);
        for (uint32_t i = 0; i < m_count; ++i) {
            if (m_fields[i].offset == offset && m_fields[i].size == sizeof(M)) return FieldMeta<T>(&m_fields[i], m_error);
        }
        if (!m_error->HasError()) m_error->Set("NOX_META refers to a field that is not listed in NOX_COMPONENT");
        m_sink = {};
        return FieldMeta<T>(&m_sink, m_error);
    }

    // Cross-field rules a per-field Range can't express. Return false and
    // call error.Set(...) to reject a value.
    void Validate(bool (*validate)(const T&, ValidationError&)) {
        if (validate == nullptr) return;
        m_info->validateThunk = &reflection_detail::ValidateThunk<T>;
        m_info->validateFn    = reinterpret_cast<RawFn>(validate);
    }

private:
    FieldInfo*       m_fields;
    uint32_t         m_count;
    ComponentInfo*   m_info;
    ValidationError* m_error;
    FieldInfo        m_sink = {};
};

// ── Per-DLL component list ─────────────────────────────────────────────────

using BuildComponentFn = const ComponentInfo* (*)(ValidationError& error);

struct LocalComponentList {
    static constexpr uint32_t kCapacity = 256;

    struct ComponentEntry {
        ComponentTypeID  id;
        const char*      name;
        BuildComponentFn build;
    };

    struct MetaEntry {
        ComponentTypeID id;
        RawFn           apply;  // void (*)(ComponentMetaBuilder<T>&), type-erased
    };

    ComponentEntry components[kCapacity] = {};
    uint32_t       componentCount        = 0;
    MetaEntry      metas[kCapacity]      = {};
    uint32_t       metaCount             = 0;
    bool           overflow              = false;
};

// One list per DLL / executable: inline, never exported
inline LocalComponentList& GetLocalComponentList() {
    static LocalComponentList list;
    return list;
}

// Builds T's ComponentInfo from NOX_COMPONENT and any NOX_META in this DLL.
// Returns nullptr and fills error if the description is invalid. Rebuilding
// overwrites the previous description in place.
template <typename T>
const ComponentInfo* BuildComponentInfo(ValidationError& error) {
    reflection_detail::CheckComponentType<T>();
    using Storage = reflection_detail::ComponentStorage<T>;

    error = {};
    for (FieldInfo& field : Storage::fields) field = {};
    Storage::info = {};

    ComponentFieldList<T> list(Storage::fields);
    NoxDescribeFields(static_cast<const T*>(nullptr), list);
    if (list.Overflowed()) {
        error.Set("more than kMaxComponentFields (32) fields");
        return nullptr;
    }

    for (uint32_t i = 0; i < list.Count(); ++i) {
        for (uint32_t j = i + 1; j < list.Count(); ++j) {
            if (std::strcmp(Storage::fields[i].name, Storage::fields[j].name) == 0) {
                error.Set("a field is listed twice in NOX_COMPONENT");
                return nullptr;
            }
        }
    }

    ComponentMetaBuilder<T> meta(Storage::fields, list.Count(), &Storage::info, &error);
    const LocalComponentList& local = GetLocalComponentList();
    for (uint32_t i = 0; i < local.metaCount; ++i) {
        if (local.metas[i].id != ComponentID<T>()) continue;
        reinterpret_cast<void (*)(ComponentMetaBuilder<T>&)>(local.metas[i].apply)(meta);
    }
    if (error.HasError()) return nullptr;

    Storage::info.name       = ComponentName<T>();
    Storage::info.id         = ComponentID<T>();
    Storage::info.size       = static_cast<uint32_t>(sizeof(T));
    Storage::info.alignment  = static_cast<uint32_t>(alignof(T));
    Storage::info.fields     = Storage::fields;
    Storage::info.fieldCount = list.Count();
    Storage::info.construct  = &reflection_detail::Construct<T>;
    return &Storage::info;
}

template <typename T>
struct ComponentAutoRegister {
    ComponentAutoRegister() {
        reflection_detail::CheckComponentType<T>();
        LocalComponentList& local = GetLocalComponentList();
        if (local.componentCount >= LocalComponentList::kCapacity) {
            local.overflow = true;
            return;
        }
        local.components[local.componentCount++] = {ComponentID<T>(), ComponentName<T>(), &BuildComponentInfo<T>};
    }
};

template <typename T, void (*Apply)(ComponentMetaBuilder<T>&)>
struct ComponentMetaAutoRegister {
    ComponentMetaAutoRegister() {
        LocalComponentList& local = GetLocalComponentList();
        if (local.metaCount >= LocalComponentList::kCapacity) {
            local.overflow = true;
            return;
        }
        local.metas[local.metaCount++] = {ComponentID<T>(), reinterpret_cast<RawFn>(Apply)};
    }
};

// ── Preprocessor helpers ───────────────────────────────────────────────────
// NOX_PP_EXPAND around every __VA_ARGS__ use keeps MSVC's traditional
// preprocessor (no /Zc:preprocessor) splitting the arguments correctly.

#define NOX_PP_EXPAND(x) x
#define NOX_PP_CAT_(a, b) a##b
#define NOX_PP_CAT(a, b) NOX_PP_CAT_(a, b)

#define NOX_PP_COUNT(...) NOX_PP_EXPAND(NOX_PP_COUNT_(__VA_ARGS__, 32, 31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1))
#define NOX_PP_COUNT_(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10, _11, _12, _13, _14, _15, _16, _17, _18, _19, _20, _21, _22, _23, _24, _25, _26, _27, _28, _29, _30, _31, _32, N, ...) N

#define NOX_PP_FE_1(M, T, x) M(T, x)
#define NOX_PP_FE_2(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_1(M, T, __VA_ARGS__))
#define NOX_PP_FE_3(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_2(M, T, __VA_ARGS__))
#define NOX_PP_FE_4(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_3(M, T, __VA_ARGS__))
#define NOX_PP_FE_5(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_4(M, T, __VA_ARGS__))
#define NOX_PP_FE_6(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_5(M, T, __VA_ARGS__))
#define NOX_PP_FE_7(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_6(M, T, __VA_ARGS__))
#define NOX_PP_FE_8(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_7(M, T, __VA_ARGS__))
#define NOX_PP_FE_9(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_8(M, T, __VA_ARGS__))
#define NOX_PP_FE_10(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_9(M, T, __VA_ARGS__))
#define NOX_PP_FE_11(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_10(M, T, __VA_ARGS__))
#define NOX_PP_FE_12(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_11(M, T, __VA_ARGS__))
#define NOX_PP_FE_13(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_12(M, T, __VA_ARGS__))
#define NOX_PP_FE_14(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_13(M, T, __VA_ARGS__))
#define NOX_PP_FE_15(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_14(M, T, __VA_ARGS__))
#define NOX_PP_FE_16(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_15(M, T, __VA_ARGS__))
#define NOX_PP_FE_17(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_16(M, T, __VA_ARGS__))
#define NOX_PP_FE_18(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_17(M, T, __VA_ARGS__))
#define NOX_PP_FE_19(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_18(M, T, __VA_ARGS__))
#define NOX_PP_FE_20(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_19(M, T, __VA_ARGS__))
#define NOX_PP_FE_21(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_20(M, T, __VA_ARGS__))
#define NOX_PP_FE_22(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_21(M, T, __VA_ARGS__))
#define NOX_PP_FE_23(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_22(M, T, __VA_ARGS__))
#define NOX_PP_FE_24(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_23(M, T, __VA_ARGS__))
#define NOX_PP_FE_25(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_24(M, T, __VA_ARGS__))
#define NOX_PP_FE_26(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_25(M, T, __VA_ARGS__))
#define NOX_PP_FE_27(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_26(M, T, __VA_ARGS__))
#define NOX_PP_FE_28(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_27(M, T, __VA_ARGS__))
#define NOX_PP_FE_29(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_28(M, T, __VA_ARGS__))
#define NOX_PP_FE_30(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_29(M, T, __VA_ARGS__))
#define NOX_PP_FE_31(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_30(M, T, __VA_ARGS__))
#define NOX_PP_FE_32(M, T, x, ...) M(T, x) NOX_PP_EXPAND(NOX_PP_FE_31(M, T, __VA_ARGS__))

#define NOX_PP_FOR_EACH(M, T, ...) \
    NOX_PP_EXPAND(NOX_PP_CAT(NOX_PP_FE_, NOX_PP_COUNT(__VA_ARGS__))(M, T, __VA_ARGS__))

#define NOX_PP_FIELD(T, f) noxFields.Add(#f, &T::f);

// ── Public macros ──────────────────────────────────────────────────────────

// The field list and registration, without the name: for a component whose
// NoxComponentName is declared next to its struct (see the top of the file)
#define NOX_COMPONENT_FIELDS(Type, ...)                                                   \
    inline void NoxDescribeFields(const Type*, ::ComponentFieldList<Type>& noxFields) {   \
        NOX_PP_FOR_EACH(NOX_PP_FIELD, Type, __VA_ARGS__)                                 \
    }                                                                                     \
    inline const ::ComponentAutoRegister<Type> NOX_PP_CAT(noxComponentAutoRegister_, Type){};

#define NOX_COMPONENT(Type, Name, ...)                                                    \
    [[maybe_unused]] constexpr const char* NoxComponentName(const Type*) { return Name; } \
    NOX_COMPONENT_FIELDS(Type, __VA_ARGS__)

#define NOX_TAG_COMPONENT(Type, Name)                                                     \
    [[maybe_unused]] constexpr const char* NoxComponentName(const Type*) { return Name; } \
    inline void NoxDescribeFields(const Type*, ::ComponentFieldList<Type>&) {}            \
    inline const ::ComponentAutoRegister<Type> NOX_PP_CAT(noxComponentAutoRegister_, Type){};

// Followed by a { ... } body; the builder is named r
#define NOX_META(Type)                                                                    \
    inline void NOX_PP_CAT(NoxMeta_, Type)(::ComponentMetaBuilder<Type>& r);              \
    inline const ::ComponentMetaAutoRegister<Type, &NOX_PP_CAT(NoxMeta_, Type)>           \
        NOX_PP_CAT(noxMetaAutoRegister_, Type){};                                         \
    inline void NOX_PP_CAT(NoxMeta_, Type)([[maybe_unused]] ::ComponentMetaBuilder<Type>& r)

#define NOX_REFLECT_ENUM(Type, ...)                                                       \
    inline const ::EnumInfo& NoxEnumInfo(const Type*) {                                   \
        static const char* const names[] = {__VA_ARGS__};                                \
        static const ::EnumInfo info{names, static_cast<uint32_t>(sizeof(names) / sizeof(names[0])), \
                                     static_cast<uint32_t>(sizeof(Type))};                \
        return info;                                                                      \
    }