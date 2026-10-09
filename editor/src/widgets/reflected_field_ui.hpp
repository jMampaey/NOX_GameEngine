#pragma once

#include "reflection.hpp"
#include "asset_database.hpp"
#include "i_scene.hpp"

#include <functional>
#include <string>

// ── ReflectedFieldUI (Phase 21, Step 4) ────────────────────────────────────
// One reflected field's ImGui widget — the code the Inspector used to own,
// shared now with the settings window, so Range, Color, Angle, enums,
// tooltips, ReadOnly and asset pickers look and behave the same everywhere.

namespace ReflectedFieldUI {

    struct FieldContext {
        // Asset fields: names and the picker list. Without it an asset field
        // is shown as text.
        const AssetDatabase* assets = nullptr;
        // An asset was picked or dropped: load it (mesh / material registry)
        std::function<void(AssetType, const AssetID&)> requestAsset;
        // Entity fields (EntityRef, Phase 29): names, and what the field
        // accepts. Without it an entity field is shown as text.
        IScene* scene = nullptr;
        // The entity whose component is being drawn: never accepted (a camera
        // following itself is never what was meant)
        EntityID self = INVALID_ENTITY;
        // The Scene Tree's selection: the "use selection" button takes it
        EntityID selection = INVALID_ENTITY;
        // Double-clicking the entity's name: select it in the Scene Tree
        std::function<void(EntityID)> selectEntity;
    };

    // Edits the value at fieldData (inside a copy of the struct). True if
    // the user changed it this frame; never true for a ReadOnly field.
    bool DrawField(const FieldInfo& field, void* fieldData, const FieldContext& context);

    // "Name" of an asset, or a short UUID when the database doesn't know it
    std::string AssetName(const AssetID& id, const AssetDatabase* assets);

    // "Name" of an entity, or a short UUID when the scene doesn't have it
    std::string EntityName(const EntityUUID& id, IScene* scene);

} // namespace ReflectedFieldUI