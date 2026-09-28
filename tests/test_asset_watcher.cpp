#include <doctest/doctest.h>
#include "asset_watcher.hpp"
#include "asset_database.hpp"
#include "asset_events.hpp"
#include "asset_meta.hpp"
#include "event_bus.hpp"
#include "nox_mesh.hpp"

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

// Records every asset event published on the bus, in order
struct EventRecorder {
    struct Entry {
        EventID     id;
        AssetID     asset;
        std::string path;         // ADDED / MOVED
        bool        cookedExists; // UPDATED: was the cooked file there when the event arrived?
    };

    std::vector<Entry> events;
    std::string        cookedDir;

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

    void Start() { REQUIRE(watcher.Init(dir.Src().c_str(), dir.Cooked().c_str(), AssetTable{}, 500, false)); }

    // One poll plus delivery — what one watcher tick + one editor frame do
    void Poll() {
        recorder.events.clear();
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

    TEST_CASE("CurrentWarnings reflects the latest poll; known warnings aren't repeated") {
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
}
