#include <doctest/doctest.h>
#include "entity_uuid.hpp"
#include "scene_serializer.hpp"
#include "scene_manager.hpp"

#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

// ── Entity UUIDs (Phase 20, Step 1) ────────────────────────────────────────
// Every entity has a UUID that survives save → load and an undo restore
// (LoadAdditiveFromString with UUIDMode::Keep), while copies get new ones.
// Real SceneManager and serializer, no registries, no renderer.

namespace {

std::string Save(IScene& scene) {
    std::string text;
    REQUIRE(SceneSerializer::SaveToString(text, &scene).ok);
    return text;
}

SceneResult Load(IScene& scene, const std::string& text) {
    return SceneSerializer::LoadFromString(text.data(), text.size(), &scene);
}

std::string Text(const EntityUUID& uuid) {
    char text[EntityUUID::kStringSize];
    REQUIRE(uuid.ToString(text, sizeof(text)));
    return text;
}

std::vector<EntityID> All(IScene& scene) {
    std::vector<EntityID> all(scene.GetAllEntities(nullptr, 0));
    if (!all.empty()) scene.GetAllEntities(all.data(), static_cast<uint32_t>(all.size()));
    return all;
}

std::string NameOf(IScene& scene, const EntityID entity) {
    char name[64] = {};
    scene.GetEntityName(entity, name, sizeof(name));
    return name;
}

// Root "Group" with children A (with grandchild A1) and B, plus a separate root "Other"
struct SmallScene {
    SceneManager scene;
    EntityID     group = INVALID_ENTITY, a = INVALID_ENTITY, a1 = INVALID_ENTITY, b = INVALID_ENTITY,
                 other = INVALID_ENTITY;

    SmallScene() {
        group = scene.CreateEntity("Group");
        a     = scene.CreateEntity("A");
        a1    = scene.CreateEntity("A1");
        b     = scene.CreateEntity("B");
        other = scene.CreateEntity("Other");
        scene.SetParent(a, group);
        scene.SetParent(b, group);
        scene.SetParent(a1, a);
        scene.SetSiblingOrder(group, 0);
        scene.SetSiblingOrder(other, 1);
        scene.SetSiblingOrder(a, 0);
        scene.SetSiblingOrder(b, 1);
        scene.SetLocalPosition(a1, {1.f, 2.f, 3.f});
    }
};

// Destroys an entity and its whole subtree (children first)
void DestroySubtree(IScene& scene, const EntityID root) {
    uint32_t count = 0;
    scene.GetChildren(root, nullptr, 0, &count);
    std::vector<EntityID> children(count);
    if (count > 0) scene.GetChildren(root, children.data(), count, &count);
    for (const EntityID child : children) DestroySubtree(scene, child);
    scene.DestroyEntity(root);
}

// Removes the n-th (0-based) line that contains "uuid" from saved text
std::string WithoutUUIDLine(std::string text, const int n) {
    size_t at = 0;
    for (int i = 0; i <= n; ++i) {
        at = text.find("\"uuid\"", i == 0 ? 0 : at + 1);
        REQUIRE(at != std::string::npos);
    }
    const size_t begin = text.rfind('\n', at) + 1;
    const size_t end   = text.find('\n', at) + 1;
    return text.erase(begin, end - begin);
}

// The same scene text as a version-3 file: no UUIDs anywhere
std::string AsVersion3(std::string text) {
    while (text.find("\"uuid\"") != std::string::npos) text = WithoutUUIDLine(text, 0);
    const size_t version = text.find(R"("version": 4)");
    REQUIRE(version != std::string::npos);
    text.replace(version, std::strlen(R"("version": 4)"), R"("version": 3)");
    return text;
}

void ReplaceAll(std::string& text, const std::string& from, const std::string& to) {
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
        text.replace(at, from.size(), to);
}

void CheckRejectedLeavesSceneAlone(const std::string& text, const char* expectedMessagePart) {
    SceneManager target;
    const EntityID   existing = target.CreateEntity("Existing");
    const EntityUUID uuid     = target.GetEntityUUID(existing);

    const SceneResult result = Load(target, text);
    CHECK_FALSE(result.ok);
    CHECK(std::string(result.message).find(expectedMessagePart) != std::string::npos);
    CHECK(target.GetAllEntities(nullptr, 0) == 1);
    CHECK(target.FindEntityByUUID(uuid) == existing);
}

} // namespace

TEST_SUITE("EntityUUID") {

    TEST_CASE("Text round trip, and a malformed string leaves the output untouched") {
        const EntityUUID uuid = EntityUUID::Generate();
        CHECK(uuid.IsValid());

        EntityUUID back;
        REQUIRE(EntityUUID::FromString(Text(uuid).c_str(), &back));
        CHECK(back == uuid);

        EntityUUID untouched = uuid;
        CHECK_FALSE(EntityUUID::FromString("not-a-uuid", &untouched));
        CHECK_FALSE(EntityUUID::FromString(nullptr, &untouched));
        CHECK(untouched == uuid);
        CHECK_FALSE(INVALID_ENTITY_UUID.IsValid());
    }
}

TEST_SUITE("SceneManager - entity UUIDs") {

    TEST_CASE("Every created entity gets a valid, unique UUID that finds it") {
        SceneManager scene;
        std::unordered_set<EntityUUID, EntityUUIDHash> seen;
        for (int i = 0; i < 1000; ++i) {
            const EntityID   entity = scene.CreateEntity("E");
            const EntityUUID uuid   = scene.GetEntityUUID(entity);
            CHECK(uuid.IsValid());
            CHECK(seen.insert(uuid).second);
            CHECK(scene.FindEntityByUUID(uuid) == entity);
        }
    }

    TEST_CASE("Unknown entities and the invalid UUID find nothing") {
        SceneManager scene;
        scene.CreateEntity("E");
        CHECK_FALSE(scene.GetEntityUUID(INVALID_ENTITY).IsValid());
        CHECK_FALSE(scene.GetEntityUUID(1234u).IsValid());
        CHECK(scene.FindEntityByUUID(INVALID_ENTITY_UUID) == INVALID_ENTITY);
        CHECK(scene.FindEntityByUUID(EntityUUID::Generate()) == INVALID_ENTITY);
    }

    TEST_CASE("DestroyEntity and Clear forget the UUIDs") {
        SceneManager scene;
        const EntityID   a     = scene.CreateEntity("A");
        const EntityID   b     = scene.CreateEntity("B");
        const EntityUUID uuidA = scene.GetEntityUUID(a);
        const EntityUUID uuidB = scene.GetEntityUUID(b);

        scene.DestroyEntity(a);
        CHECK(scene.FindEntityByUUID(uuidA) == INVALID_ENTITY);
        CHECK(scene.FindEntityByUUID(uuidB) == b);

        scene.Clear();
        CHECK(scene.FindEntityByUUID(uuidB) == INVALID_ENTITY);

        // A forgotten UUID can be given out again
        const EntityID c = scene.CreateEntity("C");
        CHECK(scene.SetEntityUUID(c, uuidA));
        CHECK(scene.FindEntityByUUID(uuidA) == c);
    }

    TEST_CASE("SetEntityUUID: replaces, refuses clashes and invalid input, accepts its own UUID") {
        SceneManager scene;
        const EntityID   a     = scene.CreateEntity("A");
        const EntityID   b     = scene.CreateEntity("B");
        const EntityUUID uuidA = scene.GetEntityUUID(a);
        const EntityUUID uuidB = scene.GetEntityUUID(b);

        CHECK(scene.SetEntityUUID(a, uuidA)); // own UUID: no-op
        CHECK(scene.GetEntityUUID(a) == uuidA);

        CHECK_FALSE(scene.SetEntityUUID(a, uuidB)); // B has it
        CHECK_FALSE(scene.SetEntityUUID(a, INVALID_ENTITY_UUID));
        CHECK_FALSE(scene.SetEntityUUID(1234u, EntityUUID::Generate()));
        CHECK(scene.GetEntityUUID(a) == uuidA);
        CHECK(scene.FindEntityByUUID(uuidB) == b);

        const EntityUUID fresh = EntityUUID::Generate();
        CHECK(scene.SetEntityUUID(a, fresh));
        CHECK(scene.GetEntityUUID(a) == fresh);
        CHECK(scene.FindEntityByUUID(fresh) == a);
        CHECK(scene.FindEntityByUUID(uuidA) == INVALID_ENTITY); // the old one is free again
    }
}

TEST_SUITE("SceneSerializer - entity UUIDs (v4)") {

    TEST_CASE("Save writes a uuid per entity, load keeps them, save -> load -> save is byte-identical") {
        SmallScene source;
        const std::string text = Save(source.scene);
        for (const EntityID e : All(source.scene)) {
            CAPTURE(NameOf(source.scene, e));
            CHECK(text.find(Text(source.scene.GetEntityUUID(e))) != std::string::npos);
        }

        SceneManager loaded;
        const SceneResult result = Load(loaded, text);
        REQUIRE_MESSAGE(result.ok, result.message);
        for (const EntityID e : All(source.scene)) {
            const EntityID copy = loaded.FindEntityByUUID(source.scene.GetEntityUUID(e));
            REQUIRE(copy != INVALID_ENTITY);
            CHECK(NameOf(loaded, copy) == NameOf(source.scene, e));
        }
        CHECK(Save(loaded) == text);
    }

    TEST_CASE("A version-3 file loads with fresh, unique UUIDs and saves as version 4") {
        SmallScene source;
        const std::string v3 = AsVersion3(Save(source.scene));

        SceneManager loaded;
        const SceneResult result = Load(loaded, v3);
        REQUIRE_MESSAGE(result.ok, result.message);

        std::unordered_set<EntityUUID, EntityUUIDHash> seen;
        for (const EntityID e : All(loaded)) {
            const EntityUUID uuid = loaded.GetEntityUUID(e);
            CHECK(uuid.IsValid());
            CHECK(seen.insert(uuid).second);
        }
        CHECK(seen.size() == 5u);

        const std::string v4 = Save(loaded);
        CHECK(v4.find(R"("version": 4)") != std::string::npos);
        SceneManager again;
        REQUIRE(Load(again, v4).ok);
        CHECK(Save(again) == v4); // stable from here on
    }

    TEST_CASE("Version 4 rejects a missing, malformed, zero or duplicate uuid, and the scene stays untouched") {
        SmallScene source;
        const std::string text = Save(source.scene);
        const std::string uuid0 = Text(source.scene.GetEntityUUID(source.group));
        const std::string uuid1 = Text(source.scene.GetEntityUUID(source.a));

        CheckRejectedLeavesSceneAlone(WithoutUUIDLine(text, 1), "entities[1].uuid");

        std::string malformed = text;
        ReplaceAll(malformed, uuid1, "not-a-uuid");
        CheckRejectedLeavesSceneAlone(malformed, "entities[1].uuid");

        std::string zero = text;
        ReplaceAll(zero, uuid1, "00000000-0000-0000-0000-000000000000");
        CheckRejectedLeavesSceneAlone(zero, "entities[1].uuid");

        std::string duplicate = text;
        ReplaceAll(duplicate, uuid1, uuid0);
        CheckRejectedLeavesSceneAlone(duplicate, "entities[1].uuid: same as entities[0]");
    }

    TEST_CASE("Additive load, Regenerate (Duplicate): the copy gets new UUIDs, the original keeps its own") {
        SmallScene s;
        const EntityUUID groupUUID = s.scene.GetEntityUUID(s.group);
        const EntityUUID a1UUID    = s.scene.GetEntityUUID(s.a1);

        std::string text;
        REQUIRE(SceneSerializer::SaveSubtreeToString(text, s.group, &s.scene).ok);
        CHECK(text.find(Text(groupUUID)) != std::string::npos); // the subtree text carries UUIDs

        EntityID copy = INVALID_ENTITY;
        REQUIRE(SceneSerializer::LoadAdditiveFromString(text.data(), text.size(), &s.scene, INVALID_ENTITY, &copy).ok);
        REQUIRE(copy != INVALID_ENTITY);

        CHECK(s.scene.GetAllEntities(nullptr, 0) == 9);
        CHECK(s.scene.GetEntityUUID(copy).IsValid());
        CHECK(s.scene.GetEntityUUID(copy) != groupUUID);
        CHECK(s.scene.FindEntityByUUID(groupUUID) == s.group);
        CHECK(s.scene.FindEntityByUUID(a1UUID) == s.a1);

        std::unordered_set<EntityUUID, EntityUUIDHash> seen;
        for (const EntityID e : All(s.scene)) CHECK(seen.insert(s.scene.GetEntityUUID(e)).second);
    }

    TEST_CASE("Additive load, Regenerate: references in unresolved components follow the copies too") {
        // What a game component looks like while game.dll isn't loaded
        SmallScene        s;
        const std::string a1      = Text(s.scene.GetEntityUUID(s.a1));
        const std::string outside = Text(s.scene.GetEntityUUID(s.other));
        const std::string json    = R"({"blade":")" + a1 + R"(","enemy":")" + outside + R"(","label":"a \"quoted\" text","none":null,"speed":1.5})";
        s.scene.SetUnresolvedComponent(s.group, "game.NotLoaded", json.c_str());

        std::string text;
        REQUIRE(SceneSerializer::SaveSubtreeToString(text, s.group, &s.scene).ok);
        EntityID                       copy = INVALID_ENTITY;
        SceneSerializer::EntityUUIDMap copies;
        REQUIRE(SceneSerializer::LoadAdditiveFromString(text.data(), text.size(), &s.scene, INVALID_ENTITY, &copy,
                                                        SceneSerializer::UUIDMode::Regenerate, &copies)
                    .ok);

        REQUIRE(copies.size() == 4); // Group, A, A1 and B
        CHECK(copies.at(s.scene.GetEntityUUID(s.group)) == s.scene.GetEntityUUID(copy));
        const EntityUUID newA1 = copies.at(s.scene.GetEntityUUID(s.a1));
        CHECK(NameOf(s.scene, s.scene.FindEntityByUUID(newA1)) == "A1");

        std::string expected = json;
        ReplaceAll(expected, a1, Text(newA1)); // the only difference
        const char* name   = nullptr;
        const char* stored = nullptr;
        REQUIRE(s.scene.GetUnresolvedComponentCount(copy) == 1);
        REQUIRE(s.scene.GetUnresolvedComponent(copy, 0, &name, &stored));
        CHECK(std::string(stored) == expected);
        REQUIRE(s.scene.GetUnresolvedComponent(s.group, 0, &name, &stored));
        CHECK(std::string(stored) == json); // the original is untouched
    }

    TEST_CASE("Additive load, Keep (undo of a delete): the restored subtree has its old UUIDs") {
        SmallScene s;
        const EntityUUID groupUUID = s.scene.GetEntityUUID(s.group);
        const EntityUUID aUUID     = s.scene.GetEntityUUID(s.a);
        const EntityUUID a1UUID    = s.scene.GetEntityUUID(s.a1);
        const EntityUUID bUUID     = s.scene.GetEntityUUID(s.b);

        std::string text;
        REQUIRE(SceneSerializer::SaveSubtreeToString(text, s.group, &s.scene).ok);
        DestroySubtree(s.scene, s.group);
        REQUIRE(s.scene.GetAllEntities(nullptr, 0) == 1);
        CHECK(s.scene.FindEntityByUUID(groupUUID) == INVALID_ENTITY);

        const SceneResult restored = SceneSerializer::LoadAdditiveFromString(
            text.data(), text.size(), &s.scene, INVALID_ENTITY, nullptr, SceneSerializer::UUIDMode::Keep);
        REQUIRE_MESSAGE(restored.ok, restored.message);

        const EntityID group = s.scene.FindEntityByUUID(groupUUID);
        const EntityID a     = s.scene.FindEntityByUUID(aUUID);
        const EntityID a1    = s.scene.FindEntityByUUID(a1UUID);
        const EntityID b     = s.scene.FindEntityByUUID(bUUID);
        REQUIRE(group != INVALID_ENTITY);
        REQUIRE(a != INVALID_ENTITY);
        REQUIRE(a1 != INVALID_ENTITY);
        REQUIRE(b != INVALID_ENTITY);

        CHECK(NameOf(s.scene, a1) == "A1");
        CHECK(s.scene.GetParent(a1) == a);
        CHECK(s.scene.GetParent(a) == group);
        CHECK(s.scene.GetParent(b) == group);
        vec3 position, rotation, scale;
        s.scene.GetLocalTransform(a1, &position, &rotation, &scale);
        CHECK(position.x == 1.f);
        CHECK(position.y == 2.f);
        CHECK(position.z == 3.f);
    }

    TEST_CASE("Additive load, Keep, fails without adding anything when a UUID is still in use") {
        SmallScene s;
        std::string text;
        REQUIRE(SceneSerializer::SaveSubtreeToString(text, s.group, &s.scene).ok);

        // The subtree is still there, so its UUIDs are taken
        const SceneResult result = SceneSerializer::LoadAdditiveFromString(
            text.data(), text.size(), &s.scene, INVALID_ENTITY, nullptr, SceneSerializer::UUIDMode::Keep);
        CHECK_FALSE(result.ok);
        CHECK(std::string(result.message).find("already used") != std::string::npos);
        CHECK(s.scene.GetAllEntities(nullptr, 0) == 5);
    }

    TEST_CASE("Keep on version-3 text: no UUIDs to keep, so the entities get new ones") {
        SmallScene s;
        std::string text;
        REQUIRE(SceneSerializer::SaveSubtreeToString(text, s.group, &s.scene).ok);
        const std::string v3 = AsVersion3(text);

        // Would clash in v4 (the subtree still exists) — v3 has nothing to clash
        REQUIRE(SceneSerializer::LoadAdditiveFromString(v3.data(), v3.size(), &s.scene, INVALID_ENTITY, nullptr,
                                                        SceneSerializer::UUIDMode::Keep)
                    .ok);
        CHECK(s.scene.GetAllEntities(nullptr, 0) == 9);
    }

    TEST_CASE("2,000 entities: UUIDs unique, all kept through save -> load") {
        SceneManager source;
        EntityID previous = INVALID_ENTITY;
        for (int i = 0; i < 2000; ++i) {
            const EntityID e = source.CreateEntity("E");
            if (i % 3 != 0 && previous != INVALID_ENTITY) source.SetParent(e, previous); // some depth
            source.SetSiblingOrder(e, static_cast<uint32_t>(i));
            previous = i % 7 == 0 ? INVALID_ENTITY : e;
        }
        const std::string text = Save(source);

        SceneManager loaded;
        REQUIRE(Load(loaded, text).ok);
        std::unordered_set<EntityUUID, EntityUUIDHash> seen;
        for (const EntityID e : All(source)) {
            const EntityUUID uuid = source.GetEntityUUID(e);
            CHECK(seen.insert(uuid).second);
            CHECK(loaded.FindEntityByUUID(uuid) != INVALID_ENTITY);
        }
        CHECK(Save(loaded) == text);
    }
}