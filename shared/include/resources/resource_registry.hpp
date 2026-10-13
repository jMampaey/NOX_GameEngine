#pragma once

#include "log.hpp"
#include "asset_id.hpp"

#include <cstdint>
#include <cstring>
#include <string>

/// @file
/// ResourceRegistry, the shared implementation behind the asset registries, and its key types.

/// Registry key for path-addressed resources.
///
/// Backslashes are normalised to forward slashes and comparison is
/// case-insensitive, matching how Windows resolves the same file. Implicitly
/// constructible from `const char*`, so callers can keep writing
/// `registry.Get("assets/cube.noxmesh")`.
///
/// A null, empty or too-long path produces an empty (invalid) key: a
/// truncated path would silently alias a different file.
class ResourcePath {
public:
    /// Longest accepted path, excluding the NUL.
    static constexpr uint32_t kMaxLength = 255;

    ResourcePath() = default;

    /// Creates a key from a path. Implicit on purpose; see the class description.
    /// @param path Path to the resource. Null, empty or longer than #kMaxLength gives an empty key.
    ResourcePath(const char* path) { // NOLINT(google-explicit-constructor)
        if (!path) return;
        const size_t length = strlen(path);
        if (length == 0 || length > kMaxLength) return;

        memcpy(m_path, path, length + 1);
        for (char* p = m_path; *p; ++p)
            if (*p == '\\') *p = '/';
    }

    /// @return The normalised path ('/' separators); empty for an invalid key.
    [[nodiscard]] const char* c_str() const { return m_path; }

    /// @return True for an invalid key.
    [[nodiscard]] bool IsEmpty() const { return m_path[0] == '\0'; }

    /// Compares two paths, ignoring case.
    /// @param other Path to compare with.
    /// @return True if both name the same file.
    bool operator==(const ResourcePath& other) const { return _stricmp(m_path, other.m_path) == 0; }

private:
    char m_path[kMaxLength + 1] = {};
};

/// @name Key helpers
/// ResourceRegistry finds these through overload resolution, so any key type
/// that provides both can be used.
/// @{

/// @param key Key to check.
/// @return True if @p key is not empty.
inline bool        IsValidKey(const ResourcePath& key)  { return !key.IsEmpty(); }

/// @param key Key to describe.
/// @return The path, for log lines.
inline std::string DescribeKey(const ResourcePath& key) { return key.c_str(); }

/// @param key Key to check.
/// @return True if @p key is not INVALID_ASSET.
inline bool IsValidKey(const AssetID& key) { return key.IsValid(); }

/// @param key Key to describe.
/// @return The UUID text, for log lines.
inline std::string DescribeKey(const AssetID& key) {
    char text[AssetID::kStringSize];
    key.ToString(text, sizeof(text));
    return text;
}

/// @}

/// A fixed-capacity table that maps keys to handles, loads on first request,
/// and hot-reloads entries that were marked stale.
///
/// The shared implementation behind MeshRegistry, TextureRegistry and
/// MaterialRegistry. Everything that differs per resource type lives in a
/// Traits struct:
/// @code
/// struct ExampleTraits {
///     using Handle  = MeshHandle;  // handle type returned to callers
///     using Context = IRenderer;   // passed through to Load / Destroy
///     static constexpr Handle      kInvalid  = INVALID_MESH;
///     static constexpr uint32_t    kCapacity = 64;
///     static constexpr const char* kName     = "MeshRegistry"; // log prefix
///     static Handle Load(const Key& key, const char* root, Context* ctx); // kInvalid on failure
///     static void   Destroy(Handle handle, Context* ctx);
/// };
/// @endcode
///
/// The Key type needs default construction, `operator==`, and two free
/// functions found by overload resolution: `IsValidKey(const Key&)` and
/// `DescribeKey(const Key&)` (for log lines). Overloads exist for AssetID
/// (what the asset registries use) and ResourcePath.
///
/// **Thread safety:** main thread only, for every method. The asset watcher
/// never calls in directly; its events are queued and drained on the main thread.
///
/// @tparam Key    Key type; see above.
/// @tparam Traits Per-resource behaviour; see above.
template<typename Key, typename Traits>
class ResourceRegistry {
public:
    using Handle  = typename Traits::Handle;  ///< Handle type returned to callers.
    using Context = typename Traits::Context; ///< Passed through to Traits::Load and Traits::Destroy.

    static constexpr Handle   kInvalid  = Traits::kInvalid;  ///< The invalid handle.
    static constexpr uint32_t kCapacity = Traits::kCapacity; ///< Maximum number of registered keys.

    ResourceRegistry() = default;
    ~ResourceRegistry() = default;

    // Non-copyable — entries own GPU handles
    ResourceRegistry(const ResourceRegistry&)            = delete;
    ResourceRegistry& operator=(const ResourceRegistry&) = delete;

    /// Sets the root folder passed to Traits::Load.
    ///
    /// For the asset registries, the cooked folder that MakeCookedPath builds
    /// on. Call before the first Load(); defaults to "" (working directory).
    /// @param root Root folder; null means "".
    void Init(const char* root) { m_root = root ? root : ""; }

    /// @return The root folder set with Init().
    [[nodiscard]] const std::string& Root() const { return m_root; }

    /// Registers a key and loads it now.
    ///
    /// Loading an already-loaded key returns the cached handle; loading a
    /// registered key whose earlier load failed retries immediately. If the
    /// load fails, the key stays registered with an invalid handle, so a
    /// later MarkStale() + FlushPending() (e.g. after the asset watcher cooks
    /// the file) loads it.
    /// @param key Key to load.
    /// @param ctx Context for Traits::Load; must not be null.
    /// @return The handle, or #kInvalid on failure, for an invalid key, or when full.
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

    /// Registers a key and loads it at the next FlushPending(), not now.
    ///
    /// For callers that aren't at a safe point to upload (e.g. an editor panel
    /// drawing its UI): the load happens where FlushPending() runs, outside the
    /// render pass. Does nothing for a loaded key; a registered key whose load
    /// failed is retried at the next FlushPending().
    /// @param key Key to request.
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

    /// Returns the current handle for a key.
    /// @param key Key to look up.
    /// @return The handle, or #kInvalid when unknown or not loaded yet.
    [[nodiscard]] Handle Get(const Key& key) const {
        if (!IsValidKey(key)) return kInvalid;
        const uint32_t idx = Find(key);
        return idx < kCapacity ? m_entries[idx].handle : kInvalid;
    }

    /// Returns whether a (re)load is scheduled for a key and hasn't run yet.
    ///
    /// Set by Request() and MarkStale(): what is loaded is about to be replaced.
    /// @param key Key to check.
    /// @return True if FlushPending() will (re)load it.
    [[nodiscard]] bool IsPending(const Key& key) const {
        if (!IsValidKey(key)) return false;
        const uint32_t idx = Find(key);
        return idx < kCapacity && m_entries[idx].pendingReload;
    }

    /// Schedules a (re)load of a registered key at the next FlushPending().
    /// @param key Key to reload. Unknown keys are ignored.
    void MarkStale(const Key& key) {
        if (!IsValidKey(key)) return;
        const uint32_t idx = Find(key);
        if (idx >= kCapacity) return; // not registered — nothing to reload

        m_entries[idx].pendingReload = true;
        Log::Info("[{}] marked stale '{}'", Traits::kName, DescribeKey(key));
    }

    /// (Re)loads every requested or stale entry.
    ///
    /// A successful reload issues a new handle and destroys the old one
    /// afterwards, so the old handle is never destroyed while the new one
    /// isn't ready. A failed reload keeps the old handle.
    /// @param ctx Context for Traits::Load and Traits::Destroy; null does nothing.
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

    /// Destroys one entry's handle and forgets the key. No-op for an unknown key.
    /// @param key Key to unload.
    /// @param ctx Context for Traits::Destroy; null does nothing.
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

    /// Destroys every handle and forgets every key.
    /// @param ctx Context for Traits::Destroy; null does nothing.
    void Shutdown(Context* ctx) {
        if (!ctx) return;
        for (Entry& e : m_entries) {
            if (!e.occupied) continue;
            if (e.handle != kInvalid) Traits::Destroy(e.handle, ctx);
            e = {};
        }
        m_count = 0;
    }

    /// Visits every loaded entry.
    ///
    /// Registered keys whose load failed are skipped. Don't Load() or Unload() inside the callback.
    /// @tparam Fn Callable as `fn(const Key&, Handle)`.
    /// @param fn  Called once per loaded entry.
    template<typename Fn>
    void ForEach(Fn&& fn) const {
        for (const Entry& e : m_entries)
            if (e.occupied && e.handle != kInvalid) fn(e.key, e.handle);
    }

    /// @return Number of registered keys, including ones whose load failed.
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