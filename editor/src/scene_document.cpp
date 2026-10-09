#include "scene_document.hpp"
#include "scene_assets.hpp"
#include "scene_serializer.hpp"
#include "log.hpp"

#include <cstdio>

void SceneDocument::Init(IScene* scene, MaterialRegistry* materials, MeshRegistry* meshes, TextureRegistry* textures) {
    m_scene     = scene;
    m_materials = materials;
    m_meshes    = meshes;
    m_textures  = textures;
    ResetBaseline();
}

void SceneDocument::New() {
    if (!m_scene) return;
    m_scene->Clear();
    m_legacy = {};
    m_path.clear();
    ResetBaseline();
    Log::Info("Scene: new, untitled scene");
    if (onSceneReplaced) onSceneReplaced();
}

SceneResult SceneDocument::Open(const char* path) {
    SceneSerializer::LegacyMaterials legacy;
    const SceneResult result = SceneSerializer::LoadFromFile(path, m_scene, &legacy);
    if (!result.ok) {
        Log::Error("Scene: {}", result.message); // scene, path and dirty state unchanged
        return result;
    }
    m_legacy = std::move(legacy);
    if (!m_legacy.Empty())
        Log::Warning("Scene: '{}' has {} old-style material(s) - they draw white and the scene can't be saved "
                     "until they are migrated to assets",
                     path, m_legacy.materials.size());

    SceneAssets::EnsureLoaded(m_scene, m_materials, m_meshes, m_textures);
    m_path = path;
    ResetBaseline();
    Log::Info("Scene: opened '{}' ({} entities)", m_path, m_scene->GetAllEntities(nullptr, 0));
    if (onSceneReplaced) onSceneReplaced();
    return result;
}

SceneResult SceneDocument::Save() {
    if (m_path.empty()) {
        SceneResult result;
        snprintf(result.message, sizeof(result.message), "the scene has no file yet - use Save As");
        return result;
    }
    return SaveAs(m_path.c_str());
}

SceneResult SceneDocument::SaveAs(const char* path) {
    if (!m_legacy.Empty()) {
        // A v3 file has no materials table: saving now would drop them
        SceneResult refused;
        snprintf(refused.message, sizeof(refused.message),
                 "not saved - the scene still has %zu old-style material(s) to migrate to assets first",
                 m_legacy.materials.size());
        Log::Error("Scene: {}", refused.message);
        return refused;
    }
    const SceneResult result = SceneSerializer::SaveToFile(path, m_scene);
    if (!result.ok) {
        Log::Error("Scene: could not save - {}", result.message);
        return result;
    }

    m_path = path;
    ResetBaseline();
    Log::Info("Scene: saved '{}'", m_path);
    return result;
}

void SceneDocument::SetPath(std::string path) {
    if (m_path.empty() || path.empty()) return;
    Log::Info("Scene: file moved '{}' -> '{}'", m_path, path);
    m_path = std::move(path);
}

void SceneDocument::ClearLegacyMaterials() {
    if (m_legacy.Empty()) return;
    m_legacy = {};
    MarkDirty();
}

void SceneDocument::MarkDirty() {
    if (isEditing && !isEditing()) return; // Stop throws play-time edits away
    m_dirty = true;
}

bool SceneDocument::HasUnsavedChanges() const {
    if (m_dirty) return true;
    const std::string now = Serialize();
    if (now == m_savedText) return false;

    // Changed without anyone calling MarkDirty: say where, once per baseline,
    // so a change that isn't an edit can be tracked down from the log
    if (!m_differenceLogged) {
        m_differenceLogged = true;
        size_t line = 1, at = 0;
        while (at < now.size() && at < m_savedText.size() && now[at] == m_savedText[at]) {
            if (now[at] == '\n') ++line;
            ++at;
        }
        auto lineAt = [](const std::string& text, size_t pos) {
            const size_t start = text.rfind('\n', pos == 0 ? 0 : pos - 1);
            const size_t from  = start == std::string::npos ? 0 : start + 1;
            const size_t end   = text.find('\n', from);
            return text.substr(from, end == std::string::npos ? std::string::npos : end - from);
        };
        Log::Info("Scene: unsaved change nobody marked, first difference at line {}: '{}' (saved: '{}')", line,
                  lineAt(now, at), lineAt(m_savedText, at));
    }
    return true;
}

void SceneDocument::ApplyLoadChange(const std::function<void()>& change) {
    if (!change) return;
    const bool clean = !HasUnsavedChanges();
    change();
    if (clean) ResetBaseline();
}

std::string SceneDocument::DisplayName() const {
    if (m_path.empty()) return "Untitled";
    const size_t slash = m_path.find_last_of("/\\");
    const size_t start = slash == std::string::npos ? 0 : slash + 1;
    const size_t dot   = m_path.find_last_of('.');
    const size_t end   = (dot == std::string::npos || dot < start) ? m_path.size() : dot;
    return m_path.substr(start, end - start);
}

std::string SceneDocument::Serialize() const {
    std::string text;
    if (m_scene) SceneSerializer::SaveToString(text, m_scene);
    return text;
}

void SceneDocument::ResetBaseline() {
    m_savedText        = Serialize();
    m_dirty            = false;
    m_differenceLogged = false;
}