#include "component_extensions.hpp"
#include "play_controller.hpp"
#include "material_registry.hpp"
#include "asset_database.hpp"
#include "environment_status.hpp"
#include "lighting.hpp" // EnvironmentComponent

#include <imgui.h>

#include <cstring>
#include <vector>

// The table of editor extensions, one entry per component that needs one.
// Filled as the engine components move to reflection (Phase 17, Step 5b).

namespace {

    // ── nox.Transform ──────────────────────────────────────────────────────
    // While playing, move the physics body along: the Inspector knows it made
    // an edit, so no guessing from float comparisons (Phase 14, Step 3)
    void TransformEdited(const ComponentExtensionContext& ctx, const EntityID entity) {
        if (ctx.play) ctx.play->OnTransformEdited(entity);
    }

    ComponentExtension Transform() {
        ComponentExtension e;
        e.component = "nox.Transform";
        e.required  = true;
        e.onEdited  = &TransformEdited;
        return e;
    }

    constexpr ImVec4 kWarning = {1.00f, 0.80f, 0.30f, 1.f};

    // ── nox.Material ───────────────────────────────────────────────────────
    // What the assignment means when it isn't a normal, textured material
    void MaterialDrawAfter(const ComponentExtensionContext& ctx, const EntityID entity) {
        AssetID material;
        ctx.scene->GetMaterial(entity, &material, nullptr);

        if (!material.IsValid()) {
            ImGui::TextDisabled("No material - renders with the white fallback");
            return;
        }
        // A deleted material asset is already flagged by the field itself
        // ("Asset ... no longer exists"); here only what the field can't show
        const MaterialData* data = ctx.materials ? ctx.materials->Get(material) : nullptr;
        if (!data) {
            if (!ctx.assets || ctx.assets->Find(material))
                ImGui::TextDisabled("Material not loaded yet - drawn white until it is");
            return;
        }
        // The material's texture asset was deleted (Revision 9): it draws untextured
        if (data->texture.IsValid() && ctx.assets && !ctx.assets->Find(data->texture)) {
            char uuid[AssetID::kStringSize];
            data->texture.ToString(uuid, sizeof(uuid));
            ImGui::TextColored(kWarning, "Texture asset %.8s... no longer exists - drawn untextured", uuid);
        }
    }

    ComponentExtension Material() {
        ComponentExtension e;
        e.component = "nox.Material";
        e.drawAfter = &MaterialDrawAfter;
        return e;
    }

    // ── nox.RigidBody ──────────────────────────────────────────────────────
    // Decision 9 (Phase 14): only root entities are simulated
    void RigidBodyDrawAfter(const ComponentExtensionContext& ctx, const EntityID entity) {
        if (ctx.scene->GetParent(entity) != INVALID_ENTITY)
            ImGui::TextColored(kWarning, "Not simulated: only root entities get a physics body");
    }

    ComponentExtension RigidBody() {
        ComponentExtension e;
        e.component = "nox.RigidBody";
        // Bodies are created from these settings when Play starts; changing
        // them mid-play wouldn't reach the running body
        e.editableWhilePlaying = false;
        e.drawAfter            = &RigidBodyDrawAfter;
        return e;
    }

    // ── nox.Camera ─────────────────────────────────────────────────────────

    // A camera added from the Inspector starts primary (CameraDesc's default).
    // The first camera in a scene stays primary; later ones don't steal the
    // Game view.
    void CameraAdded(const ComponentExtensionContext& ctx, const EntityID entity) {
        uint32_t primaryCount = 0;
        ctx.scene->GetPrimaryCamera(&primaryCount);
        if (primaryCount <= 1) return; // this is the only one

        CameraDesc desc;
        if (!ctx.scene->GetCamera(entity, &desc)) return;
        desc.primary = false;
        ctx.scene->SetCamera(entity, &desc);
    }

    // Several primaries: say which one actually wins; none: say nothing shows
    void CameraDrawAfter(const ComponentExtensionContext& ctx, const EntityID entity) {
        CameraDesc desc;
        if (!ctx.scene->GetCamera(entity, &desc)) return;

        uint32_t       primaryCount = 0;
        const EntityID active       = ctx.scene->GetPrimaryCamera(&primaryCount);
        ImGui::PushTextWrapPos(0.f);
        if (desc.primary && primaryCount > 1) {
            if (active == entity) {
                ImGui::TextColored(kWarning, "%u primary cameras - this one is used (lowest entity ID)", primaryCount);
            } else {
                char activeName[64] = {};
                ctx.scene->GetEntityName(active, activeName, sizeof(activeName));
                ImGui::TextColored(kWarning, "%u primary cameras - '%s' is used instead of this one", primaryCount,
                                   activeName);
            }
        } else if (!desc.primary && active == INVALID_ENTITY) {
            ImGui::TextColored(kWarning, "No primary camera in the scene - the Game view has nothing to show");
        }
        ImGui::PopTextWrapPos();
    }

    ComponentExtension Camera() {
        ComponentExtension e;
        e.component = "nox.Camera";
        e.onAdded   = &CameraAdded;
        e.drawAfter = &CameraDrawAfter;
        return e;
    }

    // ── nox.DebugShowcase ──────────────────────────────────────────────────
    void ShowcaseDrawAfter(const ComponentExtensionContext& ctx, const EntityID entity) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("The debug-draw demo is centred on this entity in Play mode.");
        if (const EntityID active = ctx.scene->FindDebugShowcase(); active != entity) {
            char activeName[64] = {};
            ctx.scene->GetEntityName(active, activeName, sizeof(activeName));
            ImGui::TextColored(kWarning, "Several showcase entities - '%s' is used instead of this one", activeName);
        }
        ImGui::PopTextWrapPos();
    }

    ComponentExtension DebugShowcase() {
        ComponentExtension e;
        e.component = "nox.DebugShowcase";
        e.drawAfter = &ShowcaseDrawAfter;
        return e;
    }

    // ── nox.Environment ────────────────────────────────────────────────────
    // HDR environment maps, step 5: what the environment map is doing. A
    // deleted asset is flagged by the field itself ("Asset ... no longer exists")
    void EnvironmentDrawAfter(const ComponentExtensionContext& ctx, const EntityID entity) {
        const EnvironmentComponent* env = ctx.scene->Get<EnvironmentComponent>(entity);
        if (!env) return;

        ImGui::PushTextWrapPos(0.f);
        switch (EnvironmentMapStateOf(env->environmentMap, ctx.environments)) {
            case EnvironmentMapState::None:
                ImGui::TextDisabled("No environment map - Sky Color and Ground Color light the scene");
                break;
            case EnvironmentMapState::Loading:
                ImGui::TextDisabled("Loading the environment map...");
                break;
            case EnvironmentMapState::Loaded:
                if (!env->showSky) ImGui::TextDisabled("Lighting the scene; the sky isn't drawn (Show Sky is off)");
                break;
            case EnvironmentMapState::NotLoaded:
                if (!ctx.assets || ctx.assets->Find(env->environmentMap))
                    ImGui::TextColored(kWarning, "Environment map not loaded - not cooked yet, or the cook failed "
                                                 "(see the Console). Sky Color and Ground Color light the scene");
                break;
        }
        ImGui::PopTextWrapPos();
    }

    ComponentExtension Environment() {
        ComponentExtension e;
        e.component = "nox.Environment";
        e.drawAfter = &EnvironmentDrawAfter;
        return e;
    }

    const std::vector<ComponentExtension> kExtensions = {
        Transform(),
        Material(),
        RigidBody(),
        Camera(),
        DebugShowcase(),
        Environment(),
    };

} // namespace

const ComponentExtension* FindComponentExtension(const char* componentName) {
    if (!componentName) return nullptr;
    for (const ComponentExtension& extension : kExtensions) {
        if (std::strcmp(extension.component, componentName) == 0) return &extension;
    }
    return nullptr;
}