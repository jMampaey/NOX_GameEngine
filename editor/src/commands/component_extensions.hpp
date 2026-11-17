#pragma once

#include "i_scene.hpp"

class PlayController;
class MaterialRegistry;
class AssetDatabase;

#include "environment_registry.hpp" // EnvironmentRegistry is an alias: no forward declaration

// ── component_extensions.hpp ───────────────────────────────────────────────
//
// Editor behaviour a component needs beyond "draw every field" (Phase 17,
// Step 5): the generic Inspector draws each component from reflection, and
// looks up an optional extension by component name for the rest — e.g. the
// Transform can't be removed, rigidbodies are locked while playing, a new
// camera becomes primary if it's the first.
//
// Editor-only and ImGui-aware (drawAfter draws), so it lives in editor/src.
// Every hook is optional. Game components can have entries too.

struct ComponentExtensionContext {
    IScene*              scene     = nullptr;
    PlayController*      play      = nullptr; // may be null
    MaterialRegistry*    materials = nullptr; // may be null
    const AssetDatabase* assets    = nullptr; // may be null
    const EnvironmentRegistry* environments = nullptr; // may be null (HDR environment maps, step 5)
};

struct ComponentExtension {
    const char* component = nullptr; // the component's registered name, e.g. "nox.Transform"

    // Every entity has it: no remove button, never offered by Add Component
    bool required = false;

    // False: the section is greyed out while playing (the setting only takes
    // effect when Play starts, e.g. rigidbodies)
    bool editableWhilePlaying = true;

    // Right after Add Component added it, with its default value
    void (*onAdded)(const ComponentExtensionContext& ctx, EntityID entity) = nullptr;

    // After an Inspector edit was applied
    void (*onEdited)(const ComponentExtensionContext& ctx, EntityID entity) = nullptr;

    // ImGui, at the end of the component's open section: warnings, notes
    void (*drawAfter)(const ComponentExtensionContext& ctx, EntityID entity) = nullptr;
};

// The extension for a component name, or nullptr if it has none
const ComponentExtension* FindComponentExtension(const char* componentName);