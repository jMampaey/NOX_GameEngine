#pragma once

#include "asset_database.hpp"
#include "i_scene.hpp"
#include "material_registry.hpp"

#include <cstdint>
#include <string>
#include <vector>

// ── Content Browser model (Phase 18, Step 2) ───────────────────────────────
//
// Everything the Content Browser panel shows and remembers, without ImGui:
// the folder tree, the current folder and its breadcrumb, the search filter,
// the sorted tile list and the selection. The panel (Step 3) only draws this
// and forwards clicks.
//
// Where the data comes from:
//   - assets (meshes, textures, materials, models): the AssetDatabase — UUID, type, path
//   - folders and scene files: ListSourceTree, a read-only walk of the source
//     tree (the scanner doesn't track either)
// The model never touches the disk itself; Rebuild takes both inputs. The
// panel calls Rebuild when an asset event or EVENT_ASSET_FILE_OP arrives.
//
// Paths are relative to the source root with '/' separators; the root folder
// is "". The model keeps the selection and the current folder BY PATH, so they
// survive a Rebuild; anything that no longer exists is dropped (the current
// folder falls back to its nearest surviving parent).
//
// Models (glTF import, E1): a .gltf / .glb is one Model tile. Its sub-assets
// (meshes, materials, embedded textures — records whose path is
// "<file>|<key>") are not tiles of their own until the model is expanded
// (SetExpanded); then they follow right after it, meshes first, then
// materials, then textures. A search lists matching sub-assets as tiles too,
// expanded or not. Sub-asset tiles belong to their file (E3): RenameTarget
// refuses them, and the panel doesn't move or delete them.
//
// Main thread only.

enum class BrowserItemKind : uint8_t {
    Folder,
    Mesh,
    Texture,
    Scene,
    Material, // Phase 19 (appended: DraggedKind mirrors this order)
    Model,    // glTF import, step 6 (appended)
    // Skeletal animation (appended). Not draggable yet, so DraggedKind has no
    // counterpart: the drag preview's cast never sees these
    Skeleton,
    Animation,
    Environment, // HDR environment maps (appended). Not draggable yet (step 5), like Skeleton / Animation
};

struct BrowserItem {
    BrowserItemKind kind = BrowserItemKind::Folder;
    std::string     path;     // "props/crate.obj"; a sub-asset: "props/crate.glb|mesh:Lid"
    std::string     fileName; // "crate.obj" — what a rename edits (a sub-asset: its key)
    std::string     name;     // "crate" — what the tile shows (folders: the folder name; a sub-asset: "Lid")
    AssetID         id;       // assets only
    std::string     model;    // a sub-asset: its model's path ("props/crate.glb"); empty otherwise
    uint32_t        meshes = 0; // a Model: how many mesh sub-assets it has

    [[nodiscard]] bool IsSubAsset() const { return !model.empty(); }
};

struct BrowserFolder {
    std::string           path;     // "" for the root
    std::string           name;     // "assets" for the root
    int32_t               parent = -1;
    std::vector<uint32_t> children; // indices into Folders(), sorted by name
};

struct BreadcrumbEntry {
    std::string name;
    std::string path;
};

struct SourceTreeListing {
    std::vector<std::string> folders; // every folder under the root, not the root itself
    std::vector<std::string> scenes;  // every .noxscene file
};

// Read-only walk of sourceRoot: folders and scene files, relative paths with
// '/' separators. A missing or unreadable root gives an empty listing.
SourceTreeListing ListSourceTree(const std::string& sourceRoot);

// Click modifiers, as the panel reads them from ImGui
struct ClickModifiers {
    bool ctrl  = false;
    bool shift = false;
};

class ContentBrowserModel {
public:
    // rootName: what the root folder is called in the tree and breadcrumb
    explicit ContentBrowserModel(std::string rootName = "assets");

    // Replace the contents. Keeps the current folder, search, selection and
    // expanded models where they still exist.
    void Rebuild(const AssetDatabase& database, const SourceTreeListing& listing);

    // ── Folder tree ────────────────────────────────────────────────────────
    // Index 0 is always the root.
    [[nodiscard]] const std::vector<BrowserFolder>& Folders() const { return m_folders; }
    [[nodiscard]] int32_t FindFolder(const std::string& path) const; // -1 if unknown

    // ── Navigation ─────────────────────────────────────────────────────────
    // False (and nothing changes) for a folder that doesn't exist. Entering
    // a folder clears the search and the selection.
    bool SetCurrentFolder(const std::string& path);
    bool GoUp(); // false at the root
    [[nodiscard]] const std::string& CurrentFolder() const { return m_currentFolder; }
    [[nodiscard]] std::vector<BreadcrumbEntry> Breadcrumb() const; // root first

    // ── Search ─────────────────────────────────────────────────────────────
    // Non-empty: Items() lists everything in the current folder AND below
    // whose name contains the text, case-insensitive — sub-assets included.
    // Empty: just the current folder's direct contents.
    void SetSearch(std::string text);
    [[nodiscard]] const std::string& Search() const { return m_search; }

    // ── Expanded models (E1) ───────────────────────────────────────────────
    // An expanded model's sub-assets are tiles right after it. Collapsing
    // drops them from the selection. False for a path that isn't a model.
    bool SetExpanded(const std::string& modelPath, bool expanded);
    bool ToggleExpanded(const std::string& modelPath);
    [[nodiscard]] bool IsExpanded(const std::string& modelPath) const;

    // A model's mesh sub-assets, in the order they are listed (as tiles):
    // what dragging the model places (E2)
    [[nodiscard]] std::vector<const BrowserItem*> MeshesOf(const std::string& modelPath) const;

    // All of a model's sub-assets, in tile order (meshes, materials, textures)
    [[nodiscard]] std::vector<const BrowserItem*> PartsOf(const std::string& modelPath) const;

    // ── Tiles ──────────────────────────────────────────────────────────────
    // Folders first, then by name (case-insensitive), then by type; an
    // expanded model's sub-assets right after it
    [[nodiscard]] const std::vector<BrowserItem>& Items() const { return m_items; }
    [[nodiscard]] int32_t FindItem(const std::string& path) const; // index into Items(), or -1

    // ── Selection ──────────────────────────────────────────────────────────
    // Click: select only this. Ctrl: toggle. Shift: the range from the last
    // clicked tile to this one, in Items() order (Ctrl+Shift adds the range
    // to the selection). An out-of-range index clears the selection.
    void Click(uint32_t index, ClickModifiers modifiers = {});
    void Select(const std::string& path); // select only this (if it is a tile)
    void SelectAll();
    void ClearSelection();

    [[nodiscard]] bool IsSelected(uint32_t index) const;
    [[nodiscard]] uint32_t SelectedCount() const { return static_cast<uint32_t>(m_selection.size()); }
    [[nodiscard]] std::vector<const BrowserItem*> SelectedItems() const; // in Items() order
    [[nodiscard]] std::vector<std::string> SelectedPaths() const;        // in Items() order
    // True if any selected tile is a sub-asset (rename / move / delete don't apply, E3)
    [[nodiscard]] bool SelectionHasSubAssets() const;

    // ── Queries for actions ────────────────────────────────────────────────
    // Every asset at or under the given paths (a file, a model with its
    // sub-assets, or a folder's whole subtree), each once — what a delete
    // would remove.
    [[nodiscard]] std::vector<const AssetRecord*> AssetsUnder(const std::vector<std::string>& paths) const;

    // Every scene file at or under the given paths — what a delete would remove
    [[nodiscard]] std::vector<std::string> ScenesUnder(const std::vector<std::string>& paths) const;

    // A path in folder that nothing uses yet (case-insensitive): "New Folder",
    // then "New Folder (1)", "New Folder (2)", ... extension: "" for a folder,
    // ".noxscene" for a scene. Checked against the last Rebuild.
    [[nodiscard]] std::string UniquePath(const std::string& folder, const std::string& stem,
                                         const std::string& extension) const;

    // Where renaming item to newName goes. newName is the tile name: the
    // whole folder name, or a file's name WITHOUT its extension (the
    // extension is kept, the type can't change). Refused, with *error set,
    // for a sub-asset (it belongs to its file, E3), an empty name, characters
    // Windows doesn't allow (backslash / : * ? quote < > |),
    // "." / "..", a trailing dot or space, or a name another item in the same
    // folder already has. A case-only change is allowed. Returns true with
    // *target == item.path when nothing would change.
    bool RenameTarget(const BrowserItem& item, const std::string& newName, std::string* target,
                      std::string* error) const;

private:
    void RebuildView();
    void PruneSelection(); // drop paths that are no longer tiles

    std::string m_rootName;

    std::vector<BrowserFolder> m_folders;
    std::vector<BrowserItem>   m_all;    // every folder (except the root), asset (sub-assets too) and scene
    std::vector<AssetRecord>   m_assets; // copy of the database at the last Rebuild
    std::vector<BrowserItem>   m_items;  // current view

    std::string              m_currentFolder;
    std::string              m_search;
    std::vector<std::string> m_selection; // paths
    std::string              m_anchor;    // last clicked path, for Shift ranges
    std::vector<std::string> m_expanded;  // model paths
};

// path as a source-relative path ("scenes/default.noxscene") if it lies
// inside root, compared case-insensitively. Both may be relative to the
// working directory or absolute. False for a path outside root (or root itself).
bool RelativeToRoot(const std::string& path, const std::string& root, std::string* relative);

// Where path ends up when from is moved to to: path itself (from was a file)
// or something under it (from was a folder). False if the move doesn't affect
// path. Case-insensitive, relative paths, '/' separators.
bool RemapMovedPath(const std::string& path, const std::string& from, const std::string& to, std::string* result);

// How many entities in the open scene refer to each of ids: through any
// AssetID field of any reflected component (nox.Mesh, nox.Material and game
// components alike), or through any of the five texture slots of a material
// they use. An entity counts once per ID even if several fields or slots
// point at it. Result is parallel to ids. A null scene gives all zeros; a
// null material registry skips textures.
std::vector<uint32_t> CountEntityReferences(IScene* scene, const MaterialRegistry* materials,
                                            const std::vector<AssetID>& ids);