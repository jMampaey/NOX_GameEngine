#include "scene_manager.hpp"
#include "reflection.hpp"

// ── engine_components.cpp ──────────────────────────────────────────────────
//
// Reflection for the engine's own components (Phase 17, Step 5, Decision B):
// the NOX_COMPONENT declarations of nox.Transform, nox.Mesh, nox.Material,
// nox.RigidBody, nox.Camera and nox.DebugShowcase live here, next to the EnTT
// types they describe (scene_manager.hpp).
//
// Only engine.scene compiles this file, so the components land in
// engine.scene.dll's component list — never in game.dll's. They are
// registered by SceneManager::RegisterComponents, which runs inside
// engine.scene.dll and therefore registers that DLL's list. (engine.tests and
// engine.soak link engine.scene.objects too, so their lists contain them as
// well; tests never count the whole list.)
//

#include <algorithm>

namespace {

    // ── Native-table helpers, one instantiation per EnTT component ──────────

    template <typename T>
    void* NativeGet(Registry& registry, const EntityID entity) {
        return registry.GetComponent<T>(entity);
    }

    template <typename T>
    void NativeAdd(Registry& registry, const EntityID entity) {
        if (!registry.GetComponent<T>(entity)) registry.AddComponent<T>(entity);
    }

    template <typename T>
    bool NativeRemove(Registry& registry, const EntityID entity) {
        if (!registry.GetComponent<T>(entity)) return false;
        registry.RemoveComponent<T>(entity);
        return true;
    }

    // Every entity has it (CreateEntity adds it)
    bool NeverRemove(Registry&, EntityID) { return false; }

    template <typename T>
    uint32_t NativeList(Registry& registry, EntityID* outBuffer, const uint32_t maxCount) {
        auto view = registry.Raw().view<T>();
        uint32_t count = 0;
        for (const entt::entity handle : view) {
            if (outBuffer) {
                if (count >= maxCount) break;
                outBuffer[count] = static_cast<EntityID>(handle);
            }
            ++count;
        }
        return count;
    }

    template <typename T>
    constexpr NativeComponent Native(bool (*remove)(Registry&, EntityID) = &NativeRemove<T>) {
        NativeComponent native;
        native.id        = ComponentID<T>();
        native.size      = static_cast<uint32_t>(sizeof(T));
        native.alignment = static_cast<uint32_t>(alignof(T));
        native.get       = &NativeGet<T>;
        native.add       = &NativeAdd<T>;
        native.remove    = remove;
        native.list      = &NativeList<T>;
        return native;
    }

} // namespace

// ── nox.Transform ──────────────────────────────────────────────────────────
// Local position, rotation (Euler degrees) and scale. Every entity has one.

NOX_COMPONENT(TransformComponent, "nox.Transform", position, rotation, scale)
NOX_META(TransformComponent) {
    r.Meta(&TransformComponent::rotation).Angle();
}

// ── nox.Mesh ───────────────────────────────────────────────────────────────
// The mesh asset drawn at the entity. An invalid ID ("(none)" in the
// Inspector) draws nothing: GetMesh reports such an entity as having no mesh.

NOX_COMPONENT(MeshComponent, "nox.Mesh", mesh)
NOX_META(MeshComponent) {
    r.Meta(&MeshComponent::mesh).Asset(AssetType::Mesh);
}

// ── nox.Material ───────────────────────────────────────────────────────────
// The shared material the entity is drawn with, and a per-entity tint
// multiplied on top of the material's own. handle is a MaterialHandle: saved
// as an index into the scene file's materials table (.Material(), Step 5a).
// INVALID_MATERIAL ("(none)") draws with the white fallback.

NOX_COMPONENT(MaterialComponent, "nox.Material", handle, tintOverride)
NOX_META(MaterialComponent) {
    r.Meta(&MaterialComponent::handle).Material();
    r.Meta(&MaterialComponent::tintOverride).Color().Tooltip("Multiplied with the material's own tint");
}

// ── nox.RigidBody ──────────────────────────────────────────────────────────
// Authored body settings; the body itself is created when Play starts (only
// for root entities). Each size field is only part of the data for the shapes
// that use it, and mass only for moving bodies — VisibleIf hides the rest in
// the Inspector and leaves them out of saved files (they keep their values).

NOX_REFLECT_ENUM(ShapeType, "Box", "Sphere", "Capsule")
NOX_REFLECT_ENUM(MotionType, "Static", "Dynamic", "Kinematic")

NOX_COMPONENT(RigidBodyComponent, "nox.RigidBody", shape, motion, halfExtents, radius, halfHeight, mass)
NOX_META(RigidBodyComponent) {
    r.Meta(&RigidBodyComponent::halfExtents).Range(0.001f, 1000.f).VisibleIf([](const RigidBodyDesc& b) {
        return b.shape == ShapeType::Box;
    });
    r.Meta(&RigidBodyComponent::radius).Range(0.001f, 1000.f).VisibleIf([](const RigidBodyDesc& b) {
        return b.shape == ShapeType::Sphere || b.shape == ShapeType::Capsule;
    });
    r.Meta(&RigidBodyComponent::halfHeight).Range(0.001f, 1000.f).VisibleIf([](const RigidBodyDesc& b) {
        return b.shape == ShapeType::Capsule;
    });
    r.Meta(&RigidBodyComponent::mass).Range(0.001f, 100000.f).Tooltip("Kilograms").VisibleIf(
        [](const RigidBodyDesc& b) { return b.motion != MotionType::Static; });
}

// ── nox.Camera ─────────────────────────────────────────────────────────────
// Lens settings; the view comes from the entity's world transform. The Game
// view looks through the primary camera (lowest entity ID if several).

NOX_COMPONENT(CameraComponent, "nox.Camera", fovYDegrees, nearPlane, farPlane, primary)
NOX_META(CameraComponent) {
    r.Meta(&CameraComponent::fovYDegrees).Range(1.f, 179.f).Angle().Tooltip("Vertical field of view");
    r.Meta(&CameraComponent::nearPlane).Range(0.001f, 1000000.f);
    r.Meta(&CameraComponent::farPlane).Range(0.01f, 10000000.f);
    r.Meta(&CameraComponent::primary).Tooltip("The Game view looks through the primary camera");
    r.Validate([](const CameraComponent& camera, ValidationError& error) {
        if (camera.farPlane <= camera.nearPlane) {
            error.Set("far must be greater than near");
            return false;
        }
        return true;
    });
}

// ── nox.DebugShowcase ──────────────────────────────────────────────────────
// Marker: game.dll centres its debug-draw demo on this entity in Play mode.
// No reflected fields (DebugShowcaseComponent's bool only exists because EnTT
// can't return a reference to an empty type).

NOX_TAG_COMPONENT(DebugShowcaseComponent, "nox.DebugShowcase")

// ── The native table ───────────────────────────────────────────────────────
// One entry per engine component above, in Inspector / file order.

std::span<const NativeComponent> NativeComponents() {
    static const NativeComponent table[] = {
        Native<TransformComponent>(&NeverRemove),
        Native<MeshComponent>(),
        Native<MaterialComponent>(),
        Native<RigidBodyComponent>(),
        Native<CameraComponent>(),
        Native<DebugShowcaseComponent>(),
    };
    return table;
}