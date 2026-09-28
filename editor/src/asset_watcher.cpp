#include "asset_watcher.hpp"
#include "asset_events.hpp"
#include "log.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <system_error>

namespace fs = std::filesystem;

namespace {
    // Copies a relative source path into an event's fixed buffer. Paths that
    // don't fit are truncated (logged) — the event is still delivered, because
    // the ID is what matters; the path is display metadata.
    template<size_t Size>
    void CopyEventPath(char (&out)[Size], const std::string& path) {
        if (path.size() >= Size)
            Log::Warning("[AssetWatcher] source path longer than {} characters, truncated in event: '{}'", Size - 1, path);
        const size_t length = std::min(path.size(), Size - 1);
        memcpy(out, path.data(), length);
        out[length] = '\0';
    }

    // Newest last-write time of a source and its .meta — what a failed cook is
    // remembered by, so it is retried as soon as either changes
    fs::file_time_type ChangeStamp(const std::string& source) {
        std::error_code error;
        const auto sourceTime = fs::last_write_time(source, error);
        const auto metaTime   = fs::last_write_time(source + ".meta", error);
        return std::max(sourceTime, error ? fs::file_time_type::min() : metaTime);
    }
}

// ── Lifetime ───────────────────────────────────────────────────────────────

bool AssetWatcher::Init(const char* sourceRoot, const char* cookedDir, const AssetTable& snapshot,
                        const uint32_t pollMs, const bool startThread) {
    Shutdown();
    if (!sourceRoot || !cookedDir) return false;

    m_scanner   = std::make_unique<AssetScanner>(sourceRoot, cookedDir);
    m_table     = snapshot;
    m_cookedDir = cookedDir;
    m_pollMs    = pollMs;
    m_failedCooks.clear();
    m_lastWarnings.clear();
    m_recookAll = false;
    {
        std::lock_guard lock(m_stopLock);
        m_stop = false;
    }

    // Synchronous first poll: stale or missing cooked files are written before
    // anything tries to load them
    ScanOnce();

    if (startThread) {
        try {
            m_thread = std::thread(&AssetWatcher::ThreadMain, this);
        } catch (const std::system_error& e) {
            Log::Error("[AssetWatcher] could not start the watcher thread: {}", e.what());
            return false;
        }
    }
    return true;
}

void AssetWatcher::Shutdown() {
    {
        std::lock_guard lock(m_stopLock);
        m_stop = true;
    }
    m_stopSignal.notify_all();
    if (m_thread.joinable()) m_thread.join();
}

void AssetWatcher::ThreadMain() {
    for (;;) {
        {
            // Wakes immediately on Shutdown instead of finishing the interval
            std::unique_lock lock(m_stopLock);
            if (m_stopSignal.wait_for(lock, std::chrono::milliseconds(m_pollMs), [this] { return m_stop; })) return;
        }
        ScanOnce();
    }
}

// ── Polling ────────────────────────────────────────────────────────────────

bool AssetWatcher::TryCook(const AssetChange& change, const bool force) {
    const fs::file_time_type stamp = ChangeStamp(m_scanner->SourcePath(change.sourcePath));

    auto failed = std::find_if(m_failedCooks.begin(), m_failedCooks.end(),
                               [&](const FailedCook& f) { return f.id == change.id; });
    if (!force && failed != m_failedCooks.end() && failed->stamp == stamp)
        return false; // same files that failed last time — wait for an edit

    if (m_scanner->Cook(change)) {
        if (failed != m_failedCooks.end()) m_failedCooks.erase(failed);
        return true;
    }

    if (failed != m_failedCooks.end()) failed->stamp = stamp;
    else m_failedCooks.push_back({change.id, stamp});
    Log::Warning("[AssetWatcher] '{}' will be cooked again after it is saved", change.sourcePath);
    return false;
}

void AssetWatcher::ScanOnce() {
    if (!m_scanner) return;

    const bool           recookAll = m_recookAll.exchange(false);
    AssetScanResult      result    = m_scanner->Scan(m_table);
    std::vector<AssetID> handled; // cooked (or attempted) this poll, for Recook All

    ReportWarnings(std::move(result.warnings));

    for (const AssetChange& change : result.changes) {
        switch (change.kind) {
            case AssetChangeKind::Added: {
                if (change.needsCook || recookAll) TryCook(change, recookAll);
                handled.push_back(change.id);

                // Sent even if the cook failed: the asset exists; it becomes
                // loadable with the UPDATED event of a later successful cook
                AssetAddedEvent event;
                event.id   = change.id;
                event.type = change.type;
                CopyEventPath(event.sourcePath, change.sourcePath);
                Enqueue(EVENT_ASSET_ADDED, event);
                break;
            }
            case AssetChangeKind::Moved: {
                AssetMovedEvent event;
                event.id   = change.id;
                event.type = change.type;
                CopyEventPath(event.newSourcePath, change.sourcePath);
                Enqueue(EVENT_ASSET_MOVED, event);

                // Normally nothing to cook — unless the file was also edited
                if ((change.needsCook || recookAll) && TryCook(change, recookAll))
                    Enqueue(EVENT_ASSET_UPDATED, AssetUpdatedEvent{change.id, change.type});
                handled.push_back(change.id);
                break;
            }
            case AssetChangeKind::Modified:
                if (TryCook(change, recookAll))
                    Enqueue(EVENT_ASSET_UPDATED, AssetUpdatedEvent{change.id, change.type});
                handled.push_back(change.id);
                break;

            case AssetChangeKind::Removed:
                m_failedCooks.erase(std::remove_if(m_failedCooks.begin(), m_failedCooks.end(),
                                                   [&](const FailedCook& f) { return f.id == change.id; }),
                                    m_failedCooks.end());
                Enqueue(EVENT_ASSET_REMOVED, AssetRemovedEvent{change.id, change.type});
                break;
        }
    }

    if (!recookAll) return;

    // Recook All: everything the scan didn't already handle
    for (const AssetRecord& record : m_table) {
        if (std::find(handled.begin(), handled.end(), record.id) != handled.end()) continue;

        AssetChange change;
        change.kind       = AssetChangeKind::Modified;
        change.id         = record.id;
        change.type       = record.type;
        change.sourcePath = record.sourcePath;
        change.needsCook  = true;
        if (TryCook(change, true)) Enqueue(EVENT_ASSET_UPDATED, AssetUpdatedEvent{record.id, record.type});
    }
}

void AssetWatcher::ReportWarnings(std::vector<std::string> warnings) {
    for (const std::string& warning : warnings)
        if (std::find(m_lastWarnings.begin(), m_lastWarnings.end(), warning) == m_lastWarnings.end())
            Log::Warning("[AssetWatcher] {}", warning);
    m_lastWarnings = std::move(warnings);
}

// ── Events ─────────────────────────────────────────────────────────────────

template<typename Payload>
void AssetWatcher::Enqueue(const EventID id, const Payload& payload) {
    static_assert(sizeof(Payload) <= EVENT_QUEUE_MAX_PAYLOAD, "event payload does not fit a queue slot");

    PendingEvent event;
    event.id = id;
    memcpy(event.payload, &payload, sizeof(Payload));

    std::lock_guard lock(m_eventsLock);
    m_events.push_back(event);
}

void AssetWatcher::FlushEvents(EventBus* bus) {
    // Take the whole batch under the lock, publish without it
    std::vector<PendingEvent> batch;
    {
        std::lock_guard lock(m_eventsLock);
        batch.swap(m_events);
    }
    if (batch.empty()) return;

    if (!bus) {
        if (!m_warnedNullBus) {
            Log::Error("[AssetWatcher] FlushEvents called without an EventBus - {} asset events discarded",
                       batch.size());
            m_warnedNullBus = true;
        }
        return;
    }

    for (const PendingEvent& event : batch) bus->Publish(event.id, event.payload);
}