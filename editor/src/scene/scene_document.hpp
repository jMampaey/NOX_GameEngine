#pragma once

#include "i_scene.hpp"
#include "material_registry.hpp"
#include "scene_serializer.hpp"
#include "mesh_registry.hpp"
#include "nox_scene.hpp"
#include "texture_registry.hpp"

#include <functional>
#include <string>

// ── SceneDocument ──────────────────────────────────────────────────────────
//
// The scene as a document: which file it came from, and whether it has
// unsaved changes. New / Open / Save / Save As go through here, so the File
// menu, the Assets panel and the startup load all behave the same way.
//
// Unsaved changes are tracked two ways:
//   - MarkDirty(): editors call it after every edit. Cheap, drives the "*" in
//     the window title every frame.
//   - HasUnsavedChanges(): the EXACT answer — the scene serialized now vs. as
//     it was last saved or opened. Used before anything that would discard
//     the scene (New, Open, closing the editor), so an edit that forgot to
//     call MarkDirty can never be lost silently, and an edit that was undone
//     by hand doesn't cause a pointless prompt.
//
// Edits made while playing are thrown away by Stop, so MarkDirty ignores them
// (isEditing returns false while playing).
//
// Main thread only.

class SceneDocument {
public:
    void Init(IScene* scene, MaterialRegistry* materials, MeshRegistry* meshes, TextureRegistry* textures);

    // Called after the scene was replaced (New / Open): entity IDs changed,
    // so the editor clears its selection
    std::function<void()> onSceneReplaced;

    // Optional: returns false while the editor is playing
    std::function<bool()> isEditing;

    // Clear the scene; no file yet ("Untitled"). Materials are assets and stay loaded.
    void New();

    // Load a scene file. On failure the current scene, path and dirty state
    // are untouched and the result says why.
    SceneResult Open(const char* path);

    // Save to the current file. Fails if there is none yet (use SaveAs).
    SceneResult Save();

    // Save to a new file, which becomes the current one
    SceneResult SaveAs(const char* path);

    // ── Old-style materials (Phase 19) ──────────────────────────────────────
    // A v1 / v2 scene's materials table, from the last Open (empty for v3 and
    // after New). While it is not empty, Save and Save As refuse: a v3 file
    // has no table, so saving would lose those materials. Step 4 migrates the
    // table into .noxmat assets on Open (EditorUI::MigrateLegacyMaterials)
    // and clears it.
    // References name entities by ID, so they are only valid until the scene
    // is next replaced (Open, New, Stop after Play).
    [[nodiscard]] bool HasLegacyMaterials() const { return !m_legacy.Empty(); }
    [[nodiscard]] const SceneSerializer::LegacyMaterials& LegacyMaterials() const { return m_legacy; }

    // The table was migrated (Step 4: references now hold material assets):
    // forget it, so Save works again. The scene differs from the file now,
    // so it shows as changed until saved.
    void ClearLegacyMaterials();

    // The current file was moved or renamed on disk (Content Browser): the
    // document follows it. Unsaved changes and the baseline stay as they are.
    // Ignored while there is no file yet.
    void SetPath(std::string path);

    // A change to the scene that is part of loading it, not an edit (Phase 29
    // fix): the components game.dll registers after the startup scene was
    // opened are resolved from JSON, which can change how the scene
    // serializes. If nothing was unsaved before the change, nothing is after
    // it; real unsaved edits stay unsaved.
    void ApplyLoadChange(const std::function<void()>& change);

    void MarkDirty();
    [[nodiscard]] bool IsMarkedDirty() const { return m_dirty; }
    [[nodiscard]] bool HasUnsavedChanges() const;

    [[nodiscard]] bool HasPath() const { return !m_path.empty(); }
    [[nodiscard]] const std::string& Path() const { return m_path; }

    // "default" for ".../scenes/default.noxscene", "Untitled" without a file
    [[nodiscard]] std::string DisplayName() const;

private:
    // Serialized form of the scene as it is now
    [[nodiscard]] std::string Serialize() const;

    // The scene was just replaced, saved or opened: this is the new baseline
    void ResetBaseline();

    IScene*           m_scene     = nullptr;
    MaterialRegistry* m_materials = nullptr;
    MeshRegistry*     m_meshes    = nullptr;
    TextureRegistry*  m_textures  = nullptr;

    SceneSerializer::LegacyMaterials m_legacy;

    std::string m_path;
    std::string m_savedText; // the scene as last saved / opened, serialized
    bool        m_dirty = false;

    // An unmarked difference was logged for this baseline (once, not every frame)
    mutable bool m_differenceLogged = false;
};