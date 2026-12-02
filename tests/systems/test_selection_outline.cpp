#include <doctest/doctest.h>
#include "selection_outline.hpp"
#include "scene_manager.hpp"
#include "math.hpp"

#include "support/stub_renderer.hpp"

#include <algorithm>

// ── SelectionOutline tests (Phase 15, Step 5; PBR step 6) ──────────────────
// Which meshes the outline covers, and (PBR step 6) the material each one
// carries, so the renderer can leave alpha-masked pixels out. The pixels
// themselves are the renderer's job (DrawOutline); RecordingRenderer only
// records how many meshes it got and their materials.

namespace {

const AssetID kMeshA     = {0x3333333333334333ull, 0x8333333333333333ull};
const AssetID kMeshB     = {0x4444444444444444ull, 0x8444444444444444ull};
const AssetID kUnloaded  = {0x5555555555554555ull, 0x8555555555555555ull};
const AssetID kLeaves    = {0x6666666666664666ull, 0x8666666666666666ull}; // a material asset
constexpr MeshHandle kHandleA = 7;
constexpr MeshHandle kHandleB = 9;

MeshHandle Resolve(const AssetID& mesh) {
    if (mesh == kMeshA) return kHandleA;
    if (mesh == kMeshB) return kHandleB;
    return INVALID_MESH;
}

// kLeaves is an alpha-masked material with texture handle 3; anything else
// (no material) the default
Material ResolveMaterial(const AssetID& material, const uint32_t tintOverride) {
    Material m;
    if (material == kLeaves) {
        m.texture     = 3;
        m.alphaMode   = MaterialAlphaMode::Mask;
        m.alphaCutoff = 0.4f;
    }
    m.tint = Math::CombineTint(m.tint, tintOverride);
    return m;
}

size_t CountOf(const std::vector<SelectionOutline::Item>& items, const MeshHandle mesh) {
    return static_cast<size_t>(std::count_if(items.begin(), items.end(),
                                             [&](const SelectionOutline::Item& i) { return i.mesh == mesh; }));
}

} // namespace

TEST_SUITE("SelectionOutline") {
    TEST_CASE("Nothing selected: nothing collected, no outline drawn") {
        SceneManager      scene;
        RecordingRenderer renderer;
        CHECK(SelectionOutline::Collect(&scene, Resolve, INVALID_ENTITY).empty());
        SelectionOutline::Draw(&scene, Resolve, &renderer, INVALID_ENTITY, OutlineStyle{});
        CHECK(renderer.outlineCounts.empty());
    }

    TEST_CASE("A single mesh entity, with its world transform") {
        SceneManager   scene;
        const EntityID e = scene.CreateEntity("Box");
        scene.SetMesh(e, kMeshA);
        scene.SetLocalPosition(e, {1.f, 2.f, 3.f});

        const auto items = SelectionOutline::Collect(&scene, Resolve, e);
        REQUIRE(items.size() == 1);
        CHECK(items[0].mesh == kHandleA);
        mat4 world;
        scene.GetWorldTransform(e, &world);
        CHECK(items[0].world == world);
    }

    TEST_CASE("A selected parent outlines its whole hierarchy, grandchildren included") {
        SceneManager   scene;
        const EntityID root       = scene.CreateEntity("Root"); // no mesh of its own
        const EntityID child      = scene.CreateEntity("Child");
        const EntityID grandchild = scene.CreateEntity("Grandchild");
        const EntityID other      = scene.CreateEntity("Other");
        scene.SetParent(child, root);
        scene.SetParent(grandchild, child);
        scene.SetMesh(child, kMeshA);
        scene.SetMesh(grandchild, kMeshB);
        scene.SetMesh(other, kMeshA); // not in the subtree

        const auto items = SelectionOutline::Collect(&scene, Resolve, root);
        CHECK(items.size() == 2);
        CHECK(CountOf(items, kHandleA) == 1);
        CHECK(CountOf(items, kHandleB) == 1);

        // Selecting the child covers only the child and below
        CHECK(SelectionOutline::Collect(&scene, Resolve, child).size() == 2);
        CHECK(SelectionOutline::Collect(&scene, Resolve, grandchild).size() == 1);
    }

    TEST_CASE("Entities without a mesh or with an unloaded mesh are skipped") {
        SceneManager   scene;
        const EntityID root     = scene.CreateEntity("Root");
        const EntityID unloaded = scene.CreateEntity("Unloaded");
        scene.SetParent(unloaded, root);
        scene.SetMesh(unloaded, kUnloaded);

        RecordingRenderer renderer;
        SelectionOutline::Draw(&scene, Resolve, &renderer, root, OutlineStyle{});
        CHECK(renderer.outlineCounts.empty()); // nothing to outline: no draw at all
    }

    TEST_CASE("Draw passes every collected mesh in one outline") {
        SceneManager   scene;
        const EntityID parent = scene.CreateEntity("Parent");
        const EntityID child  = scene.CreateEntity("Child");
        scene.SetParent(child, parent);
        scene.SetMesh(parent, kMeshA);
        scene.SetMesh(child, kMeshB);

        RecordingRenderer renderer;
        SelectionOutline::Draw(&scene, Resolve, &renderer, parent, OutlineStyle{});
        REQUIRE(renderer.outlineCounts.size() == 1);
        CHECK(renderer.outlineCounts[0] == 2);
    }
}

// ── Materials for the outline (PBR step 6) ─────────────────────────────────

TEST_SUITE("SelectionOutline - materials") {
    TEST_CASE("Each mesh carries its own entity's material and tint override") {
        SceneManager   scene;
        const EntityID tree   = scene.CreateEntity("Tree");
        const EntityID leaves = scene.CreateEntity("Leaves");
        scene.SetParent(leaves, tree);
        scene.SetMesh(tree, kMeshA);
        scene.SetMesh(leaves, kMeshB);
        scene.SetMaterial(leaves, kLeaves, 0x80FFFFFF);

        const auto items = SelectionOutline::Collect(&scene, Resolve, tree, ResolveMaterial);
        REQUIRE(items.size() == 2);
        for (const SelectionOutline::Item& item : items) {
            if (item.mesh == kHandleB) {
                CHECK(item.material.alphaMode == MaterialAlphaMode::Mask);
                CHECK(item.material.alphaCutoff == 0.4f);
                CHECK(item.material.texture == 3u);
                CHECK(item.material.tint == Math::CombineTint(0xFFFFFFFFu, 0x80FFFFFFu)); // half alpha
            } else {
                CHECK(item.material.alphaMode == MaterialAlphaMode::Opaque); // no material: the default
                CHECK(item.material.texture == INVALID_TEXTURE);
            }
        }
    }

    TEST_CASE("Draw hands the materials to the renderer in mesh order") {
        SceneManager   scene;
        const EntityID e = scene.CreateEntity("Bush");
        scene.SetMesh(e, kMeshA);
        scene.SetMaterial(e, kLeaves);

        RecordingRenderer renderer;
        SelectionOutline::Draw(&scene, Resolve, &renderer, e, OutlineStyle{}, ResolveMaterial);
        REQUIRE(renderer.outlineCounts.size() == 1);
        REQUIRE(renderer.outlineMaterials.size() == 1);
        CHECK(renderer.outlineMaterials[0].alphaMode == MaterialAlphaMode::Mask);
        CHECK(renderer.outlineMaterials[0].texture == 3u);
    }

    TEST_CASE("Without a material resolver no materials are passed: everything is outlined as opaque") {
        SceneManager   scene;
        const EntityID e = scene.CreateEntity("Bush");
        scene.SetMesh(e, kMeshA);
        scene.SetMaterial(e, kLeaves);

        const auto items = SelectionOutline::Collect(&scene, Resolve, e);
        REQUIRE(items.size() == 1);
        CHECK(items[0].material.alphaMode == MaterialAlphaMode::Opaque);

        RecordingRenderer renderer;
        SelectionOutline::Draw(&scene, Resolve, &renderer, e, OutlineStyle{});
        REQUIRE(renderer.outlineCounts.size() == 1);
        CHECK(renderer.outlineMaterials.empty());
    }
}