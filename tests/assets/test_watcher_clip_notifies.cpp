#include <doctest/doctest.h>
#include "asset_watcher.hpp"
#include "model_meta.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── Import Settings: clip notifies through the watcher (Skeletal animation, step 5)
// RequestModelSettings with clips writes them into the model's .meta (the
// watcher is the only writer), keeps the other clips' notifies, and refuses
// bad notifies without writing anything.

namespace fs = std::filesystem;

namespace {
    constexpr const char* kModelUuid = "5b1c2d3e-4f50-4617-8899-aabbccddeeff";

    bool WriteText(const fs::path& path, const std::string& text) {
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        FILE* f = nullptr;
        if (fopen_s(&f, path.string().c_str(), "wb") != 0 || !f) return false;
        const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
        fclose(f);
        return ok;
    }

    // A model with an imported (empty) sub-asset list and one clip's notifies
    // already in its .meta
    struct Tree {
        fs::path     root;
        AssetWatcher watcher;

        explicit Tree(const char* name) {
            root = fs::temp_directory_path() / "nox_watcher_clip_notifies" / name;
            std::error_code error;
            fs::remove_all(root, error);
            fs::create_directories(root / "src", error);
            fs::create_directories(root / "cooked", error);
            WriteText(root / "src" / "m.gltf", "{\"asset\":{\"version\":\"2.0\"}}");
            WriteText(root / "src" / "m.gltf.meta",
                      std::string("{\"uuid\":\"") + kModelUuid +
                          "\",\"type\":\"model\",\"subAssets\":[],\"importVersion\":" +
                          std::to_string(kModelImportVersion) +
                          ",\"clips\":{\"anim:Idle\":{\"notifies\":[{\"time\":0.5,\"name\":\"Breathe\"}]}},"
                          "\"metaVersion\":1}");
        }
        ~Tree() {
            watcher.Shutdown();
            std::error_code error;
            fs::remove_all(root, error);
        }
        Tree(const Tree&)            = delete;
        Tree& operator=(const Tree&) = delete;

        bool Start() {
            return watcher.Init((root / "src").string().c_str(), (root / "cooked").string().c_str(), {}, 500, false);
        }
        std::string Meta() const { return (root / "src" / "m.gltf.meta").string(); }
    };
}

TEST_SUITE("Import settings - clip notifies") {

    TEST_CASE("RequestModelSettings writes a clip's notifies and keeps the others") {
        Tree tree("write");
        REQUIRE(tree.Start());
        ModelMetaData before;
        REQUIRE(ReadModelMeta(tree.Meta().c_str(), &before) == SubAssetReadResult::Ok);

        tree.watcher.RequestModelSettings("m.gltf", before.settings,
                                          {{"anim:Attack", {{0.35f, "Hit"}, {0.1f, "Swing"}}}});
        tree.watcher.ScanOnce();

        ModelMetaData after;
        REQUIRE(ReadModelMeta(tree.Meta().c_str(), &after) == SubAssetReadResult::Ok);
        CHECK(after.container.id == before.container.id);
        const ClipSettings* attack = after.FindClip("anim:Attack");
        REQUIRE(attack);
        REQUIRE(attack->notifies.size() == 2);
        CHECK(attack->notifies[0].name == "Swing"); // sorted by time on write
        CHECK(attack->notifies[1].name == "Hit");
        const ClipSettings* idle = after.FindClip("anim:Idle");
        REQUIRE(idle);
        CHECK(idle->notifies.size() == 1);
    }

    TEST_CASE("An empty list removes a clip's notifies") {
        Tree tree("remove");
        REQUIRE(tree.Start());
        tree.watcher.RequestModelSettings("m.gltf", ModelImportSettings{}, {{"anim:Idle", {}}});
        tree.watcher.ScanOnce();

        ModelMetaData after;
        REQUIRE(ReadModelMeta(tree.Meta().c_str(), &after) == SubAssetReadResult::Ok);
        CHECK(after.FindClip("anim:Idle") == nullptr);
    }

    TEST_CASE("A bad notify is refused and nothing is written") {
        Tree tree("refuse");
        REQUIRE(tree.Start());
        ModelImportSettings scaled;
        scaled.scale = 2.f;
        tree.watcher.RequestModelSettings("m.gltf", scaled, {{"anim:Attack", {{0.2f, ""}}}});
        tree.watcher.RequestModelSettings("m.gltf", scaled, {{"anim:Attack", {{-1.f, "Hit"}}}});
        tree.watcher.ScanOnce();

        ModelMetaData after;
        REQUIRE(ReadModelMeta(tree.Meta().c_str(), &after) == SubAssetReadResult::Ok);
        CHECK(after.settings.scale == 1.f); // the settings weren't written either
        CHECK(after.FindClip("anim:Attack") == nullptr);
        CHECK(after.FindClip("anim:Idle") != nullptr);
    }

    TEST_CASE("The old RequestModelSettings keeps every clip's notifies") {
        Tree tree("old_overload");
        REQUIRE(tree.Start());
        ModelImportSettings scaled;
        scaled.scale = 0.5f;
        tree.watcher.RequestModelSettings("m.gltf", scaled);
        tree.watcher.ScanOnce();

        ModelMetaData after;
        REQUIRE(ReadModelMeta(tree.Meta().c_str(), &after) == SubAssetReadResult::Ok);
        CHECK(after.settings.scale == doctest::Approx(0.5f));
        CHECK(after.FindClip("anim:Idle") != nullptr);
    }
}