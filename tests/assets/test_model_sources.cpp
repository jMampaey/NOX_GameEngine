#include <doctest/doctest.h>
#include "asset_database.hpp"
#include "asset_scanner.hpp"
#include "model_meta.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// ── Model sources (roadmap: glTF import, step 2) ───────────────────────────
// A .gltf is one AssetType::Model container plus one Mesh sub-asset per mesh,
// listed in its .meta. These tests drive the real scanner over small .gltf
// files written to a scratch folder: one triangle, shared by every mesh. The
// cook itself is tested in test_model_cook.cpp.

namespace fs = std::filesystem;

namespace {

    struct ScratchTree {
        fs::path root;

        explicit ScratchTree(const char* name) : root(fs::temp_directory_path() / "nox_model_sources" / name) {
            std::error_code error;
            fs::remove_all(root, error);
            fs::create_directories(root / "src", error);
            fs::create_directories(root / "cooked", error);
        }
        ~ScratchTree() {
            std::error_code error;
            fs::remove_all(root, error);
        }

        [[nodiscard]] std::string Src() const { return (root / "src").generic_string(); }
        [[nodiscard]] std::string Cooked() const { return (root / "cooked").generic_string(); }
        [[nodiscard]] fs::path    File(const std::string& relative) const { return root / "src" / relative; }
    };

    // One triangle (positions + indices) as a base64 data: URI; every mesh
    // named in `names` uses it ("" = unnamed)
    std::string Gltf(const std::vector<std::string>& names) {
        // 3 float3 positions (36 bytes) + 3 uint16 indices (6 bytes, padded to 8)
        static const char* kBuffer =
            "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIAAAA=";
        std::string meshes;
        for (size_t i = 0; i < names.size(); ++i) {
            if (i > 0) meshes += ",";
            meshes += "{" + (names[i].empty() ? std::string() : "\"name\":\"" + names[i] + "\",") +
                      "\"primitives\":[{\"attributes\":{\"POSITION\":0},\"indices\":1}]}";
        }
        return "{\"asset\":{\"version\":\"2.0\"},"
               "\"buffers\":[{\"byteLength\":44,\"uri\":\"data:application/octet-stream;base64," +
               std::string(kBuffer) +
               "\"}],"
               "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
               "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":6}],"
               "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
               "{\"bufferView\":1,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}],"
               "\"meshes\":[" + meshes + "]}";
    }

    void WriteFile(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string ReadFile(const fs::path& path) {
        std::ifstream     file(path, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    }

    // Make `path` look edited after its .meta was written, without sleeping
    void MarkNewerThanMeta(const fs::path& path) {
        const fs::path meta = path.string() + ".meta";
        fs::last_write_time(path, fs::last_write_time(meta) + std::chrono::seconds(2));
    }

    std::vector<SubAssetEntry> SubAssets(const fs::path& source) {
        std::vector<SubAssetEntry> entries;
        REQUIRE(ReadSubAssets((source.string() + ".meta").c_str(), &entries) == SubAssetReadResult::Ok);
        return entries;
    }

    uint32_t Count(const AssetScanResult& result, const AssetChangeKind kind) {
        uint32_t n = 0;
        for (const AssetChange& change : result.changes)
            if (change.kind == kind) ++n;
        return n;
    }

    // Scan, then cook what needs it, like the watcher does: afterwards a
    // rescan only reports what changed since
    AssetScanResult ScanAndCook(const AssetScanner& scanner, AssetTable& table) {
        AssetScanResult result = scanner.Scan(table);
        for (const AssetChange& change : result.changes)
            if (change.needsCook) REQUIRE(scanner.Cook(change));
        return result;
    }

    const AssetChange* FindChange(const AssetScanResult& result, const AssetID id) {
        for (const AssetChange& change : result.changes)
            if (change.id == id) return &change;
        return nullptr;
    }
}

TEST_SUITE("Model sub-assets") {

    TEST_CASE("Sub-asset paths split back into file and key") {
        const std::string path = MakeSubAssetPath("props/crate.glb", "mesh:Lid");
        CHECK(path == "props/crate.glb|mesh:Lid");

        std::string file, key;
        REQUIRE(SplitSubAssetPath(path, &file, &key));
        CHECK(file == "props/crate.glb");
        CHECK(key == "mesh:Lid");
        CHECK(SourceFileOf(path) == "props/crate.glb");

        CHECK_FALSE(SplitSubAssetPath("props/crate.obj", &file, &key));
        CHECK(SourceFileOf("props/crate.obj") == "props/crate.obj");
        CHECK_FALSE(IsSafeRelativePath(path)); // never a real file the editor could create
    }

    TEST_CASE("SyncSubAssets keeps known keys, adds new ones and drops vanished ones") {
        const AssetID a = AssetID::Generate();
        const AssetID b = AssetID::Generate();
        const std::vector<SubAssetEntry> existing = {{"mesh:A", a, AssetType::Mesh}, {"mesh:B", b, AssetType::Mesh}};

        const std::vector<SubAssetEntry> synced = SyncSubAssets(existing, {"mesh:C", "mesh:A"}, AssetType::Mesh);
        REQUIRE(synced.size() == 2);
        CHECK(synced[0].key == "mesh:C");
        CHECK(synced[0].id.IsValid());
        CHECK(synced[0].id != a);
        CHECK(synced[0].id != b);
        CHECK(synced[1].key == "mesh:A");
        CHECK(synced[1].id == a);
    }

    TEST_CASE("A model .meta round-trips, and WriteMeta keeps its sub-assets") {
        ScratchTree tree("meta_round_trip");
        const std::string path = tree.File("m.gltf.meta").string();

        AssetMeta meta;
        meta.id   = AssetID::Generate();
        meta.type = AssetType::Model;
        const std::vector<SubAssetEntry> subs = {{"mesh:A", AssetID::Generate(), AssetType::Mesh},
                                                 {"mesh#1", AssetID::Generate(), AssetType::Mesh}};
        REQUIRE(WriteModelMeta(path.c_str(), meta, subs));
        const std::string first = ReadFile(path);

        AssetMeta read;
        REQUIRE(ReadMeta(path.c_str(), &read) == MetaReadResult::Ok);
        CHECK(read.type == AssetType::Model);
        CHECK(read.id == meta.id);
        CHECK(SubAssets(tree.File("m.gltf")) == subs);

        // Rewriting only the container keeps the list, byte for byte
        REQUIRE(WriteMeta(path.c_str(), read));
        CHECK(ReadFile(path) == first);
    }

    TEST_CASE("A broken sub-asset list is Malformed, a missing one Absent") {
        ScratchTree tree("meta_broken_list");
        const std::string path = tree.File("m.gltf.meta").string();
        std::vector<SubAssetEntry> out;

        WriteFile(path, "{\"uuid\":\"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\",\"type\":\"model\",\"metaVersion\":1}");
        CHECK(ReadSubAssets(path.c_str(), &out) == SubAssetReadResult::Absent);

        const char* broken[] = {
            "\"subAssets\":{}",
            "\"subAssets\":[{\"key\":\"\",\"uuid\":\"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a48\",\"type\":\"mesh\"}]",
            "\"subAssets\":[{\"key\":\"mesh:A\",\"uuid\":\"nope\",\"type\":\"mesh\"}]",
            "\"subAssets\":[{\"key\":\"mesh:A\",\"uuid\":\"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a48\",\"type\":\"model\"}]",
            "\"subAssets\":[{\"key\":\"mesh:A\",\"uuid\":\"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a48\",\"type\":\"mesh\"},"
            "{\"key\":\"mesh:A\",\"uuid\":\"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a49\",\"type\":\"mesh\"}]",
        };
        for (const char* list : broken) {
            CAPTURE(list);
            WriteFile(path, std::string("{\"uuid\":\"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\",\"type\":\"model\",") + list +
                                ",\"metaVersion\":1}");
            CHECK(ReadSubAssets(path.c_str(), &out) == SubAssetReadResult::Malformed);
        }
    }
}

TEST_SUITE("Model sources in the asset scanner") {

    TEST_CASE("The first scan lists the model and one mesh per glTF mesh") {
        ScratchTree tree("first_scan");
        WriteFile(tree.File("props/crate.gltf"), Gltf({"Box", "Lid"}));

        AssetScanner          scanner(tree.Src(), tree.Cooked());
        AssetTable            table;
        const AssetScanResult result = scanner.Scan(table);

        REQUIRE(result.changes.size() == 3);
        CHECK(Count(result, AssetChangeKind::Added) == 3);
        for (const AssetChange& change : result.changes)
            CHECK(change.needsCook == (change.type == AssetType::Mesh)); // the model itself has no cooked file

        const std::vector<SubAssetEntry> subs = SubAssets(tree.File("props/crate.gltf"));
        REQUIRE(subs.size() == 2);
        CHECK(subs[0].key == "mesh:Box");
        CHECK(subs[1].key == "mesh:Lid");

        REQUIRE(table.size() == 3);
        const AssetRecord* box = FindRecord(table, subs[0].id);
        REQUIRE(box);
        CHECK(box->type == AssetType::Mesh);
        CHECK(box->sourcePath == "props/crate.gltf|mesh:Box");
        CHECK(AssetDatabase::DisplayName(*box) == "crate / Box");

        AssetMeta container;
        REQUIRE(ReadMeta(tree.File("props/crate.gltf.meta").string().c_str(), &container) == MetaReadResult::Ok);
        const AssetRecord* model = FindRecord(table, container.id);
        REQUIRE(model);
        CHECK(model->type == AssetType::Model);
        CHECK(model->sourcePath == "props/crate.gltf");
        CHECK(AssetDatabase::DisplayName(*model) == "crate");
    }

    TEST_CASE("Unnamed meshes are keyed by index") {
        ScratchTree tree("unnamed");
        WriteFile(tree.File("m.gltf"), Gltf({"", "Named"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        scanner.Scan(table);

        const std::vector<SubAssetEntry> subs = SubAssets(tree.File("m.gltf"));
        REQUIRE(subs.size() == 2);
        CHECK(subs[0].key == "mesh#0");
        CHECK(subs[1].key == "mesh:Named");
        const AssetRecord* unnamed = FindRecord(table, subs[0].id);
        REQUIRE(unnamed);
        CHECK(AssetDatabase::DisplayName(*unnamed) == "m / mesh 0");
    }

    TEST_CASE("A rescan of an unchanged model changes nothing, not even the .meta") {
        ScratchTree tree("rescan");
        WriteFile(tree.File("m.gltf"), Gltf({"A"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const std::string meta     = ReadFile(tree.File("m.gltf.meta"));
        const auto        metaTime = fs::last_write_time(tree.File("m.gltf.meta"));

        const AssetScanResult again = scanner.Scan(table);
        CHECK(again.changes.empty());
        CHECK(again.warnings.empty());
        CHECK(ReadFile(tree.File("m.gltf.meta")) == meta);
        CHECK(fs::last_write_time(tree.File("m.gltf.meta")) == metaTime); // not re-read, so not rewritten
    }

    TEST_CASE("A re-export keeps every known mesh's UUID") {
        ScratchTree tree("reexport");
        WriteFile(tree.File("m.gltf"), Gltf({"A", "B"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const std::vector<SubAssetEntry> before = SubAssets(tree.File("m.gltf"));

        SUBCASE("a mesh added") {
            WriteFile(tree.File("m.gltf"), Gltf({"C", "A", "B"}));
            MarkNewerThanMeta(tree.File("m.gltf"));
            const AssetScanResult result = scanner.Scan(table);

            const std::vector<SubAssetEntry> after = SubAssets(tree.File("m.gltf"));
            REQUIRE(after.size() == 3);
            CHECK(after[1].id == before[0].id); // A
            CHECK(after[2].id == before[1].id); // B
            CHECK(Count(result, AssetChangeKind::Added) == 1);
            const AssetChange* added = FindChange(result, after[0].id);
            REQUIRE(added);
            CHECK(added->kind == AssetChangeKind::Added);
            CHECK(added->sourcePath == "m.gltf|mesh:C");
            // A and B: the file changed, so they are re-cooked under their old UUIDs
            CHECK(Count(result, AssetChangeKind::Modified) == 2);
            CHECK(Count(result, AssetChangeKind::Removed) == 0);
        }

        SUBCASE("a mesh removed") {
            WriteFile(tree.File("m.gltf"), Gltf({"A"}));
            MarkNewerThanMeta(tree.File("m.gltf"));
            const AssetScanResult result = scanner.Scan(table);

            const std::vector<SubAssetEntry> after = SubAssets(tree.File("m.gltf"));
            REQUIRE(after.size() == 1);
            CHECK(after[0].id == before[0].id);
            CHECK(Count(result, AssetChangeKind::Removed) == 1);
            const AssetChange* removed = FindChange(result, before[1].id);
            REQUIRE(removed);
            CHECK(removed->kind == AssetChangeKind::Removed);
            CHECK_FALSE(FindRecord(table, before[1].id));
        }
    }

    TEST_CASE("Moving a model moves its meshes with it") {
        ScratchTree tree("move");
        WriteFile(tree.File("m.gltf"), Gltf({"A", "B"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const std::vector<SubAssetEntry> subs = SubAssets(tree.File("m.gltf"));

        fs::create_directories(tree.File("props"));
        fs::rename(tree.File("m.gltf"), tree.File("props/m.gltf"));
        fs::rename(tree.File("m.gltf.meta"), tree.File("props/m.gltf.meta"));
        const AssetScanResult result = scanner.Scan(table);

        CHECK(result.changes.size() == 3);
        CHECK(Count(result, AssetChangeKind::Moved) == 3);
        const AssetChange* a = FindChange(result, subs[0].id);
        REQUIRE(a);
        CHECK(a->sourcePath == "props/m.gltf|mesh:A");
        CHECK(a->previousPath == "m.gltf|mesh:A");
        CHECK_FALSE(a->needsCook); // moves never need a re-cook: the cooked file is named by UUID
    }

    TEST_CASE("A model moved without its .meta keeps its UUIDs") {
        ScratchTree tree("move_without_meta");
        WriteFile(tree.File("m.gltf"), Gltf({"A"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        scanner.Scan(table);
        const std::vector<SubAssetEntry> subs = SubAssets(tree.File("m.gltf"));

        fs::create_directories(tree.File("props"));
        fs::rename(tree.File("m.gltf"), tree.File("props/m.gltf"));
        const AssetScanResult result = scanner.Scan(table);

        CHECK(Count(result, AssetChangeKind::Moved) == 2);
        CHECK(Count(result, AssetChangeKind::Removed) == 0);
        CHECK(SubAssets(tree.File("props/m.gltf"))[0].id == subs[0].id);
    }

    TEST_CASE("A copied model gets new UUIDs for itself and every mesh") {
        ScratchTree tree("copy");
        WriteFile(tree.File("a.gltf"), Gltf({"A", "B"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        scanner.Scan(table);
        const std::vector<SubAssetEntry> original = SubAssets(tree.File("a.gltf"));

        fs::copy_file(tree.File("a.gltf"), tree.File("b.gltf"));
        fs::copy_file(tree.File("a.gltf.meta"), tree.File("b.gltf.meta"));
        // Make the copy the newer one everywhere (Windows: creation time;
        // elsewhere the scanner falls back to the last-write time)
        const auto later = fs::last_write_time(tree.File("a.gltf")) + std::chrono::seconds(5);
        fs::last_write_time(tree.File("b.gltf"), later);
        fs::last_write_time(tree.File("b.gltf.meta"), later + std::chrono::seconds(1));

        const AssetScanResult result = scanner.Scan(table);
        const std::vector<SubAssetEntry> copy = SubAssets(tree.File("b.gltf"));
        REQUIRE(copy.size() == 2);
        for (const SubAssetEntry& entry : copy)
            for (const SubAssetEntry& old : original) CHECK(entry.id != old.id);
        CHECK(SubAssets(tree.File("a.gltf")) == original); // the original is untouched

        CHECK(Count(result, AssetChangeKind::Added) == 3); // the copy and its two meshes
        CHECK(Count(result, AssetChangeKind::Removed) == 0);
        CHECK(table.size() == 6);
    }

    TEST_CASE("A model that can't be parsed keeps its meshes") {
        ScratchTree tree("broken_model");
        WriteFile(tree.File("m.gltf"), Gltf({"A"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const std::vector<SubAssetEntry> subs = SubAssets(tree.File("m.gltf"));

        WriteFile(tree.File("m.gltf"), "{ this is not glTF");
        MarkNewerThanMeta(tree.File("m.gltf"));
        const AssetScanResult result = scanner.Scan(table);

        // The mesh is kept; being newer than its cooked file it is due a
        // cook (which fails and keeps the old cooked file), never a removal
        CHECK(Count(result, AssetChangeKind::Removed) == 0);
        CHECK(Count(result, AssetChangeKind::Added) == 0);
        CHECK_FALSE(result.warnings.empty());
        CHECK(FindRecord(table, subs[0].id));
        CHECK(SubAssets(tree.File("m.gltf")) == subs);
    }

    TEST_CASE("A model whose sub-asset list is broken is kept, not removed") {
        ScratchTree tree("broken_list");
        WriteFile(tree.File("m.gltf"), Gltf({"A"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        ScanAndCook(scanner, table);
        const std::vector<SubAssetEntry> subs = SubAssets(tree.File("m.gltf"));

        std::string meta = ReadFile(tree.File("m.gltf.meta"));
        const size_t at  = meta.find("\"subAssets\"");
        REQUIRE(at != std::string::npos);
        meta.replace(at, 11, "\"subAssets\": 7, \"x\"");
        WriteFile(tree.File("m.gltf.meta"), meta);

        const AssetScanResult result = scanner.Scan(table);
        CHECK(result.changes.empty());
        CHECK_FALSE(result.warnings.empty());
        CHECK(FindRecord(table, subs[0].id));
        CHECK(table.size() == 2);
    }

    TEST_CASE("Deleting a model removes it and all of its meshes") {
        ScratchTree tree("delete");
        WriteFile(tree.File("m.gltf"), Gltf({"A", "B"}));

        AssetScanner scanner(tree.Src(), tree.Cooked());
        AssetTable   table;
        scanner.Scan(table);

        fs::remove(tree.File("m.gltf"));
        fs::remove(tree.File("m.gltf.meta"));
        const AssetScanResult result = scanner.Scan(table);
        CHECK(Count(result, AssetChangeKind::Removed) == 3);
        CHECK(table.empty());
    }
}