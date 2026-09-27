#pragma once

#include "i_panel.hpp"
#include "asset_watcher.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

// ── AssetsPanel ────────────────────────────────────────────────────────────
//
// Editor panel that lists cooked .noxmesh assets in the watched directory,
// shows when each was last cooked, and provides a "Recook All" button.
// Closing the panel doesn't affect the watcher — hot-reload keeps working.

class AssetsPanel : public IPanel {
public:
    AssetsPanel() : IPanel("Assets") {}

    void SetWatcher(AssetWatcher* watcher) { m_watcher = watcher; }

    // Set the directory to list assets from (same dir as AssetWatcher)
    void SetAssetDir(const char* dir);

    void Draw() override;

private:
    AssetWatcher* m_watcher  = nullptr;
    char          m_assetDir[MAX_PATH] = {};
};