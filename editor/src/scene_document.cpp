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
    if (!m_scene || !m_materials) return;
    m_scene->Clear();
    m_materials->Shutdown();
    m_path.clear();
    ResetBaseline();
    Log::Info("Scene: new, untitled scene");
    if (onSceneReplaced) onSceneReplaced();
}

SceneResult SceneDocument::Open(const char* path) {
    const SceneResult result = SceneSerializer::LoadFromFile(path, m_scene, m_materials);
    if (!result.ok) {
        Log::Error("Scene: {}", result.message); // scene, path and dirty state unchanged
        return result;
    }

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
    const SceneResult result = SceneSerializer::SaveToFile(path, m_scene, m_materials);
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

void SceneDocument::MarkDirty() {
    if (isEditing && !isEditing()) return; // Stop throws play-time edits away
    m_dirty = true;
}

bool SceneDocument::HasUnsavedChanges() const {
    return m_dirty || Serialize() != m_savedText;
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
    if (m_scene) SceneSerializer::SaveToString(text, m_scene, m_materials);
    return text;
}

void SceneDocument::ResetBaseline() {
    m_savedText = Serialize();
    m_dirty     = false;
}