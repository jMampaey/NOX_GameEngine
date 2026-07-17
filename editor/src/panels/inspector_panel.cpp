#include "inspector_panel.hpp"
#include "math.hpp"
#include <imgui.h>
#include <cstdio>
#include <cstring>

// ── Helpers ────────────────────────────────────────────────────────────────

// Returns just the filename portion of a path (after the last / or \).
static const char* Basename(const char* path) {
    const char* name = path;
    for (const char* p = path; *p; ++p)
        if (*p == '/' || *p == '\\') name = p + 1;
    return name;
}

// ── Draw ───────────────────────────────────────────────────────────────────

void InspectorPanel::Draw() {
    if (!ImGui::Begin("Inspector")) {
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

        ImGui::Spacing();
        DrawMaterialSection(selected);
    }

    ImGui::Spacing();
    DrawMaterialLibrarySection();

    ImGui::End();
}

// ── Transform ──────────────────────────────────────────────────────────────

void InspectorPanel::DrawTransformSection(const EntityID selected) {
    if (!ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen))
        return;

    vec3 pos = {}, rot = {}, scale = {1.f, 1.f, 1.f};
    m_scene->GetLocalTransform(selected, &pos, &rot, &scale);

    float pos_f[3]   = {pos.x,   pos.y,   pos.z};
    float rot_f[3]   = {rot.x,   rot.y,   rot.z};
    float scale_f[3] = {scale.x, scale.y, scale.z};

    if (ImGui::DragFloat3("Position", pos_f, 0.1f))
        m_scene->SetLocalPosition(selected, {pos_f[0], pos_f[1], pos_f[2]});

    if (ImGui::DragFloat3("Rotation", rot_f, 0.1f))
        m_scene->SetLocalRotation(selected, {rot_f[0], rot_f[1], rot_f[2]});

    if (ImGui::DragFloat3("Scale", scale_f, 0.01f))
        m_scene->SetLocalScale(selected, {scale_f[0], scale_f[1], scale_f[2]});
}

// ── Per-entity material slot ───────────────────────────────────────────────

void InspectorPanel::DrawMaterialSection(const EntityID selected) {
    if (!ImGui::CollapsingHeader("Material", ImGuiTreeNodeFlags_DefaultOpen))
        return;

    if (!m_materialRegistry) {
        ImGui::TextDisabled("No MaterialRegistry");
        return;
    }

    // Read current assignment
    MaterialHandle currentHandle = INVALID_MATERIAL;
    uint32_t       currentTint   = 0xFFFFFFFF;
    m_scene->GetMaterial(selected, &currentHandle, &currentTint);

    // Resolve display name for the combo preview
    const MaterialAsset* currentAsset = m_materialRegistry->Get(currentHandle);
    const char* previewName = currentAsset ? currentAsset->name : "None";

    // ── Material picker combo ──────────────────────────────────────────────
    ImGui::Text("Material");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.f);

    if (ImGui::BeginCombo("##mat_combo", previewName)) {
        // "None" option — removes the material assignment
        if (ImGui::Selectable("None", currentHandle == INVALID_MATERIAL)) {
            m_scene->SetMaterial(selected, INVALID_MATERIAL);
        }

        m_materialRegistry->ForEach([&](MaterialHandle h, const MaterialAsset& asset) {
            const bool isSelected = (h == currentHandle);
            char label[96];
            snprintf(label, sizeof(label), "%s##%u", asset.name, h);
            if (ImGui::Selectable(label, isSelected))
                m_scene->SetMaterial(selected, h, currentTint);
            if (isSelected)
                ImGui::SetItemDefaultFocus();
        });

        ImGui::EndCombo();
    }

    // Show texture name if the current material has one
    if (currentAsset && m_textureRegistry) {
        const Material& mat = currentAsset->mat;
        if (mat.texture != INVALID_TEXTURE) {
            // Find the path for this texture handle
            const char* texName = nullptr;
            m_textureRegistry->ForEach([&](const char* path, TextureHandle h) {
                if (h == mat.texture) texName = Basename(path);
            });
            if (texName) {
                ImGui::TextDisabled("  Texture: %s", texName);
            }
        } else {
            ImGui::TextDisabled("  Texture: none (white fallback)");
        }
    }

    // ── Per-entity tint override ───────────────────────────────────────────
    ImGui::Spacing();
    ImGui::Text("Tint override");

    // Unpack RGBA8 → float[4] for ImGui (layout: R G B A stored as 0xAABBGGRR)
    float tintF[4] = {
        ((currentTint >>  0) & 0xFF) / 255.f,  // R
        ((currentTint >>  8) & 0xFF) / 255.f,  // G
        ((currentTint >> 16) & 0xFF) / 255.f,  // B
        ((currentTint >> 24) & 0xFF) / 255.f,  // A
    };

    ImGui::SetNextItemWidth(-1.f);
    if (ImGui::ColorEdit4("##tint", tintF, ImGuiColorEditFlags_AlphaBar)) {
        // Repack float[4] → RGBA8
        const auto r = static_cast<uint32_t>(tintF[0] * 255.f + 0.5f);
        const auto g = static_cast<uint32_t>(tintF[1] * 255.f + 0.5f);
        const auto b = static_cast<uint32_t>(tintF[2] * 255.f + 0.5f);
        const auto a = static_cast<uint32_t>(tintF[3] * 255.f + 0.5f);
        const uint32_t newTint = (a << 24) | (b << 16) | (g << 8) | r;
        m_scene->SetMaterial(selected, currentHandle, newTint);
    }
}

// ── Material library ───────────────────────────────────────────────────────

void InspectorPanel::DrawMaterialLibrarySection() {
    if (!ImGui::CollapsingHeader("Material Library"))
        return;

    if (!m_materialRegistry) {
        ImGui::TextDisabled("No MaterialRegistry");
        return;
    }

    // "New Material" button — creates a default white entry
    if (ImGui::Button("+ New Material"))
        m_materialRegistry->Create("New Material");

    ImGui::Spacing();

    // Collect handles to iterate safely (ForEach doesn't allow mutations inside)
    static MaterialHandle handles[MATERIAL_REGISTRY_CAPACITY];
    static char           names[MATERIAL_REGISTRY_CAPACITY][64];
    uint32_t count = 0;

    m_materialRegistry->ForEach([&](MaterialHandle h, const MaterialAsset& asset) {
        if (count < MATERIAL_REGISTRY_CAPACITY) {
            handles[count] = h;
            strncpy_s(names[count], sizeof(names[count]), asset.name, sizeof(names[count]) - 1);
            ++count;
        }
    });

    MaterialHandle toDelete = INVALID_MATERIAL;

    for (uint32_t i = 0; i < count; ++i) {
        ImGui::PushID(static_cast<int>(handles[i]));

        // Rename input
        ImGui::SetNextItemWidth(-60.f);
        if (ImGui::InputText("##name", names[i], sizeof(names[i]),
                             ImGuiInputTextFlags_EnterReturnsTrue)) {
            m_materialRegistry->Rename(handles[i], names[i]);
        }

        ImGui::SameLine();
        if (ImGui::SmallButton("Delete"))
            toDelete = handles[i];

        ImGui::PopID();
    }

    if (toDelete != INVALID_MATERIAL)
        m_materialRegistry->Destroy(toDelete);
}