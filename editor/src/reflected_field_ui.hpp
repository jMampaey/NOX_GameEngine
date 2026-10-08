#pragma once

#include "reflection.hpp"
#include "asset_database.hpp"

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
    };

    // Edits the value at fieldData (inside a copy of the struct). True if
    // the user changed it this frame; never true for a ReadOnly field.
    bool DrawField(const FieldInfo& field, void* fieldData, const FieldContext& context);

    // "Name" of an asset, or a short UUID when the database doesn't know it
    std::string AssetName(const AssetID& id, const AssetDatabase* assets);

} // namespace ReflectedFieldUI
