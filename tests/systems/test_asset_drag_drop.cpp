#include <doctest/doctest.h>
#include "asset_drag_drop.hpp"

#include <cmath>
#include <cstring>
#include <string>

// ── Asset drag and drop rules (Phase 18, Step 4) ───────────────────────────
// The payload and the drop rules without ImGui: which targets accept which
// drags, and where Scene view drops land.

namespace {
    AssetID Id(const uint64_t n) {
        AssetID id;
        id.hi = 0x2000 + n;
        id.lo = n;
        return id;
    }

    bool Near(const vec3& a, const vec3& b) {
        return std::fabs(a.x - b.x) < 1e-4f && std::fabs(a.y - b.y) < 1e-4f && std::fabs(a.z - b.z) < 1e-4f;
    }
}

TEST_SUITE("AssetDragDrop") {

    TEST_CASE("Add fills the payload up to its limit and keeps names") {
        AssetDragPayload payload;
        REQUIRE(AssetDragDrop::Add(payload, DraggedKind::Mesh, Id(1), "crate"));
        CHECK(payload.count == 1);
        CHECK(std::strcmp(payload.items[0].name, "crate") == 0);

        for (uint32_t i = 1; i < kMaxDraggedAssets; ++i) REQUIRE(AssetDragDrop::Add(payload, DraggedKind::Mesh, Id(i), ""));
        CHECK_FALSE(AssetDragDrop::Add(payload, DraggedKind::Mesh, Id(99), "one too many"));
        CHECK(payload.count == kMaxDraggedAssets);
    }

    TEST_CASE("A long name is cut, never overflows") {
        AssetDragPayload payload;
        const std::string long_name(200, 'x');
        REQUIRE(AssetDragDrop::Add(payload, DraggedKind::Mesh, Id(1), long_name.c_str()));
        CHECK(std::strlen(payload.items[0].name) == sizeof(payload.items[0].name) - 1);
    }

    TEST_CASE("An AssetID field takes exactly one asset of its own type") {
        AssetDragPayload mesh, texture, two, scene;
        AssetDragDrop::Add(mesh, DraggedKind::Mesh, Id(1), "crate");
        AssetDragDrop::Add(texture, DraggedKind::Texture, Id(2), "wood");
        AssetDragDrop::Add(two, DraggedKind::Mesh, Id(1), "crate");
        AssetDragDrop::Add(two, DraggedKind::Mesh, Id(3), "barrel");
        AssetDragDrop::Add(scene, DraggedKind::Scene, INVALID_ASSET, "default");

        AssetID out;
        CHECK(AssetDragDrop::AcceptsField(mesh, AssetType::Mesh, &out));
        CHECK(out == Id(1));
        CHECK(AssetDragDrop::AcceptsField(texture, AssetType::Texture, &out));
        CHECK(out == Id(2));

        CHECK_FALSE(AssetDragDrop::AcceptsField(mesh, AssetType::Texture, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsField(texture, AssetType::Mesh, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsField(two, AssetType::Mesh, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsField(scene, AssetType::Mesh, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsField(AssetDragPayload{}, AssetType::Mesh, &out));
    }

    TEST_CASE("The Scene view takes meshes only, any number") {
        AssetDragPayload meshes, mixed, folder;
        AssetDragDrop::Add(meshes, DraggedKind::Mesh, Id(1), "a");
        AssetDragDrop::Add(meshes, DraggedKind::Mesh, Id(2), "b");
        AssetDragDrop::Add(mixed, DraggedKind::Mesh, Id(1), "a");
        AssetDragDrop::Add(mixed, DraggedKind::Scene, INVALID_ASSET, "level");
        AssetDragDrop::Add(folder, DraggedKind::Folder, INVALID_ASSET, "props");

        CHECK(AssetDragDrop::AcceptsSceneView(meshes));
        CHECK_FALSE(AssetDragDrop::AcceptsSceneView(mixed));
        CHECK_FALSE(AssetDragDrop::AcceptsSceneView(folder));
        CHECK_FALSE(AssetDragDrop::AcceptsSceneView(AssetDragPayload{}));
    }

    TEST_CASE("A Scene Tree entity takes exactly one mesh") {
        AssetDragPayload mesh, texture;
        AssetDragDrop::Add(mesh, DraggedKind::Mesh, Id(5), "lamp");
        AssetDragDrop::Add(texture, DraggedKind::Texture, Id(6), "wood");
        AssetID out;
        CHECK(AssetDragDrop::AcceptsEntity(mesh, &out));
        CHECK(out == Id(5));
        CHECK_FALSE(AssetDragDrop::AcceptsEntity(texture, &out));
    }

    TEST_CASE("A material dropped onto an entity: exactly one material") {
        AssetDragPayload material, two, mesh, texture;
        AssetDragDrop::Add(material, DraggedKind::Material, Id(7), "stone");
        AssetDragDrop::Add(two, DraggedKind::Material, Id(7), "stone");
        AssetDragDrop::Add(two, DraggedKind::Material, Id(8), "brick");
        AssetDragDrop::Add(mesh, DraggedKind::Mesh, Id(1), "crate");
        AssetDragDrop::Add(texture, DraggedKind::Texture, Id(2), "wood");

        AssetID out;
        CHECK(AssetDragDrop::AcceptsEntityMaterial(material, &out));
        CHECK(out == Id(7));
        CHECK_FALSE(AssetDragDrop::AcceptsEntityMaterial(two, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsEntityMaterial(mesh, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsEntityMaterial(texture, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsEntityMaterial(AssetDragPayload{}, &out));

        // A material is not a mesh drop and vice versa: the targets never mix them up
        CHECK_FALSE(AssetDragDrop::AcceptsSceneView(material));
        CHECK_FALSE(AssetDragDrop::AcceptsEntity(material, &out));
        CHECK(AssetDragDrop::AcceptsField(material, AssetType::Material, &out));
        CHECK_FALSE(AssetDragDrop::AcceptsField(material, AssetType::Mesh, &out));
    }

    TEST_CASE("DropPoint: hit, then ground plane, then the fallback distance") {
        const Ray down = {{0.f, 10.f, 0.f}, {0.f, -1.f, 0.f}};
        CHECK(Near(AssetDragDrop::DropPoint(down, 4.f), {0.f, 6.f, 0.f}));   // hit an entity 4 m away
        CHECK(Near(AssetDragDrop::DropPoint(down, -1.f), {0.f, 0.f, 0.f}));  // no hit: the ground

        const float s = std::sqrt(0.5f);
        const Ray   slanted = {{0.f, 2.f, 0.f}, {0.f, -s, s}};
        CHECK(Near(AssetDragDrop::DropPoint(slanted, -1.f), {0.f, 0.f, 2.f}));

        const Ray up = {{0.f, 2.f, 0.f}, {0.f, s, s}}; // never reaches the ground
        CHECK(Near(AssetDragDrop::DropPoint(up, -1.f), {0.f, 2.f + 10.f * s, 10.f * s}));

        const Ray flat = {{0.f, 2.f, 0.f}, {0.f, 0.f, 1.f}}; // parallel to the ground
        CHECK(Near(AssetDragDrop::DropPoint(flat, -1.f), {0.f, 2.f, 10.f}));

        const Ray distant = {{0.f, 1.f, 0.f}, {0.f, -0.001f, 1.f}}; // ground ~1000 m away: too far
        CHECK(AssetDragDrop::DropPoint(distant, -1.f, 500.f).z == doctest::Approx(10.f).epsilon(0.01));
    }

    TEST_CASE("SpreadPositions centres the row on the drop point") {
        const auto one = AssetDragDrop::SpreadPositions({1.f, 0.f, 1.f}, {1.f, 0.f, 0.f}, 1, 2.f);
        REQUIRE(one.size() == 1);
        CHECK(Near(one[0], {1.f, 0.f, 1.f}));

        const auto three = AssetDragDrop::SpreadPositions({0.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, 3, 2.f);
        REQUIRE(three.size() == 3);
        CHECK(Near(three[0], {0.f, 0.f, -2.f}));
        CHECK(Near(three[1], {0.f, 0.f, 0.f}));
        CHECK(Near(three[2], {0.f, 0.f, 2.f}));

        CHECK(AssetDragDrop::SpreadPositions({}, {1.f, 0.f, 0.f}, 0, 2.f).empty());
    }

    TEST_CASE("GroundRight is horizontal and perpendicular to the view") {
        CHECK(Near(AssetDragDrop::GroundRight({{}, {0.f, 0.f, 1.f}}), {1.f, 0.f, 0.f}));  // looking +Z
        CHECK(Near(AssetDragDrop::GroundRight({{}, {1.f, 0.f, 0.f}}), {0.f, 0.f, -1.f})); // looking +X
        const float s = std::sqrt(0.5f);
        CHECK(Near(AssetDragDrop::GroundRight({{}, {0.f, -s, s}}), {1.f, 0.f, 0.f}));     // tilted down
        CHECK(Near(AssetDragDrop::GroundRight({{}, {0.f, -1.f, 0.f}}), {1.f, 0.f, 0.f})); // straight down
    }
}