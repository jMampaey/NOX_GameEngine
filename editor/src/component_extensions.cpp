#include "component_extensions.hpp"
#include "play_controller.hpp"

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

    const std::vector<ComponentExtension> kExtensions = {
        Transform(),
    };

} // namespace

const ComponentExtension* FindComponentExtension(const char* componentName) {
    if (!componentName) return nullptr;
    for (const ComponentExtension& extension : kExtensions) {
        if (std::strcmp(extension.component, componentName) == 0) return &extension;
    }
    return nullptr;
}