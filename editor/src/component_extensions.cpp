#include "component_extensions.hpp"
#include "play_controller.hpp"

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

    // ── nox.DebugShowcase ──────────────────────────────────────────────────
    void ShowcaseDrawAfter(const ComponentExtensionContext& ctx, const EntityID entity) {
        ImGui::PushTextWrapPos(0.f);
        ImGui::TextDisabled("The debug-draw demo is centred on this entity in Play mode.");
        if (const EntityID active = ctx.scene->FindDebugShowcase(); active != entity) {
            char activeName[64] = {};
            ctx.scene->GetEntityName(active, activeName, sizeof(activeName));
            ImGui::TextColored({1.00f, 0.80f, 0.30f, 1.f},
                               "Several showcase entities - '%s' is used instead of this one", activeName);
        }
        ImGui::PopTextWrapPos();
    }

    ComponentExtension DebugShowcase() {
        ComponentExtension e;
        e.component = "nox.DebugShowcase";
        e.drawAfter = &ShowcaseDrawAfter;
        return e;
    }

    const std::vector<ComponentExtension> kExtensions = {
        Transform(),
        DebugShowcase(),
    };

} // namespace

const ComponentExtension* FindComponentExtension(const char* componentName) {
    if (!componentName) return nullptr;
    for (const ComponentExtension& extension : kExtensions) {
        if (std::strcmp(extension.component, componentName) == 0) return &extension;
    }
    return nullptr;
}