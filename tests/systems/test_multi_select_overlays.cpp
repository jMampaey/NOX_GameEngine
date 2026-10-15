#include <doctest/doctest.h>
#include "selection_outline.hpp"
#include "billboards.hpp"
#include "billboard_icons.hpp"
#include "editor_icons.hpp"
#include "scene_manager.hpp"
#include "math.hpp"

#include "support/stub_renderer.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

// ── Multi-select overlays (roadmap: Multi-select, step 3) ──────────────────
// The Scene view's outline and billboard tint cover the whole selection.
// The light / camera shapes are the existing Gizmos::ShapesFor per selected
// entity (test_gizmo_shapes.cpp covers one entity's shapes).

using namespace nox::editor;
namespace Icons = nox::editor::EditorIcons;

namespace {

const AssetID kMeshA = {0x6666666666664666ull, 0x8666666666666666ull};
const AssetID kMeshB = {0x7777777777774777ull, 0x8777777777777777ull};
constexpr MeshHandle kHandleA = 3;
constexpr MeshHandle kHandleB = 5;

MeshHandle Resolve(const AssetID& mesh) {
    if (mesh == kMeshA) return kHandleA;
    if (mesh == kMeshB) return kHandleB;
    return INVALID_MESH;
}

std::vector<uint8_t> LoadLucide() {
    const std::filesystem::path path = std::filesystem::path(NOX_EDITOR_RESOURCE_DIR) / "fonts" / "lucide.ttf";
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

EntityBillboard Icon(const EntityID e) {
    EntityBillboard b;
    b.entity = e;
    b.icon   = Icons::Entity;
    return b;
}

} // namespace

TEST_SUITE("Multi-select overlays") {
    TEST_CASE("The outline covers every selected entity and its children") {
        SceneManager   scene;
        const EntityID a      = scene.CreateEntity("A");
        const EntityID b      = scene.CreateEntity("B");
        const EntityID bChild = scene.CreateEntity("BChild");
        const EntityID other  = scene.CreateEntity("Other");
        scene.SetParent(bChild, b);
        scene.SetMesh(a, kMeshA);
        scene.SetMesh(b, kMeshB);
        scene.SetMesh(bChild, kMeshA);
        scene.SetMesh(other, kMeshA); // not selected

        const auto items = SelectionOutline::Collect(&scene, Resolve, std::vector<EntityID>{a, b});
        CHECK(items.size() == 3);

        RecordingRenderer renderer;
        SelectionOutline::Draw(&scene, Resolve, &renderer, std::vector<EntityID>{a, b}, OutlineStyle{});
        REQUIRE(renderer.outlineCounts.size() == 1); // one outline for the whole selection
        CHECK(renderer.outlineCounts[0] == 3);
    }

    TEST_CASE("A selected parent and its selected child are outlined once") {
        SceneManager   scene;
        const EntityID parent     = scene.CreateEntity("Parent");
        const EntityID child      = scene.CreateEntity("Child");
        const EntityID grandchild = scene.CreateEntity("Grandchild");
        scene.SetParent(child, parent);
        scene.SetParent(grandchild, child);
        scene.SetMesh(parent, kMeshA);
        scene.SetMesh(child, kMeshB);
        scene.SetMesh(grandchild, kMeshA);

        // Both orders: child first, then the parent that also covers it
        CHECK(SelectionOutline::Collect(&scene, Resolve, std::vector<EntityID>{child, parent}).size() == 3);
        CHECK(SelectionOutline::Collect(&scene, Resolve, std::vector<EntityID>{parent, grandchild}).size() == 3);
    }

    TEST_CASE("An empty selection or invalid entries outline nothing") {
        SceneManager      scene;
        RecordingRenderer renderer;
        CHECK(SelectionOutline::Collect(&scene, Resolve, std::vector<EntityID>{}).empty());
        CHECK(SelectionOutline::Collect(&scene, Resolve, std::vector<EntityID>{INVALID_ENTITY}).empty());
        SelectionOutline::Draw(&scene, Resolve, &renderer, std::vector<EntityID>{}, OutlineStyle{});
        CHECK(renderer.outlineCounts.empty());
    }

    TEST_CASE("Every selected billboard gets the selection tint, the rest stay white") {
        const std::vector<uint8_t> ttf = LoadLucide();
        REQUIRE_FALSE(ttf.empty());

        RecordingRenderer  renderer;
        BillboardIconAtlas atlas;
        REQUIRE(atlas.Build(&renderer, ttf.data(), ttf.size(), {Icons::CodepointOf(Icons::Entity)}, 32.f));

        const std::vector<EntityBillboard> icons = {Icon(1), Icon(2), Icon(3)};
        std::vector<Billboard>             items;
        Billboards::ToRendererItems(icons, atlas, 32.f, std::vector<EntityID>{1, 3}, items);
        REQUIRE(items.size() == 3);
        CHECK(items[0].tint == Billboards::kSelectedTint);
        CHECK(items[1].tint == Billboards::kTint);
        CHECK(items[2].tint == Billboards::kSelectedTint);

        // The one-entity form still works the same
        Billboards::ToRendererItems(icons, atlas, 32.f, EntityID{2}, items);
        REQUIRE(items.size() == 3);
        CHECK(items[0].tint == Billboards::kTint);
        CHECK(items[1].tint == Billboards::kSelectedTint);
        CHECK(items[2].tint == Billboards::kTint);
    }
}