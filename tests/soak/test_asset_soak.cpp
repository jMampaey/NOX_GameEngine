#include <doctest/doctest.h>
#include "asset_watcher.hpp"
#include "asset_database.hpp"
#include "asset_events.hpp"
#include "asset_meta.hpp"
#include "event_bus.hpp"
#include "support/test_file_io.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

// ── Asset identity soak (Phase 13, Step 6) ─────────────────────────────────
//
// One asset is renamed and moved 500 times through nested folders, the three
// ways it happens in practice:
//   - through the Assets panel      (AssetWatcher::RequestMove)
//   - in Explorer, with the .meta   (both files renamed on disk)
//   - in Explorer, WITHOUT the .meta (only the source moved — adopted; these
//     cycles keep the file name, as the adoption rule requires)
// After every step one watcher poll runs, and:
//   - exactly one MOVED event arrives, for the same UUID, with the new path
//   - no ADDED / REMOVED / UPDATED event ever arrives
//   - the .meta next to the source still holds the original UUID
//   - the cooked file is never rewritten (same last-write time, same size)
//     and it stays the only cooked file
//   - the AssetDatabase, following the events, agrees on the path
//
// The watcher runs without its thread (ScanOnce per step), so the soak is
// deterministic and runs in a few seconds.

namespace fs = std::filesystem;

namespace {

constexpr int k_cycles = 500;

constexpr const char* k_triangleObj =
    "v 0 0 0\n" "v 1 0 0\n" "v 0 1 0\n"
    "vt 0 0\n" "vt 1 0\n" "vt 0 1\n"
    "vn 0 0 1\n"
    "f 1/1/1 2/2/1 3/3/1\n";

// Places the asset visits, cycled through — nested, sibling and root folders
const char* const k_folders[] = {"", "props", "props/crates", "props/crates/small", "environment", "environment/rocks"};
const char* const k_names[]   = {"cube.obj", "box.obj", "crate.obj"};

struct SoakRecorder {
    uint32_t    moved   = 0;
    uint32_t    others  = 0; // ADDED / REMOVED / UPDATED — must stay zero
    AssetID     lastId;
    std::string lastPath;

    void Attach(EventBus& bus) {
        bus.Subscribe(EVENT_ASSET_MOVED, [](const void* d, void* u) {
            auto* self = static_cast<SoakRecorder*>(u);
            const auto* e = static_cast<const AssetMovedEvent*>(d);
            ++self->moved;
            self->lastId   = e->id;
            self->lastPath = e->newSourcePath;
        }, this);
        auto other = [](const void*, void* u) { ++static_cast<SoakRecorder*>(u)->others; };
        bus.Subscribe(EVENT_ASSET_ADDED,   other, this);
        bus.Subscribe(EVENT_ASSET_REMOVED, other, this);
        bus.Subscribe(EVENT_ASSET_UPDATED, other, this);
    }
};

AssetID MetaId(const fs::path& metaPath) {
    AssetMeta meta;
    return ReadMeta(metaPath.string().c_str(), &meta) == MetaReadResult::Ok ? meta.id : INVALID_ASSET;
}

uint32_t CountCookedFiles(const fs::path& dir) {
    uint32_t count = 0;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(dir, error))
        if (entry.path().extension() == ".noxmesh") ++count;
    return count;
}

} // namespace

TEST_SUITE("Asset identity soak") {

    TEST_CASE("500 renames and moves keep one UUID, one cooked file and zero re-cooks") {
        const fs::path root = "soak_asset_identity";
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root / "src", error);
        const std::string src    = (root / "src").generic_string();
        const std::string cooked = (root / "cooked").generic_string();

        {
            TestFiles::File file(root / "src" / "cube.obj", "wb");
            REQUIRE(file.IsOpen());
            file.Puts(k_triangleObj);
            REQUIRE(file.Close());
        }

        // Editor startup order: database scan → subscribe → watcher from the snapshot
        EventBus      bus;
        SoakRecorder  recorder;
        AssetDatabase database;
        AssetWatcher  watcher;
        REQUIRE(database.Scan(src.c_str(), cooked.c_str()));
        database.Subscribe(&bus);
        REQUIRE(watcher.Init(src.c_str(), cooked.c_str(), database.Snapshot(), 500, false));
        recorder.Attach(bus);
        watcher.FlushEvents(&bus);
        // The first poll cooked the (known, not yet cooked) asset: one UPDATED.
        // Everything after this point must be moves only.
        CHECK(recorder.others == 1);
        CHECK(recorder.moved == 0);
        recorder.others = 0;

        const AssetID id = MetaId(root / "src" / "cube.obj.meta");
        REQUIRE(id.IsValid());

        char cookedPath[512];
        REQUIRE(MakeCookedPath(cookedPath, sizeof(cookedPath), cooked.c_str(), id, AssetType::Mesh));
        const auto cookedTime = fs::last_write_time(cookedPath, error);
        const auto cookedSize = fs::file_size(cookedPath, error);
        REQUIRE_FALSE(error);

        std::string current = "cube.obj";
        uint32_t viaPanel = 0, withMeta = 0, withoutMeta = 0;

        for (int cycle = 0; cycle < k_cycles; ++cycle) {
            // Next place: walk folders and names in different periods so the
            // asset visits every combination, never staying where it is
            // A move without the .meta can only be recognised when the file
            // name stays the same (that's the adoption rule), so those cycles
            // change the folder only — like dragging the file in Explorer.
            const bool        keepName    = cycle % 3 == 2;
            const size_t      slash       = current.find_last_of('/');
            const std::string currentName = slash == std::string::npos ? current : current.substr(slash + 1);

            std::string target;
            for (int step = 0; target.empty() || target == current; ++step) {
                const std::string folder = k_folders[(cycle + step) % std::size(k_folders)];
                const std::string name   = keepName ? currentName : k_names[((cycle + step) / 2) % std::size(k_names)];
                target = folder.empty() ? name : folder + "/" + name;
            }

            const fs::path from = root / "src" / current;
            const fs::path to   = root / "src" / target;
            fs::create_directories(to.parent_path(), error);

            switch (cycle % 3) {
                case 0: // Assets panel
                    watcher.RequestMove(current, target);
                    ++viaPanel;
                    break;
                case 1: // Explorer, source and .meta together
                    fs::rename(from, to, error);
                    fs::rename(fs::path(from.string() + ".meta"), fs::path(to.string() + ".meta"), error);
                    ++withMeta;
                    break;
                default: // Explorer, only the source — the .meta is left behind and adopted
                    fs::rename(from, to, error);
                    ++withoutMeta;
                    break;
            }
            REQUIRE_FALSE(error);

            const uint32_t movedBefore = recorder.moved;
            watcher.ScanOnce();
            watcher.FlushEvents(&bus);

            CAPTURE(cycle);
            CAPTURE(current);
            CAPTURE(target);
            REQUIRE(recorder.moved == movedBefore + 1);
            REQUIRE(recorder.others == 0);
            REQUIRE(recorder.lastId == id);
            REQUIRE(recorder.lastPath == target);
            REQUIRE(MetaId(fs::path(to.string() + ".meta")) == id);
            REQUIRE_FALSE(fs::exists(fs::path(from.string() + ".meta")));

            const AssetRecord* record = database.Find(id);
            REQUIRE(record != nullptr);
            REQUIRE(record->sourcePath == target);

            current = target;
        }

        // Every path was exercised, and nothing about the cooked output changed
        CHECK(viaPanel > 100);
        CHECK(withMeta > 100);
        CHECK(withoutMeta > 100);
        CHECK(database.Count() == 1);
        CHECK(fs::last_write_time(cookedPath, error) == cookedTime);
        CHECK(fs::file_size(cookedPath, error) == cookedSize);
        CHECK(CountCookedFiles(root / "cooked") == 1);

        database.Unsubscribe();
        watcher.Shutdown();
        fs::remove_all(root, error);
    }
}