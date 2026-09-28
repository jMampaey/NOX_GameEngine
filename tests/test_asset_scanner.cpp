#include <doctest/doctest.h>
#include "asset_scanner.hpp"
#include "asset_database.hpp"
#include "asset_meta.hpp"
#include "nox_mesh.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

// ── AssetScanner / AssetDatabase tests (Phase 13, Step 3a) ─────────────────
// Every test builds a small source tree in a scratch folder and calls Scan()
// directly — no watcher thread, no sleeping on a poll interval. File times are
// set explicitly where a test depends on "newer than".

namespace fs = std::filesystem;

namespace {

struct ScratchDir {
    fs::path root;
    explicit ScratchDir(const char* name) : root(name) {
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root / "src", error);
    }
    ~ScratchDir() {
        std::error_code error;
        fs::remove_all(root, error);
    }
    [[nodiscard]] std::string Src() const { return (root / "src").generic_string(); }
    [[nodiscard]] std::string Cooked() const { return (root / "cooked").generic_string(); }
    [[nodiscard]] fs::path SrcFile(const char* relative) const { return root / "src" / relative; }
};

constexpr const char* k_triangleObj =
    "v 0 0 0\n" "v 1 0 0\n" "v 0 1 0\n"
    "vt 0 0\n" "vt 1 0\n" "vt 0 1\n"
    "vn 0 0 1\n"
    "f 1/1/1 2/2/1 3/3/1\n";

bool WriteFile(const fs::path& path, const void* data, const size_t size) {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    FILE* f = nullptr;
    if (fopen_s(&f, path.string().c_str(), "wb") != 0 || !f) return false;
    const bool ok = fwrite(data, 1, size, f) == size;
    fclose(f);
    return ok;
}

bool WriteObj(const fs::path& path) { return WriteFile(path, k_triangleObj, strlen(k_triangleObj)); }

bool WriteTga(const fs::path& path) {
    uint8_t tga[18 + 2 * 2 * 4] = {};
    tga[2] = 2; tga[12] = 2; tga[14] = 2; tga[16] = 32; tga[17] = 0x28;
    for (size_t i = 18; i < sizeof(tga); ++i) tga[i] = 0xFF;
    return WriteFile(path, tga, sizeof(tga));
}

std::string ReadAll(const fs::path& path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.string().c_str(), "rb") != 0 || !f) return {};
    std::string text;
    char buffer[256];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) text.append(buffer, n);
    fclose(f);
    return text;
}

AssetID MetaId(const fs::path& metaPath) {
    AssetMeta meta;
    return ReadMeta(metaPath.string().c_str(), &meta) == MetaReadResult::Ok ? meta.id : INVALID_ASSET;
}

uint32_t CountKind(const AssetScanResult& result, const AssetChangeKind kind) {
    uint32_t count = 0;
    for (const AssetChange& change : result.changes)
        if (change.kind == kind) ++count;
    return count;
}

bool HasWarningContaining(const AssetScanResult& result, const char* text) {
    for (const std::string& warning : result.warnings)
        if (warning.find(text) != std::string::npos) return true;
    return false;
}

// Scan and cook everything that needs it — the state after the watcher's first poll
AssetTable ScanAndCookAll(const AssetScanner& scanner) {
    AssetTable table;
    const AssetScanResult result = scanner.Scan(table);
    for (const AssetChange& change : result.changes)
        if (change.needsCook) REQUIRE(scanner.Cook(change));
    return table;
}

// Pushes a file's last-write time `delta` into the future, so "newer than"
// checks don't depend on file system timestamp resolution
void TouchForward(const fs::path& path, const std::chrono::seconds delta) {
    std::error_code error;
    fs::last_write_time(path, fs::last_write_time(path, error) + delta, error);
    REQUIRE_FALSE(error);
}

std::string DescribeKeyForTest(const AssetID id) {
    char text[AssetID::kStringSize];
    id.ToString(text, sizeof(text));
    return text;
}

} // namespace

TEST_SUITE("AssetScanner") {

    TEST_CASE("First scan generates missing metas and leaves existing ones byte-identical") {
        ScratchDir dir("scan_first");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));
        REQUIRE(WriteTga(dir.SrcFile("textures/grid.tga")));
        REQUIRE(WriteObj(dir.SrcFile("floor.obj")));

        // floor.obj already has a meta (e.g. committed to Git)
        AssetMeta existing;
        existing.id   = AssetID::Generate();
        existing.type = AssetType::Mesh;
        REQUIRE(WriteMeta(dir.SrcFile("floor.obj.meta").string().c_str(), existing));
        const std::string existingBytes = ReadAll(dir.SrcFile("floor.obj.meta"));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table;
        const AssetScanResult result = scanner.Scan(table);

        CHECK(result.changes.size() == 3);
        CHECK(CountKind(result, AssetChangeKind::Added) == 3);
        CHECK(table.size() == 3);

        CHECK(MetaId(dir.SrcFile("cube.obj.meta")).IsValid());
        CHECK(MetaId(dir.SrcFile("textures/grid.tga.meta")).IsValid());
        CHECK(ReadAll(dir.SrcFile("floor.obj.meta")) == existingBytes);
        CHECK(FindRecord(table, existing.id) != nullptr);

        // Paths are relative to the root with '/' separators
        const AssetRecord* grid = FindRecord(table, MetaId(dir.SrcFile("textures/grid.tga.meta")));
        REQUIRE(grid != nullptr);
        CHECK(grid->sourcePath == "textures/grid.tga");
        CHECK(grid->type == AssetType::Texture);

        for (const AssetChange& change : result.changes) CHECK(change.needsCook); // nothing cooked yet
    }

    TEST_CASE("A second scan with nothing changed reports nothing") {
        ScratchDir dir("scan_idle");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));
        REQUIRE(WriteTga(dir.SrcFile("grid.tga")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);

        const AssetScanResult result = scanner.Scan(table);
        CHECK(result.changes.empty());
        CHECK(result.warnings.empty());
        CHECK(table.size() == 2);
    }

    TEST_CASE("Duplicate UUID: the older copy keeps it, the newer copy gets a new one") {
        ScratchDir dir("scan_duplicate");
        REQUIRE(WriteObj(dir.SrcFile("a.obj")));
        AssetMeta original;
        original.id   = AssetID::Generate();
        original.type = AssetType::Mesh;
        REQUIRE(WriteMeta(dir.SrcFile("a.obj.meta").string().c_str(), original));

        // Copy source + meta later, so the copy has the newer creation time
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::error_code error;
        fs::copy_file(dir.SrcFile("a.obj"), dir.SrcFile("z_copy.obj"), error);
        fs::copy_file(dir.SrcFile("a.obj.meta"), dir.SrcFile("z_copy.obj.meta"), error);
        REQUIRE_FALSE(error);

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table;
        const AssetScanResult result = scanner.Scan(table);

        const AssetID copyId = MetaId(dir.SrcFile("z_copy.obj.meta"));
        CHECK(MetaId(dir.SrcFile("a.obj.meta")) == original.id); // older keeps it
        CHECK(copyId.IsValid());
        CHECK(copyId != original.id);                           // newer got a new one, on disk

        CHECK(CountKind(result, AssetChangeKind::Added) == 2);
        CHECK(table.size() == 2);
        CHECK(HasWarningContaining(result, "same UUID"));
    }

    TEST_CASE("Duplicate of an already-known asset: the known original keeps its UUID") {
        ScratchDir dir("scan_duplicate_known");
        REQUIRE(WriteObj(dir.SrcFile("crate.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID original = MetaId(dir.SrcFile("crate.obj.meta"));

        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::error_code error;
        fs::copy_file(dir.SrcFile("crate.obj"), dir.SrcFile("a_copy.obj"), error);
        fs::copy_file(dir.SrcFile("crate.obj.meta"), dir.SrcFile("a_copy.obj.meta"), error);

        const AssetScanResult result = scanner.Scan(table);
        CHECK(MetaId(dir.SrcFile("crate.obj.meta")) == original);
        CHECK(MetaId(dir.SrcFile("a_copy.obj.meta")) != original);

        // The copy is new; the original neither moved nor was removed
        REQUIRE(result.changes.size() == 1);
        CHECK(result.changes[0].kind == AssetChangeKind::Added);
        CHECK(result.changes[0].sourcePath == "a_copy.obj");
    }

    TEST_CASE("An orphaned meta is reported and not deleted") {
        ScratchDir dir("scan_orphan");
        AssetMeta meta;
        meta.id   = AssetID::Generate();
        meta.type = AssetType::Mesh;
        REQUIRE(WriteMeta(dir.SrcFile("gone.obj.meta").string().c_str(), meta));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table;
        const AssetScanResult result = scanner.Scan(table);

        CHECK(result.changes.empty());
        CHECK(HasWarningContaining(result, "orphaned 'gone.obj.meta'"));
        CHECK(fs::exists(dir.SrcFile("gone.obj.meta")));
    }

    TEST_CASE("Moving source + meta into a subfolder is one Moved change and no re-cook") {
        ScratchDir dir("scan_move");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID id = MetaId(dir.SrcFile("cube.obj.meta"));

        const fs::path cooked = scanner.CookedPath(id, AssetType::Mesh);
        std::error_code error;
        const auto cookedTimeBefore = fs::last_write_time(cooked, error);
        REQUIRE_FALSE(error);

        fs::create_directories(dir.SrcFile("props"), error);
        fs::rename(dir.SrcFile("cube.obj"), dir.SrcFile("props/cube.obj"), error);
        fs::rename(dir.SrcFile("cube.obj.meta"), dir.SrcFile("props/cube.obj.meta"), error);
        REQUIRE_FALSE(error);

        const AssetScanResult result = scanner.Scan(table);
        REQUIRE(result.changes.size() == 1);
        const AssetChange& change = result.changes[0];
        CHECK(change.kind == AssetChangeKind::Moved);
        CHECK(change.id == id);
        CHECK(change.previousPath == "cube.obj");
        CHECK(change.sourcePath == "props/cube.obj");
        CHECK_FALSE(change.needsCook);

        CHECK(fs::last_write_time(cooked, error) == cookedTimeBefore); // cooked file untouched
        REQUIRE(FindRecord(table, id) != nullptr);
        CHECK(FindRecord(table, id)->sourcePath == "props/cube.obj");
    }

    TEST_CASE("Deleting a source is one Removed change and the cooked file stays") {
        ScratchDir dir("scan_remove");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));
        REQUIRE(WriteObj(dir.SrcFile("keep.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID id = MetaId(dir.SrcFile("cube.obj.meta"));

        std::error_code error;
        fs::remove(dir.SrcFile("cube.obj"), error);
        fs::remove(dir.SrcFile("cube.obj.meta"), error);

        const AssetScanResult result = scanner.Scan(table);
        REQUIRE(result.changes.size() == 1);
        CHECK(result.changes[0].kind == AssetChangeKind::Removed);
        CHECK(result.changes[0].id == id);
        CHECK(result.changes[0].sourcePath == "cube.obj");

        CHECK(fs::exists(scanner.CookedPath(id, AssetType::Mesh))); // kept until an explicit clean
        CHECK(table.size() == 1);
    }

    TEST_CASE("Deleting only the source also leaves an orphaned-meta warning") {
        ScratchDir dir("scan_remove_source_only");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);

        std::error_code error;
        fs::remove(dir.SrcFile("cube.obj"), error);

        const AssetScanResult result = scanner.Scan(table);
        CHECK(CountKind(result, AssetChangeKind::Removed) == 1);
        CHECK(HasWarningContaining(result, "orphaned 'cube.obj.meta'"));
    }

    TEST_CASE("A source moved without its .meta takes the .meta along and keeps its UUID") {
        ScratchDir dir("scan_adopt");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID id = MetaId(dir.SrcFile("cube.obj.meta"));

        std::error_code error;
        fs::create_directories(dir.SrcFile("props"), error);
        fs::rename(dir.SrcFile("cube.obj"), dir.SrcFile("props/cube.obj"), error); // .meta left behind
        REQUIRE_FALSE(error);

        const AssetScanResult result = scanner.Scan(table);
        REQUIRE(result.changes.size() == 1);
        CHECK(result.changes[0].kind == AssetChangeKind::Moved);
        CHECK(result.changes[0].id == id);
        CHECK(result.changes[0].sourcePath == "props/cube.obj");
        CHECK_FALSE(result.changes[0].needsCook);

        CHECK(MetaId(dir.SrcFile("props/cube.obj.meta")) == id);
        CHECK_FALSE(fs::exists(dir.SrcFile("cube.obj.meta")));
        CHECK(HasWarningContaining(result, "moved without its .meta"));
        CHECK_FALSE(HasWarningContaining(result, "orphaned"));
    }

    TEST_CASE("Moved-without-meta is not guessed when there are two candidates") {
        ScratchDir dir("scan_adopt_ambiguous");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID id = MetaId(dir.SrcFile("cube.obj.meta"));

        // The source goes, and two meta-less cube.obj files appear
        std::error_code error;
        fs::remove(dir.SrcFile("cube.obj"), error);
        REQUIRE(WriteObj(dir.SrcFile("a/cube.obj")));
        REQUIRE(WriteObj(dir.SrcFile("b/cube.obj")));

        const AssetScanResult result = scanner.Scan(table);
        CHECK(MetaId(dir.SrcFile("a/cube.obj.meta")) != id);
        CHECK(MetaId(dir.SrcFile("b/cube.obj.meta")) != id);
        CHECK(fs::exists(dir.SrcFile("cube.obj.meta"))); // left alone
        CHECK(HasWarningContaining(result, "orphaned 'cube.obj.meta'"));
        CHECK(CountKind(result, AssetChangeKind::Added) == 2);
        CHECK(CountKind(result, AssetChangeKind::Removed) == 1);
    }

    TEST_CASE("An orphan from an earlier scan is never adopted") {
        ScratchDir dir("scan_adopt_stale");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID id = MetaId(dir.SrcFile("cube.obj.meta"));

        std::error_code error;
        fs::remove(dir.SrcFile("cube.obj"), error);
        scanner.Scan(table); // the orphan is now old news

        REQUIRE(WriteObj(dir.SrcFile("props/cube.obj")));
        const AssetScanResult result = scanner.Scan(table);
        CHECK(MetaId(dir.SrcFile("props/cube.obj.meta")) != id);
        CHECK(fs::exists(dir.SrcFile("cube.obj.meta")));
        CHECK(CountKind(result, AssetChangeKind::Added) == 1);
    }

    TEST_CASE("A different file name or type is never adopted") {
        ScratchDir dir("scan_adopt_mismatch");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID id = MetaId(dir.SrcFile("cube.obj.meta"));

        std::error_code error;
        fs::remove(dir.SrcFile("cube.obj"), error);
        REQUIRE(WriteObj(dir.SrcFile("crate.obj")));

        scanner.Scan(table);
        CHECK(MetaId(dir.SrcFile("crate.obj.meta")) != id);
        CHECK(fs::exists(dir.SrcFile("cube.obj.meta")));
    }

    TEST_CASE("A cook is needed for a missing, stale or outdated cooked file") {
        ScratchDir dir("scan_recook");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID id = MetaId(dir.SrcFile("cube.obj.meta"));
        const fs::path cooked = scanner.CookedPath(id, AssetType::Mesh);

        auto expectModified = [&](const char* reason) {
            CAPTURE(reason);
            const AssetScanResult result = scanner.Scan(table);
            REQUIRE(result.changes.size() == 1);
            CHECK(result.changes[0].kind == AssetChangeKind::Modified);
            CHECK(result.changes[0].needsCook);
            REQUIRE(scanner.Cook(result.changes[0]));
            CHECK(scanner.Scan(table).changes.empty()); // cooked again → quiet
        };

        SUBCASE("cooked file missing") {
            std::error_code error;
            fs::remove(cooked, error);
            expectModified("cooked file missing");
        }
        SUBCASE("source newer than the cooked file") {
            // Only the detection is checked here: a re-cook would write "now",
            // which is still older than a source pushed an hour ahead
            TouchForward(dir.SrcFile("cube.obj"), std::chrono::seconds(3600));
            const AssetScanResult result = scanner.Scan(table);
            REQUIRE(result.changes.size() == 1);
            CHECK(result.changes[0].kind == AssetChangeKind::Modified);
        }
        SUBCASE(".meta newer than the cooked file (edited import settings)") {
            TouchForward(dir.SrcFile("cube.obj.meta"), std::chrono::seconds(3600));
            const AssetScanResult result = scanner.Scan(table);
            REQUIRE(result.changes.size() == 1);
            CHECK(result.changes[0].kind == AssetChangeKind::Modified);
        }
        SUBCASE("cooked in an older format version") {
            NoxMeshHeader header{};
            FILE* f = nullptr;
            REQUIRE(fopen_s(&f, cooked.string().c_str(), "r+b") == 0);
            REQUIRE(fread(&header, sizeof(header), 1, f) == 1);
            header.version = NOX_MESH_VERSION - 1;
            fseek(f, 0, SEEK_SET);
            fwrite(&header, sizeof(header), 1, f);
            fclose(f);
            TouchForward(cooked, std::chrono::seconds(3600)); // not stale by time — only by version
            expectModified("outdated format version");
        }
    }

    TEST_CASE("A broken meta on a known asset keeps its entry and is never rewritten") {
        ScratchDir dir("scan_broken_meta");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);
        const AssetID id = MetaId(dir.SrcFile("cube.obj.meta"));

        REQUIRE(WriteFile(dir.SrcFile("cube.obj.meta"), "{ broken", 8));
        const AssetScanResult result = scanner.Scan(table);

        CHECK(CountKind(result, AssetChangeKind::Removed) == 0);
        CHECK(FindRecord(table, id) != nullptr);
        CHECK(HasWarningContaining(result, "cube.obj.meta' can't be used"));
        CHECK(ReadAll(dir.SrcFile("cube.obj.meta")) == "{ broken");
    }

    TEST_CASE("A meta declaring the wrong type skips the asset with a warning") {
        ScratchDir dir("scan_wrong_type");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));
        AssetMeta wrong;
        wrong.id   = AssetID::Generate();
        wrong.type = AssetType::Texture;
        REQUIRE(WriteMeta(dir.SrcFile("cube.obj.meta").string().c_str(), wrong));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table;
        const AssetScanResult result = scanner.Scan(table);

        CHECK(result.changes.empty());
        CHECK(table.empty());
        CHECK(HasWarningContaining(result, "declares type 'texture'"));
    }

    TEST_CASE("A burst of 40 new sources is reported completely") {
        ScratchDir dir("scan_burst");
        for (int i = 0; i < 40; ++i) {
            char name[32];
            snprintf(name, sizeof(name), "mesh_%02d.obj", i);
            REQUIRE(WriteObj(dir.SrcFile(name)));
        }

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table;
        const AssetScanResult result = scanner.Scan(table);
        CHECK(CountKind(result, AssetChangeKind::Added) == 40);
        CHECK(table.size() == 40);
    }

    TEST_CASE("A missing source root warns and reports every known asset removed") {
        ScratchDir dir("scan_missing_root");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));
        const AssetScanner scanner(dir.Src(), dir.Cooked());
        AssetTable table = ScanAndCookAll(scanner);

        const AssetScanner elsewhere((dir.root / "nope").generic_string(), dir.Cooked());
        const AssetScanResult result = elsewhere.Scan(table);
        CHECK(CountKind(result, AssetChangeKind::Removed) == 1);
        CHECK(HasWarningContaining(result, "cannot scan"));
    }
}

TEST_SUITE("Orphaned files and safe paths") {

    TEST_CASE("FindOrphanedFiles lists unused cooked files and source-less metas only") {
        ScratchDir dir("orphans_find");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));
        REQUIRE(WriteTga(dir.SrcFile("textures/grid.tga")));

        const AssetScanner scanner(dir.Src(), dir.Cooked());
        const AssetTable table = ScanAndCookAll(scanner);
        const AssetID cube = MetaId(dir.SrcFile("cube.obj.meta"));

        // Leftovers: an unknown UUID, an old path-named file, a known UUID
        // with the wrong extension, and a .meta whose source is gone
        const fs::path cooked = dir.root / "cooked";
        REQUIRE(WriteFile(cooked / (DescribeKeyForTest(AssetID::Generate()) + ".noxmesh"), "x", 1));
        REQUIRE(WriteFile(cooked / "cube.noxmesh", "x", 1));
        REQUIRE(WriteFile(cooked / (DescribeKeyForTest(cube) + ".noxtex"), "x", 1));
        REQUIRE(WriteFile(cooked / "notes.txt", "x", 1)); // not a cooked extension — ignored
        AssetMeta stray;
        stray.id = AssetID::Generate();
        std::error_code error;
        fs::create_directories(dir.SrcFile("props"), error);
        REQUIRE(WriteMeta(dir.SrcFile("props/gone.obj.meta").string().c_str(), stray));
        REQUIRE(WriteFile(dir.SrcFile("readme.txt"), "x", 1));
        REQUIRE(WriteFile(dir.SrcFile("readme.txt.meta"), "x", 1)); // its "source" exists — not an orphan

        const OrphanedFiles orphans = FindOrphanedFiles(scanner, table);
        CHECK(orphans.cookedFiles.size() == 3);
        REQUIRE(orphans.metaFiles.size() == 1);
        CHECK(orphans.metaFiles[0].find("props/gone.obj.meta") != std::string::npos);

        // The two real cooked files are not listed
        for (const std::string& path : orphans.cookedFiles) {
            CHECK(path.find(DescribeKeyForTest(cube) + ".noxmesh") == std::string::npos);
            CHECK(path.find("notes.txt") == std::string::npos);
        }
    }

    TEST_CASE("FindOrphanedFiles on a clean project finds nothing") {
        ScratchDir dir("orphans_none");
        REQUIRE(WriteObj(dir.SrcFile("cube.obj")));
        const AssetScanner scanner(dir.Src(), dir.Cooked());
        const AssetTable table = ScanAndCookAll(scanner);
        CHECK(FindOrphanedFiles(scanner, table).Empty());
    }

    TEST_CASE("IsSafeRelativePath accepts plain relative paths only") {
        CHECK(IsSafeRelativePath("cube.obj"));
        CHECK(IsSafeRelativePath("props/crates/crate.obj"));
        CHECK(IsSafeRelativePath("props\\crate.obj"));

        CHECK_FALSE(IsSafeRelativePath(""));
        CHECK_FALSE(IsSafeRelativePath("/cube.obj"));
        CHECK_FALSE(IsSafeRelativePath("C:/cube.obj"));
        CHECK_FALSE(IsSafeRelativePath("../cube.obj"));
        CHECK_FALSE(IsSafeRelativePath("props/../../cube.obj"));
        CHECK_FALSE(IsSafeRelativePath("props/./cube.obj"));
        CHECK_FALSE(IsSafeRelativePath("props//cube.obj"));
        CHECK_FALSE(IsSafeRelativePath("props/"));
        CHECK_FALSE(IsSafeRelativePath("cu?be.obj"));
        CHECK_FALSE(IsSafeRelativePath("cube\tobj"));
    }
}

TEST_SUITE("AssetDatabase") {

    TEST_CASE("Scan fills the table and the lookups find assets by UUID, path and type") {
        ScratchDir dir("db_lookup");
        REQUIRE(WriteObj(dir.SrcFile("props/Crate.obj")));
        REQUIRE(WriteObj(dir.SrcFile("floor.obj")));
        REQUIRE(WriteTga(dir.SrcFile("textures/grid.tga")));

        AssetDatabase db;
        REQUIRE(db.Scan(dir.Src().c_str(), dir.Cooked().c_str()));
        CHECK(db.Count() == 3);
        CHECK(db.Warnings().empty());

        const AssetID crateId = MetaId(dir.SrcFile("props/Crate.obj.meta"));
        const AssetRecord* crate = db.Find(crateId);
        REQUIRE(crate != nullptr);
        CHECK(AssetDatabase::DisplayName(*crate) == "Crate");

        CHECK(db.FindBySourcePath("props\\crate.OBJ") == crate); // case and slash insensitive
        CHECK(db.FindBySourcePath("nope.obj") == nullptr);
        CHECK(db.Find(AssetID::Generate()) == nullptr);

        uint32_t meshes = 0, textures = 0;
        db.ForEach(AssetType::Mesh,    [&](const AssetRecord&) { ++meshes; });
        db.ForEach(AssetType::Texture, [&](const AssetRecord&) { ++textures; });
        CHECK(meshes == 2);
        CHECK(textures == 1);
        CHECK(db.Snapshot().size() == 3);

        // Scan never cooks — that's the watcher's job
        CHECK_FALSE(fs::exists(dir.root / "cooked"));
    }

    TEST_CASE("Scan of a missing folder fails with a warning") {
        AssetDatabase db;
        CHECK_FALSE(db.Scan("definitely_not_a_folder", "cooked"));
        CHECK(db.Count() == 0);
        CHECK(db.Warnings().size() == 1);
    }
}
