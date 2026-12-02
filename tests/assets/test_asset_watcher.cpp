#include <doctest/doctest.h>
#include "asset_watcher.hpp"
#include "asset_database.hpp"
#include "asset_events.hpp"
#include "asset_meta.hpp"
#include "event_bus.hpp"
#include "nox_mesh.hpp"
#include "scene_manager.hpp"
#include "scene_serializer.hpp"
#include <thread>
#include "file_utils.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── AssetWatcher tests (Phase 13, Step 3b) ─────────────────────────────────
// The watcher is started WITHOUT its thread (startThread = false) and driven
// with ScanOnce(), so every test is deterministic. Events go through a real
// EventBus into a recorder.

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

bool WriteText(const fs::path& path, const char* text) {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    FILE* f = nullptr;
    if (fopen_s(&f, path.string().c_str(), "wb") != 0 || !f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

AssetID MetaId(const fs::path& metaPath) {
    AssetMeta meta;
    return ReadMeta(metaPath.string().c_str(), &meta) == MetaReadResult::Ok ? meta.id : INVALID_ASSET;
}

void TouchForward(const fs::path& path, const std::chrono::seconds delta) {
    std::error_code error;
    fs::last_write_time(path, fs::last_write_time(path, error) + delta, error);
    REQUIRE_FALSE(error);
}

// RequestDelete's stand-in for the Recycle Bin: tests delete permanently, so
// running the suite doesn't fill the user's Recycle Bin with scratch files
bool DeletePermanently(const std::vector<fs::path>& paths, std::string* error) {
    for (const fs::path& path : paths) {
        std::error_code ec;
        fs::remove_all(path, ec);
        if (ec) {
            *error = ec.message();
            return false;
        }
    }
    return true;
}

// Records every asset event published on the bus, in order. File-operation
// results (EVENT_ASSET_FILE_OP) go into their own list, so the asset-event
// expectations stay exact.
struct EventRecorder {
    struct Entry {
        EventID     id;
        AssetID     asset;
        std::string path;         // ADDED / MOVED
        bool        cookedExists; // UPDATED: was the cooked file there when the event arrived?
    };

    struct FileOp {
        AssetFileOp op;
        bool        succeeded;
        std::string path;
    };

    std::vector<Entry>  events;
    std::vector<FileOp> fileOps;
    std::string         cookedDir;

    void Attach(EventBus& bus) {
        bus.Subscribe(EVENT_ASSET_ADDED, [](const void* d, void* u) {
            const auto* e = static_cast<const AssetAddedEvent*>(d);
            static_cast<EventRecorder*>(u)->events.push_back({EVENT_ASSET_ADDED, e->id, e->sourcePath, false});
        }, this);
        bus.Subscribe(EVENT_ASSET_MOVED, [](const void* d, void* u) {
            const auto* e = static_cast<const AssetMovedEvent*>(d);
            static_cast<EventRecorder*>(u)->events.push_back({EVENT_ASSET_MOVED, e->id, e->newSourcePath, false});
        }, this);
        bus.Subscribe(EVENT_ASSET_REMOVED, [](const void* d, void* u) {
            const auto* e = static_cast<const AssetRemovedEvent*>(d);
            static_cast<EventRecorder*>(u)->events.push_back({EVENT_ASSET_REMOVED, e->id, {}, false});
        }, this);
        bus.Subscribe(EVENT_ASSET_UPDATED, [](const void* d, void* u) {
            const auto* e    = static_cast<const AssetUpdatedEvent*>(d);
            auto*       self = static_cast<EventRecorder*>(u);
            char cooked[512];
            const bool exists = MakeCookedPath(cooked, sizeof(cooked), self->cookedDir.c_str(), e->id, e->type) &&
                                fs::exists(cooked);
            self->events.push_back({EVENT_ASSET_UPDATED, e->id, {}, exists});
        }, this);
        bus.Subscribe(EVENT_ASSET_FILE_OP, [](const void* d, void* u) {
            const auto* e = static_cast<const AssetFileOpEvent*>(d);
            static_cast<EventRecorder*>(u)->fileOps.push_back({e->op, e->succeeded, e->path});
        }, this);
    }

    [[nodiscard]] uint32_t Failures() const {
        uint32_t count = 0;
        for (const FileOp& op : fileOps)
            if (!op.succeeded) ++count;
        return count;
    }

    [[nodiscard]] uint32_t Count(const EventID id) const {
        uint32_t count = 0;
        for (const Entry& e : events)
            if (e.id == id) ++count;
        return count;
    }
};

// Everything a test needs: a tree, a bus with a recorder, and a watcher
// initialised from an empty database snapshot (a fresh project)
struct Fixture {
    ScratchDir    dir;
    EventBus      bus;
    EventRecorder recorder;
    AssetWatcher  watcher;

    explicit Fixture(const char* name) : dir(name) {
        recorder.cookedDir = dir.Cooked();
        recorder.Attach(bus);
    }

    void Start() {
        watcher.SetDeleteFunction(&DeletePermanently);
        REQUIRE(watcher.Init(dir.Src().c_str(), dir.Cooked().c_str(), AssetTable{}, 500, false));
    }

    // One poll plus delivery — what one watcher tick + one editor frame do
    void Poll() {
        recorder.events.clear();
        recorder.fileOps.clear();
        watcher.ScanOnce();
        watcher.FlushEvents(&bus);
    }
};

} // namespace

TEST_SUITE("AssetWatcher") {

    TEST_CASE("Init cooks a fresh tree synchronously and reports every asset as added") {
        Fixture fx("watch_init");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("props/crate.obj"), k_triangleObj));

        fx.Start();

        // Cooked before Init returned — the game can load right after
        const AssetID cube = MetaId(fx.dir.SrcFile("cube.obj.meta"));
        char cooked[512];
        REQUIRE(MakeCookedPath(cooked, sizeof(cooked), fx.dir.Cooked().c_str(), cube, AssetType::Mesh));
        CHECK(fs::exists(cooked));

        fx.watcher.FlushEvents(&fx.bus);
        CHECK(fx.recorder.Count(EVENT_ASSET_ADDED) == 2);
        CHECK(fx.recorder.events.size() == 2);
    }

    TEST_CASE("An idle poll publishes nothing") {
        Fixture fx("watch_idle");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.Poll();
        CHECK(fx.recorder.events.empty());
    }

    TEST_CASE("Editing a source re-cooks it BEFORE its UPDATED event is published") {
        Fixture fx("watch_update");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID id = MetaId(fx.dir.SrcFile("cube.obj.meta"));

        // Delete the cooked file so the event handler can prove it was rewritten
        char cooked[512];
        REQUIRE(MakeCookedPath(cooked, sizeof(cooked), fx.dir.Cooked().c_str(), id, AssetType::Mesh));
        std::error_code error;
        fs::remove(cooked, error);

        fx.Poll();
        REQUIRE(fx.recorder.events.size() == 1);
        CHECK(fx.recorder.events[0].id == EVENT_ASSET_UPDATED);
        CHECK(fx.recorder.events[0].asset == id);
        CHECK(fx.recorder.events[0].cookedExists);
    }

    TEST_CASE("Moving a source + meta publishes one MOVED with the new path, and nothing else") {
        Fixture fx("watch_move");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID id = MetaId(fx.dir.SrcFile("cube.obj.meta"));

        std::error_code error;
        fs::create_directories(fx.dir.SrcFile("props"), error);
        fs::rename(fx.dir.SrcFile("cube.obj"), fx.dir.SrcFile("props/cube.obj"), error);
        fs::rename(fx.dir.SrcFile("cube.obj.meta"), fx.dir.SrcFile("props/cube.obj.meta"), error);

        fx.Poll();
        REQUIRE(fx.recorder.events.size() == 1);
        CHECK(fx.recorder.events[0].id == EVENT_ASSET_MOVED);
        CHECK(fx.recorder.events[0].asset == id);
        CHECK(fx.recorder.events[0].path == "props/cube.obj");
    }

    TEST_CASE("Moving only the source (not its .meta) is still one MOVED under the same UUID") {
        Fixture fx("watch_move_without_meta");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID id = MetaId(fx.dir.SrcFile("cube.obj.meta"));

        std::error_code error;
        fs::create_directories(fx.dir.SrcFile("props"), error);
        fs::rename(fx.dir.SrcFile("cube.obj"), fx.dir.SrcFile("props/cube.obj"), error);

        fx.Poll();
        REQUIRE(fx.recorder.events.size() == 1);
        CHECK(fx.recorder.events[0].id == EVENT_ASSET_MOVED);
        CHECK(fx.recorder.events[0].asset == id);
        CHECK(MetaId(fx.dir.SrcFile("props/cube.obj.meta")) == id);
    }

    TEST_CASE("Deleting a source publishes one REMOVED") {
        Fixture fx("watch_remove");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID id = MetaId(fx.dir.SrcFile("cube.obj.meta"));

        std::error_code error;
        fs::remove(fx.dir.SrcFile("cube.obj"), error);
        fs::remove(fx.dir.SrcFile("cube.obj.meta"), error);

        fx.Poll();
        REQUIRE(fx.recorder.events.size() == 1);
        CHECK(fx.recorder.events[0].id == EVENT_ASSET_REMOVED);
        CHECK(fx.recorder.events[0].asset == id);
    }

    TEST_CASE("A burst of 40 new assets arrives complete") {
        Fixture fx("watch_burst");
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        for (int i = 0; i < 40; ++i) {
            char name[32];
            snprintf(name, sizeof(name), "mesh_%02d.obj", i);
            REQUIRE(WriteText(fx.dir.SrcFile(name), k_triangleObj));
        }

        fx.Poll();
        CHECK(fx.recorder.Count(EVENT_ASSET_ADDED) == 40); // the old 32-slot queue dropped 8 of these
    }

    TEST_CASE("Recook All re-cooks every asset and publishes UPDATED for each") {
        Fixture fx("watch_recook_all");
        REQUIRE(WriteText(fx.dir.SrcFile("a.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("b.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RecookAll();
        fx.Poll();
        CHECK(fx.recorder.Count(EVENT_ASSET_UPDATED) == 2);
        CHECK(fx.recorder.events.size() == 2);

        fx.Poll(); // the request is consumed
        CHECK(fx.recorder.events.empty());
    }

    TEST_CASE("A failed cook waits for an edit instead of retrying every poll") {
        Fixture fx("watch_failed_cook");
        REQUIRE(WriteText(fx.dir.SrcFile("broken.obj"), "this is not an obj file\n"));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus); // ADDED — the asset exists, it just didn't cook

        fx.Poll();
        CHECK(fx.recorder.events.empty()); // not retried, no UPDATED

        // Fixing the file makes it cook on the next poll
        REQUIRE(WriteText(fx.dir.SrcFile("broken.obj"), k_triangleObj));
        TouchForward(fx.dir.SrcFile("broken.obj"), std::chrono::seconds(5));
        fx.Poll();
        REQUIRE(fx.recorder.events.size() == 1);
        CHECK(fx.recorder.events[0].id == EVENT_ASSET_UPDATED);
        CHECK(fx.recorder.events[0].cookedExists);
    }

    TEST_CASE("FlushEvents without a bus discards the events without crashing") {
        Fixture fx("watch_null_bus");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();

        fx.watcher.FlushEvents(nullptr);
        fx.watcher.FlushEvents(&fx.bus);
        CHECK(fx.recorder.events.empty()); // already gone
    }

    TEST_CASE("RequestMove moves source and .meta together on the next poll") {
        Fixture fx("watch_request_move");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID id = MetaId(fx.dir.SrcFile("cube.obj.meta"));

        fx.watcher.RequestMove("cube.obj", "props/crates/box.obj"); // new folders + new name
        fx.Poll();

        REQUIRE(fx.recorder.events.size() == 1);
        CHECK(fx.recorder.events[0].id == EVENT_ASSET_MOVED);
        CHECK(fx.recorder.events[0].path == "props/crates/box.obj");
        CHECK(MetaId(fx.dir.SrcFile("props/crates/box.obj.meta")) == id);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("cube.obj")));
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("cube.obj.meta")));
    }

    TEST_CASE("RequestMove refuses unsafe paths, a type change and an existing target") {
        Fixture fx("watch_request_move_refused");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("floor.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestMove("cube.obj", "../outside.obj");
        fx.watcher.RequestMove("cube.obj", "cube.png");
        fx.watcher.RequestMove("cube.obj", "floor.obj");
        fx.watcher.RequestMove("missing.obj", "other.obj");
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        CHECK(fs::exists(fx.dir.SrcFile("cube.obj")));
        CHECK(fs::exists(fx.dir.SrcFile("floor.obj")));
    }

    TEST_CASE("RequestCleanOrphans deletes only files that are still orphaned") {
        Fixture fx("watch_clean");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        const std::string stray = fx.dir.Cooked() + "/cube.noxmesh"; // old path-named leftover
        REQUIRE(WriteText(stray, "x"));
        char used[512];
        REQUIRE(MakeCookedPath(used, sizeof(used), fx.dir.Cooked().c_str(),
                               MetaId(fx.dir.SrcFile("cube.obj.meta")), AssetType::Mesh));

        fx.watcher.RequestCleanOrphans({stray, used}); // the second one is in use
        fx.Poll();

        CHECK_FALSE(fs::exists(stray));
        CHECK(fs::exists(used));
    }

    // ── Phase 18, Step 1: Content Browser file operations ─────────────────

    TEST_CASE("RequestDelete removes a source and its .meta: one REMOVED and one successful file op") {
        Fixture fx("watch_delete");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID id = MetaId(fx.dir.SrcFile("cube.obj.meta"));

        fx.watcher.RequestDelete({"cube.obj"});
        fx.Poll();

        REQUIRE(fx.recorder.events.size() == 1);
        CHECK(fx.recorder.events[0].id == EVENT_ASSET_REMOVED);
        CHECK(fx.recorder.events[0].asset == id);
        REQUIRE(fx.recorder.fileOps.size() == 1);
        CHECK(fx.recorder.fileOps[0].op == AssetFileOp::Delete);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK(fx.recorder.fileOps[0].path == "cube.obj");
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("cube.obj")));
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("cube.obj.meta")));
    }

    TEST_CASE("RequestDelete on a folder removes everything in it") {
        Fixture fx("watch_delete_folder");
        REQUIRE(WriteText(fx.dir.SrcFile("props/a.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("props/deep/b.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("props/notes.txt"), "unknown files go with the folder"));
        REQUIRE(WriteText(fx.dir.SrcFile("keep.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestDelete({"props"});
        fx.Poll();

        CHECK(fx.recorder.Count(EVENT_ASSET_REMOVED) == 2);
        REQUIRE(fx.recorder.fileOps.size() == 1);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("props")));
        CHECK(fs::exists(fx.dir.SrcFile("keep.obj")));
    }

    TEST_CASE("RequestDelete refuses unsafe paths, missing files and unknown file types") {
        Fixture fx("watch_delete_refused");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("readme.txt"), "not an asset"));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestDelete({"../cube.obj", "missing.obj", "readme.txt", ""});
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        CHECK(fx.recorder.fileOps.size() == 4);
        CHECK(fx.recorder.Failures() == 4);
        CHECK(fs::exists(fx.dir.SrcFile("cube.obj")));
        CHECK(fs::exists(fx.dir.SrcFile("readme.txt")));
    }

    TEST_CASE("A failing delete function is reported as a failed file op and keeps the files") {
        Fixture fx("watch_delete_fails");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        fx.watcher.SetDeleteFunction([](const std::vector<fs::path>&, std::string* error) {
            *error = "file is in use";
            return false;
        });

        fx.watcher.RequestDelete({"cube.obj"});
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        REQUIRE(fx.recorder.fileOps.size() == 1);
        CHECK_FALSE(fx.recorder.fileOps[0].succeeded);
        CHECK(fs::exists(fx.dir.SrcFile("cube.obj")));
        CHECK(fs::exists(fx.dir.SrcFile("cube.obj.meta")));
    }

    TEST_CASE("RequestCreateFolder creates nested folders and refuses an existing name") {
        Fixture fx("watch_create_folder");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestCreateFolder("meshes/props");
        fx.watcher.RequestCreateFolder("meshes");     // exists now
        fx.watcher.RequestCreateFolder("cube.obj");   // a file has that name
        fx.watcher.RequestCreateFolder("bad|name");
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        REQUIRE(fx.recorder.fileOps.size() == 4);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK(fx.recorder.fileOps[0].path == "meshes/props");
        CHECK(fx.recorder.Failures() == 3);
        CHECK(fs::is_directory(fx.dir.SrcFile("meshes/props")));
    }

    TEST_CASE("Moving a folder keeps every UUID and publishes one MOVED per asset") {
        Fixture fx("watch_move_folder");
        REQUIRE(WriteText(fx.dir.SrcFile("props/a.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("props/deep/b.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID a = MetaId(fx.dir.SrcFile("props/a.obj.meta"));
        const AssetID b = MetaId(fx.dir.SrcFile("props/deep/b.obj.meta"));

        fx.watcher.RequestMove("props", "meshes/old_props");
        fx.Poll();

        CHECK(fx.recorder.Count(EVENT_ASSET_MOVED) == 2);
        CHECK(fx.recorder.Count(EVENT_ASSET_ADDED) == 0);
        CHECK(fx.recorder.Count(EVENT_ASSET_REMOVED) == 0);
        REQUIRE(fx.recorder.fileOps.size() == 1);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK(fx.recorder.fileOps[0].path == "meshes/old_props");
        CHECK(MetaId(fx.dir.SrcFile("meshes/old_props/a.obj.meta")) == a);
        CHECK(MetaId(fx.dir.SrcFile("meshes/old_props/deep/b.obj.meta")) == b);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("props")));
    }

    TEST_CASE("A folder move refuses a target inside itself and an existing target") {
        Fixture fx("watch_move_folder_refused");
        REQUIRE(WriteText(fx.dir.SrcFile("props/a.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("other/b.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestMove("props", "props/inner");
        fx.watcher.RequestMove("props", "PROPS/inner"); // the file system ignores case
        fx.watcher.RequestMove("props", "other");
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        CHECK(fx.recorder.Failures() == 3);
        CHECK(fs::exists(fx.dir.SrcFile("props/a.obj")));
        CHECK(fs::exists(fx.dir.SrcFile("other/b.obj")));
    }

    TEST_CASE("Requests run in order: create a folder, then move into it") {
        Fixture fx("watch_request_order");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestCreateFolder("crates");
        fx.watcher.RequestMove("cube.obj", "crates/cube.obj");
        fx.Poll();

        CHECK(fx.recorder.Failures() == 0);
        CHECK(fx.recorder.Count(EVENT_ASSET_MOVED) == 1);
        CHECK(fs::exists(fx.dir.SrcFile("crates/cube.obj.meta")));
    }

    TEST_CASE("Scene files are moved and deleted without asset events") {
        Fixture fx("watch_scene_files");
        REQUIRE(WriteText(fx.dir.SrcFile("scenes/level.noxscene"), "version = 1\n"));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestMove("scenes/level.noxscene", "scenes/level_01.noxscene");
        fx.watcher.RequestMove("scenes/level_01.noxscene", "scenes/level_01.obj"); // type change
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        REQUIRE(fx.recorder.fileOps.size() == 2);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK_FALSE(fx.recorder.fileOps[1].succeeded);
        CHECK(fs::exists(fx.dir.SrcFile("scenes/level_01.noxscene")));

        fx.watcher.RequestDelete({"scenes/level_01.noxscene"});
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        REQUIRE(fx.recorder.fileOps.size() == 1);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("scenes/level_01.noxscene")));
    }

    TEST_CASE("RequestImport copies in with name-clash suffixes and a new UUID per copy") {
        Fixture fx("watch_import");
        REQUIRE(WriteText(fx.dir.SrcFile("props/crate.obj"), k_triangleObj));
        const fs::path external = fx.dir.root / "outside" / "crate.obj";
        REQUIRE(WriteText(external, k_triangleObj));
        REQUIRE(WriteText(external.string() + ".meta", "an external .meta must not be copied"));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID original = MetaId(fx.dir.SrcFile("props/crate.obj.meta"));

        fx.watcher.RequestImport({external.string(), external.string()}, "props");
        fx.Poll();

        REQUIRE(fx.recorder.fileOps.size() == 2);
        CHECK(fx.recorder.fileOps[0].path == "props/crate (1).obj");
        CHECK(fx.recorder.fileOps[1].path == "props/crate (2).obj");
        CHECK(fx.recorder.Failures() == 0);
        CHECK(fx.recorder.Count(EVENT_ASSET_ADDED) == 2);

        const AssetID first  = MetaId(fx.dir.SrcFile("props/crate (1).obj.meta"));
        const AssetID second = MetaId(fx.dir.SrcFile("props/crate (2).obj.meta"));
        CHECK(first != INVALID_ASSET);
        CHECK(second != INVALID_ASSET);
        CHECK(first != original);
        CHECK(second != original);
        CHECK(first != second);
    }

    TEST_CASE("RequestImport refuses unknown types, missing files and an unsafe target folder") {
        Fixture fx("watch_import_refused");
        const fs::path text = fx.dir.root / "outside" / "notes.txt";
        const fs::path mesh = fx.dir.root / "outside" / "crate.obj";
        REQUIRE(WriteText(text, "not an asset"));
        REQUIRE(WriteText(mesh, k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestImport({text.string(), (fx.dir.root / "missing.obj").string()}, "");
        fx.watcher.RequestImport({mesh.string()}, "../escape");
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        CHECK(fx.recorder.fileOps.size() == 3);
        CHECK(fx.recorder.Failures() == 3);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("notes.txt")));
        CHECK_FALSE(fs::exists(fx.dir.root / "escape"));
    }

    TEST_CASE("RequestImport into the source root") {
        Fixture fx("watch_import_root");
        const fs::path mesh = fx.dir.root / "outside" / "crate.obj";
        REQUIRE(WriteText(mesh, k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestImport({mesh.string()}, "");
        fx.Poll();

        REQUIRE(fx.recorder.fileOps.size() == 1);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK(fx.recorder.fileOps[0].path == "crate.obj");
        CHECK(fs::exists(fx.dir.SrcFile("crate.obj.meta")));
    }

    TEST_CASE("RequestCreateScene writes an empty scene and refuses clashes and wrong extensions") {
        Fixture fx("watch_create_scene");
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestCreateScene("scenes/New Scene.noxscene");
        fx.watcher.RequestCreateScene("scenes/New Scene.noxscene"); // exists now
        fx.watcher.RequestCreateScene("scenes/level.obj");
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        REQUIRE(fx.recorder.fileOps.size() == 3);
        CHECK(fx.recorder.fileOps[0].op == AssetFileOp::CreateScene);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK(fx.recorder.fileOps[0].path == "scenes/New Scene.noxscene");
        CHECK(fx.recorder.Failures() == 2);
        CHECK(fs::file_size(fx.dir.SrcFile("scenes/New Scene.noxscene")) > 0);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("scenes/level.obj")));

        // ...and it is a scene the serializer opens, with nothing in it
        SceneManager scene;
        scene.Init();
        const std::string path = fx.dir.SrcFile("scenes/New Scene.noxscene").string();
        SceneSerializer::LegacyMaterials legacy;
        const SceneResult loaded = SceneSerializer::LoadFromFile(path.c_str(), &scene, &legacy);
        CHECK_MESSAGE(loaded.ok, loaded.message);
        CHECK(scene.GetAllEntities(nullptr, 0) == 0);
        CHECK(legacy.Empty()); // written in the current format
    }

    // ── Phase 19, Step 4: material requests ────────────────────────────────

    TEST_CASE("RequestCreateMaterial writes the source and a .meta with the caller's UUID, then it is cooked") {
        Fixture fx("watch_create_material");
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        MaterialSource material;
        material.tint = 0xFF336699;
        const AssetID id = AssetID::Generate();
        fx.watcher.RequestCreateMaterial("materials/stone.noxmat", material, id);
        fx.Poll();

        REQUIRE(fx.recorder.fileOps.size() == 1);
        CHECK(fx.recorder.fileOps[0].op == AssetFileOp::CreateMaterial);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK(fx.recorder.fileOps[0].path == "materials/stone.noxmat");

        // The same poll's scan adopted the UUID and cooked it
        REQUIRE(fx.recorder.Count(EVENT_ASSET_ADDED) == 1);
        CHECK(fx.recorder.events[0].asset == id);
        CHECK(MetaId(fx.dir.SrcFile("materials/stone.noxmat.meta")) == id);
        char cooked[512];
        REQUIRE(MakeCookedPath(cooked, sizeof(cooked), fx.dir.Cooked().c_str(), id, AssetType::Material));
        CHECK(fs::exists(cooked));

        // The file is the canonical text
        std::string text;
        REQUIRE(ReadWholeFile(fx.dir.SrcFile("materials/stone.noxmat").string().c_str(), &text, 4096));
        CHECK(text == WriteMaterialSource(material));
    }

    TEST_CASE("RequestCreateMaterial refuses clashes, wrong extensions, unsafe paths and used or invalid UUIDs") {
        Fixture fx("watch_create_material_refused");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("taken.noxmat"), WriteMaterialSource({}).c_str()));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID cubeId = MetaId(fx.dir.SrcFile("cube.obj.meta"));

        fx.watcher.RequestCreateMaterial("taken.noxmat", {}, AssetID::Generate()); // exists
        fx.watcher.RequestCreateMaterial("stone.mat", {}, AssetID::Generate());    // not .noxmat
        fx.watcher.RequestCreateMaterial("../stone.noxmat", {}, AssetID::Generate());
        fx.watcher.RequestCreateMaterial("a.noxmat", {}, cubeId);                  // the cube's UUID
        fx.watcher.RequestCreateMaterial("b.noxmat", {}, INVALID_ASSET);
        fx.Poll();

        CHECK(fx.recorder.events.empty());
        CHECK(fx.recorder.fileOps.size() == 5);
        CHECK(fx.recorder.Failures() == 5);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("a.noxmat")));
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("a.noxmat.meta")));
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("stone.mat")));
    }

    TEST_CASE("RequestWriteMaterial rewrites an existing material, which is re-cooked") {
        Fixture fx("watch_write_material");
        REQUIRE(WriteText(fx.dir.SrcFile("m.noxmat"), WriteMaterialSource({}).c_str()));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID id = MetaId(fx.dir.SrcFile("m.noxmat.meta"));

        // A file modified within the same second can look unchanged to the scan
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        MaterialSource changed;
        changed.tint = 0x80808080;
        fx.watcher.RequestWriteMaterial("m.noxmat", changed);
        fx.Poll();

        REQUIRE(fx.recorder.fileOps.size() == 1);
        CHECK(fx.recorder.fileOps[0].op == AssetFileOp::WriteMaterial);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK(fx.recorder.Count(EVENT_ASSET_UPDATED) == 1);
        CHECK(MetaId(fx.dir.SrcFile("m.noxmat.meta")) == id); // same asset

        std::string text;
        REQUIRE(ReadWholeFile(fx.dir.SrcFile("m.noxmat").string().c_str(), &text, 4096));
        CHECK(text == WriteMaterialSource(changed));
    }

    TEST_CASE("RequestWriteMaterial refuses missing files and non-materials") {
        Fixture fx("watch_write_material_refused");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        fx.watcher.RequestWriteMaterial("missing.noxmat", {});
        fx.watcher.RequestWriteMaterial("cube.obj", {});
        fx.watcher.RequestWriteMaterial("../x.noxmat", {});
        fx.Poll();

        CHECK(fx.recorder.Failures() == 3);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("missing.noxmat")));
    }

    TEST_CASE("Shutdown carries out what was queued since the last poll") {
        Fixture fx("watch_shutdown_drain");
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);

        // Queued, never polled — like a material saved just before Exit
        fx.watcher.RequestCreateFolder("late");
        MaterialSource material;
        material.tint = 0xFF336699;
        const AssetID id = AssetID::Generate();
        fx.watcher.RequestCreateMaterial("late/m.noxmat", material, id);
        CHECK_FALSE(fs::exists(fx.dir.SrcFile("late")));

        fx.watcher.Shutdown();
        CHECK(fs::is_directory(fx.dir.SrcFile("late")));
        CHECK(fs::exists(fx.dir.SrcFile("late/m.noxmat")));
        CHECK(MetaId(fx.dir.SrcFile("late/m.noxmat.meta")) == id);

        fx.watcher.Shutdown(); // twice is fine, and nothing is repeated
    }

    TEST_CASE("CurrentWarnings reflects the latest poll, known warnings aren't repeated") {
        Fixture fx("watch_warnings");
        AssetMeta meta;
        meta.id   = AssetID::Generate();
        meta.type = AssetType::Mesh;
        REQUIRE(WriteMeta(fx.dir.SrcFile("gone.obj.meta").string().c_str(), meta));
        fx.Start();

        std::vector<std::string> warnings = fx.watcher.CurrentWarnings();
        REQUIRE(warnings.size() == 1);
        CHECK(warnings[0].find("orphaned 'gone.obj.meta'") != std::string::npos);

        std::error_code error;
        fs::remove(fx.dir.SrcFile("gone.obj.meta"), error);
        fx.Poll();
        CHECK(fx.watcher.CurrentWarnings().empty());
    }

    TEST_CASE("The database follows the watcher's events") {
        Fixture fx("watch_database");
        REQUIRE(WriteText(fx.dir.SrcFile("cube.obj"), k_triangleObj));
        REQUIRE(WriteText(fx.dir.SrcFile("floor.obj"), k_triangleObj));

        // The editor's startup order: database scan, subscribe, watcher from its snapshot
        AssetDatabase db;
        REQUIRE(db.Scan(fx.dir.Src().c_str(), fx.dir.Cooked().c_str()));
        db.Subscribe(&fx.bus);
        REQUIRE(fx.watcher.Init(fx.dir.Src().c_str(), fx.dir.Cooked().c_str(), db.Snapshot(), 500, false));
        fx.watcher.FlushEvents(&fx.bus);
        CHECK(fx.recorder.Count(EVENT_ASSET_ADDED) == 0); // already known from the snapshot
        CHECK(db.Count() == 2);

        const AssetID cube  = MetaId(fx.dir.SrcFile("cube.obj.meta"));
        const AssetID floor = MetaId(fx.dir.SrcFile("floor.obj.meta"));

        std::error_code error;
        fs::create_directories(fx.dir.SrcFile("props"), error);
        fs::rename(fx.dir.SrcFile("cube.obj"), fx.dir.SrcFile("props/cube.obj"), error);
        fs::rename(fx.dir.SrcFile("cube.obj.meta"), fx.dir.SrcFile("props/cube.obj.meta"), error);
        fs::remove(fx.dir.SrcFile("floor.obj"), error);
        fs::remove(fx.dir.SrcFile("floor.obj.meta"), error);
        REQUIRE(WriteText(fx.dir.SrcFile("new.obj"), k_triangleObj));

        fx.Poll();
        REQUIRE(db.Find(cube) != nullptr);
        CHECK(db.Find(cube)->sourcePath == "props/cube.obj");
        CHECK(db.Find(floor) == nullptr);
        CHECK(db.FindBySourcePath("new.obj") != nullptr);
        CHECK(db.Count() == 2);

        db.Unsubscribe();
    }

    TEST_CASE("RequestEnvironmentSettings writes an environment's .meta and refuses bad values and other types") {
        Fixture fx("watch_environment_settings");
        // Not a real HDR: the cook fails, which doesn't matter here - the .meta is what's tested
        REQUIRE(WriteText(fx.dir.SrcFile("sky.hdr"), "not an image"));
        REQUIRE(WriteText(fx.dir.SrcFile("crate.obj"), k_triangleObj));
        fx.Start();
        fx.watcher.FlushEvents(&fx.bus);
        const AssetID id = MetaId(fx.dir.SrcFile("sky.hdr.meta"));
        REQUIRE(id != INVALID_ASSET);

        const EnvironmentImportSettings wanted{1024, 512, 64.f, false};
        fx.watcher.RequestEnvironmentSettings("sky.hdr", wanted);
        fx.watcher.RequestEnvironmentSettings("sky.hdr", {500, 256, 0.f, true}); // faceSize not a power of two
        fx.watcher.RequestEnvironmentSettings("crate.obj", wanted);              // not an environment
        fx.Poll();

        REQUIRE(fx.recorder.fileOps.size() == 3);
        CHECK(fx.recorder.fileOps[0].op == AssetFileOp::ImportSettings);
        CHECK(fx.recorder.fileOps[0].succeeded);
        CHECK_FALSE(fx.recorder.fileOps[1].succeeded);
        CHECK_FALSE(fx.recorder.fileOps[2].succeeded);

        AssetMeta meta;
        REQUIRE(ReadMeta(fx.dir.SrcFile("sky.hdr.meta").string().c_str(), &meta) == MetaReadResult::Ok);
        CHECK(meta.id == id); // same identity
        CHECK(EnvironmentImportSettings::From(meta) == wanted);
    }
}