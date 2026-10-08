#pragma once

#include "log.hpp"
#include "asset_id.hpp"

#include <cstdint>
#include <cstring>
#include <string>

// ── resource_registry.hpp ──────────────────────────────────────────────────
//
// ResourceRegistry<Key, Traits> — the shared implementation behind
// MeshRegistry and TextureRegistry: a fixed-capacity table that maps a key to
// a GPU handle, loads on first request, and hot-reloads entries that were
// marked stale.
//
// Everything that differs per resource type lives in a Traits struct:
//
//   struct ExampleTraits {
//       using Handle  = MeshHandle;         // handle type returned to callers
//       using Context = IRenderer;          // passed through to Load/Destroy
//       static constexpr Handle      kInvalid  = INVALID_MESH;
//       static constexpr uint32_t    kCapacity = 64;
//       static constexpr const char* kName     = "MeshRegistry"; // log prefix
//       static Handle Load(const Key& key, const char* root, Context* ctx); // kInvalid on failure
//       static void   Destroy(Handle handle, Context* ctx);
//   };
//
// The Key type needs: default construction, operator==, and two free
// functions found by overload resolution — IsValidKey(const Key&) and
// DescribeKey(const Key&) (for log lines). Overloads exist for AssetID (what
// MeshRegistry and TextureRegistry use since Phase 13) and ResourcePath.
//
// Init(root) sets a root folder that is passed through to Traits::Load — for
// the asset registries, the cooked folder that MakeCookedPath builds on.
//
// ── Lifetime contract ──────────────────────────────────────────────────────
//   Load         — registers the key and loads it. If the load fails the key
//                  STAYS registered with an invalid handle, so a later
//                  MarkStale + FlushPending (e.g. after the asset watcher cooks
//                  the file) loads it. Loading an already-loaded key returns
//                  the cached handle; loading a registered-but-failed key
//                  retries immediately.
//   Request      — register a key and load it at the next FlushPending, without
//                  loading now. For callers that aren't at a safe point to
//                  upload (e.g. an editor panel drawing its UI): the load
//                  happens where FlushPending runs, outside the render pass.
//   Get          — current handle, or kInvalid when unknown or not loaded yet.
//   MarkStale    — schedule a (re)load of a registered key on the next
//                  FlushPending. Unknown keys are ignored.
//   IsPending    — a (re)load is scheduled and hasn't run yet.
//   FlushPending — (re)load every stale entry. A successful reload issues a
//                  NEW handle and destroys the old one afterwards, so the old
//                  handle is never destroyed while the new one isn't ready.
//                  A failed reload keeps the old handle.
//   Unload       — destroy one entry's handle and forget the key.
//   Shutdown     — destroy every handle and forget every key.
//
// Thread safety: main thread only, for every method. The asset watcher never
// calls in directly — its events are queued and drained on the main thread.

// ── ResourcePath ───────────────────────────────────────────────────────────
// Registry key for path-addressed resources. Backslashes are normalised to
// forward slashes and comparison is case-insensitive, matching how Windows
// resolves the same file. Implicitly constructible from const char* so
// callers can keep writing registry.Get("assets/cube.noxmesh").
//
// A null, empty, or too-long path produces an empty (invalid) key — a
// truncated path would silently alias a different file.

class ResourcePath {
public:
    static constexpr uint32_t kMaxLength = 255;

    ResourcePath() = default;

    // Implicit on purpose — see above
    ResourcePath(const char* path) { // NOLINT(google-explicit-constructor)
        if (!path) return;
        const size_t length = strlen(path);
        if (length == 0 || length > kMaxLength) return;

        memcpy(m_path, path, length + 1);
        for (char* p = m_path; *p; ++p)
            if (*p == '\\') *p = '/';
    }

    [[nodiscard]] const char* c_str() const { return m_path; }
    [[nodiscard]] bool IsEmpty() const { return m_path[0] == '\0'; }

    bool operator==(const ResourcePath& other) const { return _stricmp(m_path, other.m_path) == 0; }

private:
    char m_path[kMaxLength + 1] = {};
};

inline bool        IsValidKey(const ResourcePath& key)  { return !key.IsEmpty(); }
inline std::string DescribeKey(const ResourcePath& key) { return key.c_str(); }

// ── AssetID keys ───────────────────────────────────────────────────────────

inline bool IsValidKey(const AssetID& key) { return key.IsValid(); }
inline std::string DescribeKey(const AssetID& key) {
    char text[AssetID::kStringSize];
    key.ToString(text, sizeof(text));
    return text;
}

// ── ResourceRegistry ───────────────────────────────────────────────────────

template<typename Key, typename Traits>
class ResourceRegistry {
public:
    using Handle  = typename Traits::Handle;
    using Context = typename Traits::Context;

    static constexpr Handle   kInvalid  = Traits::kInvalid;
    static constexpr uint32_t kCapacity = Traits::kCapacity;

    ResourceRegistry() = default;
    ~ResourceRegistry() = default;

    // Non-copyable — entries own GPU handles
    ResourceRegistry(const ResourceRegistry&)            = delete;
    ResourceRegistry& operator=(const ResourceRegistry&) = delete;

    // Root folder passed to Traits::Load (for asset registries: the cooked
    // folder). Call before the first Load; defaults to "" (working directory).
    void Init(const char* root) { m_root = root ? root : ""; }
    [[nodiscard]] const std::string& Root() const { return m_root; }

    Handle Load(const Key& key, Context* ctx) {
        if (!IsValidKey(key) || !ctx) return kInvalid;

        if (const uint32_t existing = Find(key); existing < kCapacity) {
            Entry& e = m_entries[existing];
            if (e.handle != kInvalid) return e.handle;

            // Registered earlier but the load failed — retry now
            e.handle        = Traits::Load(e.key, m_root.c_str(), ctx);
            e.pendingReload = false;
            LogLoadResult(e);
            return e.handle;
        }

        if (m_count >= kCapacity) {
            Log::Error("[{}] capacity ({}) exceeded - cannot load '{}'", Traits::kName, kCapacity, DescribeKey(key));
            return kInvalid;
        }

        uint32_t slot = 0;
        while (m_entries[slot].occupied) ++slot; // m_count < kCapacity guarantees a free slot

        Entry& e        = m_entries[slot];
        e.key           = key;
        e.handle        = Traits::Load(key, m_root.c_str(), ctx);
        e.pendingReload = false;
        e.occupied      = true;
        ++m_count;

        LogLoadResult(e);
        return e.handle;
    }

    void Request(const Key& key) {
        if (!IsValidKey(key)) return;

        if (const uint32_t existing = Find(key); existing < kCapacity) {
            // Already loaded: nothing to do. Registered but not loaded (a failed
            // or pending load): try again at the next FlushPending.
            if (m_entries[existing].handle == kInvalid) m_entries[existing].pendingReload = true;
            return;
        }

        if (m_count >= kCapacity) {
            Log::Error("[{}] capacity ({}) exceeded - cannot request '{}'", Traits::kName, kCapacity, DescribeKey(key));
            return;
        }

        uint32_t slot = 0;
        while (m_entries[slot].occupied) ++slot;

        Entry& e        = m_entries[slot];
        e.key           = key;
        e.handle        = kInvalid;
        e.pendingReload = true;
        e.occupied      = true;
        ++m_count;
    }

    [[nodiscard]] Handle Get(const Key& key) const {
        if (!IsValidKey(key)) return kInvalid;
        const uint32_t idx = Find(key);
        return idx < kCapacity ? m_entries[idx].handle : kInvalid;
    }

    // True while a (re)load is scheduled for the key and hasn't run yet
    // (Request, MarkStale) — what is loaded is about to be replaced
    [[nodiscard]] bool IsPending(const Key& key) const {
        if (!IsValidKey(key)) return false;
        const uint32_t idx = Find(key);
        return idx < kCapacity && m_entries[idx].pendingReload;
    }

    void MarkStale(const Key& key) {
        if (!IsValidKey(key)) return;
        const uint32_t idx = Find(key);
        if (idx >= kCapacity) return; // not registered — nothing to reload

        m_entries[idx].pendingReload = true;
        Log::Info("[{}] marked stale '{}'", Traits::kName, DescribeKey(key));
    }

    void FlushPending(Context* ctx) {
        if (!ctx) return;

        for (Entry& e : m_entries) {
            if (!e.occupied || !e.pendingReload) continue;
            e.pendingReload = false;

            const Handle newHandle = Traits::Load(e.key, m_root.c_str(), ctx);
            if (newHandle == kInvalid) {
                Log::Warning("[{}] reload failed for '{}' - {}", Traits::kName, DescribeKey(e.key),
                             e.handle != kInvalid ? "keeping the previous version" : "still not loaded");
                continue;
            }

            const bool wasLoaded = e.handle != kInvalid;
            if (wasLoaded) Traits::Destroy(e.handle, ctx); // only after the new one is ready
            e.handle = newHandle;

            if (wasLoaded)
                Log::Info("[{}] hot-reloaded '{}' (handle={})", Traits::kName, DescribeKey(e.key), newHandle);
            else
                Log::Info("[{}] loaded '{}' (handle={})", Traits::kName, DescribeKey(e.key), newHandle);
        }
    }

    void Unload(const Key& key, Context* ctx) {
        if (!IsValidKey(key) || !ctx) return;
        const uint32_t idx = Find(key);
        if (idx >= kCapacity) return; // not registered — no-op

        Entry& e = m_entries[idx];
        if (e.handle != kInvalid) Traits::Destroy(e.handle, ctx);
        Log::Info("[{}] unloaded '{}'", Traits::kName, DescribeKey(e.key));
        e = {};
        --m_count;
    }

    void Shutdown(Context* ctx) {
        if (!ctx) return;
        for (Entry& e : m_entries) {
            if (!e.occupied) continue;
            if (e.handle != kInvalid) Traits::Destroy(e.handle, ctx);
            e = {};
        }
        m_count = 0;
    }

    // Visits every LOADED entry as fn(const Key&, Handle). Registered keys
    // whose load failed are skipped. Don't Load/Unload inside the callback.
    template<typename Fn>
    void ForEach(Fn&& fn) const {
        for (const Entry& e : m_entries)
            if (e.occupied && e.handle != kInvalid) fn(e.key, e.handle);
    }

    // Number of registered keys, including ones whose load failed
    [[nodiscard]] uint32_t Count() const { return m_count; }

private:
    struct Entry {
        Key    key           = {};
        Handle handle        = kInvalid;
        bool   pendingReload = false;
        bool   occupied      = false;
    };

    [[nodiscard]] uint32_t Find(const Key& key) const {
        for (uint32_t i = 0; i < kCapacity; ++i)
            if (m_entries[i].occupied && m_entries[i].key == key) return i;
        return kCapacity; // not found
    }

    static void LogLoadResult(const Entry& e) {
        if (e.handle != kInvalid)
            Log::Info("[{}] loaded '{}' (handle={})", Traits::kName, DescribeKey(e.key), e.handle);
        else
            Log::Warning("[{}] failed to load '{}' - will retry when it is marked stale", Traits::kName,
                         DescribeKey(e.key));
    }

    Entry       m_entries[kCapacity] = {};
    uint32_t    m_count              = 0;
    std::string m_root;
};