#include "inspector_panel.hpp"
#include "panel_utils.hpp"
#include "math.hpp"
#include <imgui.h>

#include <algorithm>
#include <vector>

namespace {
    const ImVec4 kWarning = {1.00f, 0.80f, 0.30f, 1.f};
}

void InspectorPanel::Draw() {
    if (!ImGui::Begin(GetName(), OpenFlag())) {
        ImGui::End();
        return;
    }

    const EntityID selected = m_treePanel ? m_treePanel->GetSelected() : INVALID_ENTITY;

    if (!m_scene || selected == INVALID_ENTITY) {
        ImGui::TextDisabled("Nothing selected");
    } else {
        char name[64];
        m_scene->GetEntityName(selected, name, sizeof(name));
        ImGui::TextUnformatted(name);
        ImGui::Separator();

        DrawTransformSection(selected);
        DrawMeshSection(selected);
        DrawMaterialSection(selected);
        DrawRigidBodySection(selected);
        DrawCameraSection(selected);
        DrawDebugShowcaseSection(selected);
    }

    ImGui::End();
}

// ── Transform ──────────────────────────────────────────────────────────────

void InspectorPanel::DrawTransformSection(const EntityID selected) {
    if (!ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) return;

    vec3 pos = {}, rot = {}, scale = {1.f, 1.f, 1.f};
    m_scene->GetLocalTransform(selected, &pos, &rot, &scale);

    float pos_f[3]   = {pos.x,   pos.y,   pos.z};
    float rot_f[3]   = {rot.x,   rot.y,   rot.z};
    float scale_f[3] = {scale.x, scale.y, scale.z};

    bool edited = false;
    if (ImGui::DragFloat3("Position", pos_f, 0.1f)) {
        m_scene->SetLocalPosition(selected, {pos_f[0], pos_f[1], pos_f[2]});
        edited = true;
    }

    if (ImGui::DragFloat3("Rotation", rot_f, 0.1f)) {
        m_scene->SetLocalRotation(selected, {rot_f[0], rot_f[1], rot_f[2]});
        edited = true;
    }

    if (ImGui::DragFloat3("Scale", scale_f, 0.01f)) {
        m_scene->SetLocalScale(selected, {scale_f[0], scale_f[1], scale_f[2]});
        edited = true;
    }

    // While playing, move the physics body along — the inspector knows it made
    // an edit, so no guessing from float comparisons (Phase 14, Step 3)
    if (edited && m_play) m_play->OnTransformEdited(selected);
    if (edited) MarkDirty();
}

// ── Per-entity material ────────────────────────────────────────────────────

void InspectorPanel::DrawMaterialSection(const EntityID selected) {
    if (!m_materialRegistry) return;

    ImGui::Spacing();
    if (!ImGui::CollapsingHeader("Material", ImGuiTreeNodeFlags_DefaultOpen)) return;

    MaterialHandle current = INVALID_MATERIAL;
    uint32_t       tint    = 0xFFFFFFFF;
    m_scene->GetMaterial(selected, &current, &tint);

    const MaterialAsset* currentAsset = m_materialRegistry->Get(current);
    const char* preview = currentAsset ? currentAsset->name : "(none)";

    // "##picker" keeps the displayed label "Material" but gives the combo a
    // different ID from the "Material" collapsing header above — same label in
    // the same ID scope hashes to the same ID and ImGui flags a conflict.
    if (ImGui::BeginCombo("Material##picker", preview)) {
        if (ImGui::Selectable("(none)", current == INVALID_MATERIAL)) {
            m_scene->SetMaterial(selected, INVALID_MATERIAL); // removes the component
            MarkDirty();
        }

        m_materialRegistry->ForEach([&](const MaterialHandle handle, const MaterialAsset& asset) {
            ImGui::PushID(static_cast<int>(handle)); // names are not unique; handles are
            // Keep the entity's tint override when switching material
            if (ImGui::Selectable(asset.name, handle == current)) {
                m_scene->SetMaterial(selected, handle, tint);
                MarkDirty();
            }
            ImGui::PopID();
        });
        ImGui::EndCombo();
    }

    // The tint override lives on the MaterialComponent, so it only exists
    // while a material is assigned.
    if (current == INVALID_MATERIAL) {
        ImGui::TextDisabled("No material — renders with the white fallback");
        return;
    }

    float tint_f[4];
    PanelUtils::UnpackTint(tint, tint_f);
    if (ImGui::ColorEdit4("Tint override", tint_f)) {
        m_scene->SetMaterial(selected, current, PanelUtils::PackTint(tint_f));
        MarkDirty();
    }

    if (!currentAsset) {
        ImGui::TextDisabled("Assigned material was deleted — using the white fallback");
        return;
    }

    // The material's texture asset was deleted (Revision 9): it draws untextured
    if (currentAsset->texture.IsValid() && m_assetDatabase && !m_assetDatabase->Find(currentAsset->texture))
        ImGui::TextColored(kWarning, "Texture asset %s no longer exists - drawn untextured",
                           AssetName(currentAsset->texture).c_str());
}

// ── Mesh ───────────────────────────────────────────────────────────────────

void InspectorPanel::DrawMeshSection(const EntityID selected) {
    ImGui::Spacing();
    if (!ImGui::CollapsingHeader("Mesh", ImGuiTreeNodeFlags_DefaultOpen)) return;

    AssetID current;
    const bool hasMesh = m_scene->GetMesh(selected, &current);
    const std::string preview = hasMesh ? AssetName(current) : "(none)";

    if (ImGui::BeginCombo("Mesh##picker", preview.c_str())) {
        if (ImGui::Selectable("(none)", !hasMesh)) {
            m_scene->SetMesh(selected, INVALID_ASSET);
            MarkDirty();
        }

        if (m_assetDatabase) {
            // Collect first: selecting writes to the scene and the registry,
            // never while iterating the database
            std::vector<const AssetRecord*> meshes;
            m_assetDatabase->ForEach(AssetType::Mesh, [&](const AssetRecord& r) { meshes.push_back(&r); });
            std::sort(meshes.begin(), meshes.end(),
                      [](const AssetRecord* a, const AssetRecord* b) { return a->sourcePath < b->sourcePath; });

            for (size_t i = 0; i < meshes.size(); ++i) {
                const AssetRecord& record = *meshes[i];
                ImGui::PushID(static_cast<int>(i)); // two assets may share a file name
                const bool picked = ImGui::Selectable(AssetDatabase::DisplayName(record).c_str(),
                                                      hasMesh && record.id == current);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", record.sourcePath.c_str());
                ImGui::PopID();

                if (picked) {
                    m_scene->SetMesh(selected, record.id);
                    // Loaded at the next FlushPending — this panel runs mid-frame
                    if (m_meshRegistry) m_meshRegistry->Request(record.id);
                    MarkDirty();
                }
            }
        }
        ImGui::EndCombo();
    }

    // A reference to an asset that was deleted (Revision 9): not drawn, no error
    if (hasMesh && m_assetDatabase && !m_assetDatabase->Find(current))
        ImGui::TextColored(kWarning, "Mesh asset %s no longer exists - not drawn", AssetName(current).c_str());
}

// ── Rigidbody ──────────────────────────────────────────────────────────────

void InspectorPanel::DrawRigidBodySection(const EntityID selected) {
    ImGui::Spacing();
    if (!ImGui::CollapsingHeader("Rigidbody", ImGuiTreeNodeFlags_DefaultOpen)) return;

    // Bodies are created from these settings when Play starts; changing them
    // mid-play wouldn't reach the running body
    const bool playing = m_play && !m_play->IsEditing();
    ImGui::BeginDisabled(playing);

    RigidBodyDesc desc;
    if (!m_scene->GetRigidBody(selected, &desc)) {
        if (ImGui::Button("Add Rigidbody")) {
            const RigidBodyDesc defaults; // a dynamic 1 kg box, half-extent 0.5
            m_scene->SetRigidBody(selected, &defaults);
            MarkDirty();
        }
        ImGui::EndDisabled();
        if (playing) ImGui::TextDisabled("Stop playing to change rigidbodies");
        return;
    }

    bool changed = false;

    static const char* kShapes[]  = {"Box", "Sphere", "Capsule"};
    static const char* kMotions[] = {"Static", "Dynamic", "Kinematic"};

    int shape = static_cast<int>(desc.shape);
    if (ImGui::Combo("Shape", &shape, kShapes, IM_ARRAYSIZE(kShapes))) {
        desc.shape = static_cast<ShapeType>(shape);
        changed    = true;
    }

    // Only the sizes the shape uses; the others keep their values
    constexpr float kMinSize = 0.001f;
    switch (desc.shape) {
        case ShapeType::Box: {
            float half[3] = {desc.halfExtents.x, desc.halfExtents.y, desc.halfExtents.z};
            if (ImGui::DragFloat3("Half extents", half, 0.01f, kMinSize, 1000.f)) {
                desc.halfExtents = {half[0], half[1], half[2]};
                changed          = true;
            }
            break;
        }
        case ShapeType::Sphere:
            changed |= ImGui::DragFloat("Radius", &desc.radius, 0.01f, kMinSize, 1000.f);
            break;
        case ShapeType::Capsule:
            changed |= ImGui::DragFloat("Radius", &desc.radius, 0.01f, kMinSize, 1000.f);
            changed |= ImGui::DragFloat("Half height", &desc.halfHeight, 0.01f, kMinSize, 1000.f);
            break;
    }

    int motion = static_cast<int>(desc.motion);
    if (ImGui::Combo("Motion", &motion, kMotions, IM_ARRAYSIZE(kMotions))) {
        desc.motion = static_cast<MotionType>(motion);
        changed     = true;
    }

    if (desc.motion != MotionType::Static)
        changed |= ImGui::DragFloat("Mass (kg)", &desc.mass, 0.05f, kMinSize, 100000.f);

    if (changed) {
        m_scene->SetRigidBody(selected, &desc);
        MarkDirty();
    }

    if (ImGui::Button("Remove Rigidbody")) {
        m_scene->SetRigidBody(selected, nullptr);
        MarkDirty();
    }

    ImGui::EndDisabled();
    if (playing) ImGui::TextDisabled("Stop playing to change rigidbodies");

    // Decision 9: only root entities are simulated
    if (m_scene->GetParent(selected) != INVALID_ENTITY)
        ImGui::TextColored(kWarning, "Not simulated: only root entities get a physics body");
}

// ── Camera ─────────────────────────────────────────────────────────────────

void InspectorPanel::DrawCameraSection(const EntityID selected) {
    ImGui::Spacing();
    if (!ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen)) return;

    // Unlike rigidbodies, camera settings apply live, so they stay editable in
    // Play mode (like the transform; Stop restores the authored values)
    CameraDesc desc;
    if (!m_scene->GetCamera(selected, &desc)) {
        if (ImGui::Button("Add Camera")) {
            CameraDesc defaults; // 60 degrees, 0.1 - 1000
            // The first camera in a scene becomes primary; later ones don't
            // steal the Game view
            defaults.primary = m_scene->GetPrimaryCamera() == INVALID_ENTITY;
            m_scene->SetCamera(selected, &defaults);
            MarkDirty();
        }
        return;
    }

    bool changed = false;
    changed |= ImGui::DragFloat("Field of view", &desc.fovYDegrees, 0.25f, 1.f, 179.f, "%.1f deg");

    // Near stays above 0 and below far; far stays above near
    constexpr float kMinNear = 0.001f;
    changed |= ImGui::DragFloat("Near plane", &desc.nearPlane, 0.01f, kMinNear, desc.farPlane - 0.01f, "%.3f");
    changed |= ImGui::DragFloat("Far plane", &desc.farPlane, 1.f, desc.nearPlane + 0.01f, 1000000.f, "%.1f");
    changed |= ImGui::Checkbox("Primary", &desc.primary);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The Game view looks through the primary camera");

    if (changed) {
        m_scene->SetCamera(selected, &desc);
        MarkDirty();
    }

    if (ImGui::Button("Remove Camera")) {
        m_scene->SetCamera(selected, nullptr);
        MarkDirty();
        return;
    }

    // Several primaries: say which one actually wins
    uint32_t       primaryCount = 0;
    const EntityID active       = m_scene->GetPrimaryCamera(&primaryCount);
    if (desc.primary && primaryCount > 1) {
        char activeName[64] = {};
        m_scene->GetEntityName(active, activeName, sizeof(activeName));
        ImGui::PushTextWrapPos(0.f);
        if (active == selected)
            ImGui::TextColored(kWarning, "%u primary cameras - this one is used (lowest entity ID)", primaryCount);
        else
            ImGui::TextColored(kWarning, "%u primary cameras - '%s' is used instead of this one", primaryCount,
                               activeName);
        ImGui::PopTextWrapPos();
    } else if (!desc.primary && active == INVALID_ENTITY) {
        ImGui::TextColored(kWarning, "No primary camera in the scene - the Game view has nothing to show");
    }
}

// ── Debug showcase ─────────────────────────────────────────────────────────

void InspectorPanel::DrawDebugShowcaseSection(const EntityID selected) {
    ImGui::Spacing();
    // Closed by default: a tool for the showcase scene, not everyday editing
    if (!ImGui::CollapsingHeader("Debug Showcase")) return;

    ImGui::PushTextWrapPos(0.f);
    if (!m_scene->HasDebugShowcase(selected)) {
        ImGui::TextDisabled("game.dll draws its debug-draw demo around an entity with this marker, in Play mode.");
        if (ImGui::Button("Add Debug Showcase")) {
            m_scene->SetDebugShowcase(selected, true);
            MarkDirty();
        }
        ImGui::PopTextWrapPos();
        return;
    }

    ImGui::TextDisabled("The debug-draw demo is centred on this entity in Play mode.");
    if (const EntityID active = m_scene->FindDebugShowcase(); active != selected) {
        char activeName[64] = {};
        m_scene->GetEntityName(active, activeName, sizeof(activeName));
        ImGui::TextColored(kWarning, "Several showcase entities - '%s' is used instead of this one", activeName);
    }
    if (ImGui::Button("Remove Debug Showcase")) {
        m_scene->SetDebugShowcase(selected, false);
        MarkDirty();
    }
    ImGui::PopTextWrapPos();
}

std::string InspectorPanel::AssetName(const AssetID& id) const {
    if (m_assetDatabase)
        if (const AssetRecord* record = m_assetDatabase->Find(id)) return AssetDatabase::DisplayName(*record);

    char uuid[AssetID::kStringSize];
    id.ToString(uuid, sizeof(uuid));
    return std::string(uuid, 8) + "...";
}