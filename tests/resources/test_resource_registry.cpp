#include <doctest/doctest.h>
#include "resource_registry.hpp"

#include <cstring>
#include <string>

// ── ResourceRegistry tests ─────────────────────────────────────────────────
// Tests the shared registry logic once, against a fake resource type — no
// renderer, no files. FakeContext plays the role of the renderer: it decides
// which paths "exist", hands out increasing handles, and records destroys.
// MeshRegistry / TextureRegistry add only a loader call on top of this.

namespace {

struct FakeContext {
    static constexpr uint32_t kMaxFiles = 8;

    const char* existing[kMaxFiles] = {}; // paths that load successfully
    uint32_t    nextHandle   = 0;
    uint32_t    loadCalls    = 0;
    uint32_t    destroyCount = 0;
    uint32_t    lastDestroyed = UINT32_MAX;
    std::string lastRoot;                 // root the registry passed to the last Load

    void AddFile(const char* path) {
        for (const char*& slot : existing)
            if (!slot) { slot = path; return; }
    }
    void RemoveFile(const char* path) {
        for (const char*& slot : existing)
            if (slot && strcmp(slot, path) == 0) slot = nullptr;
    }
    [[nodiscard]] bool Exists(const char* path) const {
        for (const char* slot : existing)
            if (slot && strcmp(slot, path) == 0) return true;
        return false;
    }
};

struct FakeTraits {
    using Handle  = uint32_t;
    using Context = FakeContext;

    static constexpr Handle      kInvalid  = UINT32_MAX;
    static constexpr uint32_t    kCapacity = 4;
    static constexpr const char* kName     = "FakeRegistry";

    static Handle Load(const ResourcePath& path, const char* root, FakeContext* ctx) {
        ++ctx->loadCalls;
        ctx->lastRoot = root;
        return ctx->Exists(path.c_str()) ? ctx->nextHandle++ : kInvalid;
    }
    static void Destroy(const Handle handle, FakeContext* ctx) {
        ++ctx->destroyCount;
        ctx->lastDestroyed = handle;
    }
};

using FakeRegistry = ResourceRegistry<ResourcePath, FakeTraits>;
constexpr uint32_t kInvalid = FakeTraits::kInvalid;

} // namespace

// ── ResourcePath ───────────────────────────────────────────────────────────

TEST_SUITE("ResourcePath") {

    TEST_CASE("Backslashes are normalised to forward slashes") {
        const ResourcePath p("assets\\meshes\\cube.noxmesh");
        CHECK(strcmp(p.c_str(), "assets/meshes/cube.noxmesh") == 0);
    }

    TEST_CASE("Comparison ignores case and slash direction") {
        CHECK(ResourcePath("assets/Cube.noxmesh") == ResourcePath("ASSETS\\cube.NOXMESH"));
        CHECK_FALSE(ResourcePath("assets/cube.noxmesh") == ResourcePath("assets/floor.noxmesh"));
    }

    TEST_CASE("Null, empty and too-long paths produce an invalid key") {
        CHECK_FALSE(IsValidKey(ResourcePath(nullptr)));
        CHECK_FALSE(IsValidKey(ResourcePath("")));

        char tooLong[ResourcePath::kMaxLength + 2];
        memset(tooLong, 'a', sizeof(tooLong) - 1);
        tooLong[sizeof(tooLong) - 1] = '\0';
        CHECK_FALSE(IsValidKey(ResourcePath(tooLong)));

        char maxLength[ResourcePath::kMaxLength + 1];
        memset(maxLength, 'a', sizeof(maxLength) - 1);
        maxLength[sizeof(maxLength) - 1] = '\0';
        CHECK(IsValidKey(ResourcePath(maxLength)));
    }
}

// ── ResourceRegistry ───────────────────────────────────────────────────────

TEST_SUITE("ResourceRegistry") {

    TEST_CASE("Load of an existing file returns a valid handle") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        FakeRegistry reg;

        const uint32_t h = reg.Load("a.res", &ctx);
        CHECK(h != kInvalid);
        CHECK(reg.Get("a.res") == h);
        CHECK(reg.Count() == 1);
    }

    TEST_CASE("Loading the same key twice returns the cached handle") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        FakeRegistry reg;

        const uint32_t h1 = reg.Load("a.res", &ctx);
        const uint32_t h2 = reg.Load("A.RES", &ctx); // same key, different case
        CHECK(h1 == h2);
        CHECK(ctx.loadCalls == 1);
        CHECK(reg.Count() == 1);
    }

    TEST_CASE("Invalid key or null context is rejected without registering") {
        FakeContext ctx;
        FakeRegistry reg;

        CHECK(reg.Load(nullptr, &ctx) == kInvalid);
        CHECK(reg.Load("a.res", nullptr) == kInvalid);
        CHECK(reg.Get(nullptr) == kInvalid);
        CHECK(reg.Count() == 0);
        CHECK(ctx.loadCalls == 0);
    }

    TEST_CASE("Failed load stays registered and loads after MarkStale + FlushPending") {
        FakeContext ctx;
        FakeRegistry reg;

        // Requested before the file exists (e.g. not cooked yet)
        CHECK(reg.Load("late.res", &ctx) == kInvalid);
        CHECK(reg.Count() == 1);
        CHECK(reg.Get("late.res") == kInvalid);

        // The file appears and the watcher reports it
        ctx.AddFile("late.res");
        reg.MarkStale("late.res");
        reg.FlushPending(&ctx);

        CHECK(reg.Get("late.res") != kInvalid);
        CHECK(ctx.destroyCount == 0); // there was no old handle to destroy
    }

    TEST_CASE("Load of a registered-but-failed key retries immediately") {
        FakeContext ctx;
        FakeRegistry reg;

        CHECK(reg.Load("late.res", &ctx) == kInvalid);
        ctx.AddFile("late.res");

        const uint32_t h = reg.Load("late.res", &ctx);
        CHECK(h != kInvalid);
        CHECK(reg.Count() == 1); // still one entry, not a second one
    }

    TEST_CASE("Hot reload issues a new handle and destroys the old one") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        FakeRegistry reg;

        const uint32_t original = reg.Load("a.res", &ctx);
        reg.MarkStale("a.res");
        reg.FlushPending(&ctx);

        const uint32_t reloaded = reg.Get("a.res");
        CHECK(reloaded != kInvalid);
        CHECK(reloaded != original);
        CHECK(ctx.destroyCount == 1);
        CHECK(ctx.lastDestroyed == original);
    }

    TEST_CASE("Failed hot reload keeps the previous handle") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        FakeRegistry reg;

        const uint32_t original = reg.Load("a.res", &ctx);
        ctx.RemoveFile("a.res"); // e.g. a half-written file mid-cook
        reg.MarkStale("a.res");
        reg.FlushPending(&ctx);

        CHECK(reg.Get("a.res") == original);
        CHECK(ctx.destroyCount == 0);
    }

    TEST_CASE("FlushPending only reloads stale entries, once") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        ctx.AddFile("b.res");
        FakeRegistry reg;

        reg.Load("a.res", &ctx);
        reg.Load("b.res", &ctx);
        reg.MarkStale("b.res");

        reg.FlushPending(&ctx);
        CHECK(ctx.loadCalls == 3); // a, b, and b's reload

        reg.FlushPending(&ctx);    // nothing stale any more
        CHECK(ctx.loadCalls == 3);
    }

    TEST_CASE("MarkStale on an unknown key does nothing") {
        FakeContext ctx;
        FakeRegistry reg;

        reg.MarkStale("unknown.res");
        reg.FlushPending(&ctx);
        CHECK(ctx.loadCalls == 0);
        CHECK(reg.Count() == 0);
    }

    TEST_CASE("Capacity limit rejects new keys but still serves existing ones") {
        FakeContext ctx;
        const char* files[] = {"0.res", "1.res", "2.res", "3.res", "4.res"};
        for (const char* file : files) ctx.AddFile(file);
        FakeRegistry reg;

        for (uint32_t i = 0; i < FakeTraits::kCapacity; ++i)
            CHECK(reg.Load(files[i], &ctx) != kInvalid);

        CHECK(reg.Load("4.res", &ctx) == kInvalid);
        CHECK(reg.Count() == FakeTraits::kCapacity);
        CHECK(reg.Load("0.res", &ctx) != kInvalid); // cached key still works
    }

    TEST_CASE("Unload destroys one entry and frees its slot") {
        FakeContext ctx;
        const char* files[] = {"0.res", "1.res", "2.res", "3.res", "4.res"};
        for (const char* file : files) ctx.AddFile(file);
        FakeRegistry reg;

        for (uint32_t i = 0; i < FakeTraits::kCapacity; ++i) reg.Load(files[i], &ctx);
        const uint32_t h1 = reg.Get("1.res");

        reg.Unload("1.res", &ctx);
        CHECK(ctx.destroyCount == 1);
        CHECK(ctx.lastDestroyed == h1);
        CHECK(reg.Get("1.res") == kInvalid);
        CHECK(reg.Count() == FakeTraits::kCapacity - 1);

        CHECK(reg.Load("4.res", &ctx) != kInvalid); // the freed slot is reused
        CHECK(reg.Get("0.res") != kInvalid);        // neighbours untouched
    }

    TEST_CASE("Unload of a failed entry destroys nothing") {
        FakeContext ctx;
        FakeRegistry reg;

        reg.Load("missing.res", &ctx);
        reg.Unload("missing.res", &ctx);
        CHECK(ctx.destroyCount == 0);
        CHECK(reg.Count() == 0);
    }

    TEST_CASE("ForEach visits loaded entries only") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        ctx.AddFile("b.res");
        FakeRegistry reg;

        reg.Load("a.res", &ctx);
        reg.Load("b.res", &ctx);
        reg.Load("missing.res", &ctx);

        uint32_t visited = 0;
        bool sawMissing = false;
        reg.ForEach([&](const ResourcePath& path, const uint32_t handle) {
            ++visited;
            if (path == ResourcePath("missing.res")) sawMissing = true;
            CHECK(handle != kInvalid);
        });
        CHECK(visited == 2);
        CHECK_FALSE(sawMissing);
    }

    TEST_CASE("Request loads at the next FlushPending, not immediately") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        FakeRegistry reg;

        reg.Request("a.res");
        CHECK(ctx.loadCalls == 0);        // nothing loaded yet
        CHECK(reg.Get("a.res") == kInvalid);
        CHECK(reg.Count() == 1);          // but registered

        reg.FlushPending(&ctx);
        CHECK(ctx.loadCalls == 1);
        CHECK(reg.Get("a.res") != kInvalid);
    }

    TEST_CASE("Request of a loaded key does nothing") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        FakeRegistry reg;

        const uint32_t h = reg.Load("a.res", &ctx);
        reg.Request("a.res");
        reg.FlushPending(&ctx);
        CHECK(ctx.loadCalls == 1);        // no reload
        CHECK(reg.Get("a.res") == h);
    }

    TEST_CASE("Request retries a key whose load failed") {
        FakeContext ctx;
        FakeRegistry reg;

        reg.Request("late.res");
        reg.FlushPending(&ctx);           // file doesn't exist yet
        CHECK(reg.Get("late.res") == kInvalid);

        ctx.AddFile("late.res");
        reg.Request("late.res");
        reg.FlushPending(&ctx);
        CHECK(reg.Get("late.res") != kInvalid);
    }

    TEST_CASE("Request ignores invalid keys and respects capacity") {
        FakeContext ctx;
        FakeRegistry reg;

        reg.Request(nullptr);
        CHECK(reg.Count() == 0);

        const char* files[] = {"0.res", "1.res", "2.res", "3.res", "4.res"};
        for (const char* file : files) reg.Request(file);
        CHECK(reg.Count() == FakeTraits::kCapacity);
    }

    TEST_CASE("Init's root is passed to every load and reload") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        FakeRegistry reg;

        reg.Load("a.res", &ctx);
        CHECK(ctx.lastRoot.empty()); // default: working directory

        reg.Init("cooked/root");
        reg.MarkStale("a.res");
        reg.FlushPending(&ctx);
        CHECK(ctx.lastRoot == "cooked/root");
        CHECK(reg.Root() == "cooked/root");
    }

    TEST_CASE("AssetID keys: invalid IDs are rejected and IDs describe as UUID text") {
        CHECK_FALSE(IsValidKey(INVALID_ASSET));
        const AssetID id = AssetID::Generate();
        CHECK(IsValidKey(id));

        char text[AssetID::kStringSize];
        id.ToString(text, sizeof(text));
        CHECK(DescribeKey(id) == text);
    }

    TEST_CASE("Shutdown destroys every loaded handle and forgets every key") {
        FakeContext ctx;
        ctx.AddFile("a.res");
        ctx.AddFile("b.res");
        FakeRegistry reg;

        reg.Load("a.res", &ctx);
        reg.Load("b.res", &ctx);
        reg.Load("missing.res", &ctx);

        reg.Shutdown(&ctx);
        CHECK(ctx.destroyCount == 2); // the failed entry had nothing to destroy
        CHECK(reg.Count() == 0);
        CHECK(reg.Get("a.res") == kInvalid);
    }
}
