#pragma once

#include "event_bus.hpp"
#include "event_payload.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdint>
#include <cstring>

/// @file
/// EventQueue: thread-safe hand-off of events to the main thread's EventBus.

/// Thread-safe, fixed-capacity ring buffer for cross-thread event delivery.
///
/// Enqueue() from any thread; FlushTo() from the main thread, which publishes
/// the events onto the (not thread-safe) EventBus. Flush once per frame.
/// EventBus::Publish is never called under the lock: the lock is held only
/// long enough to copy the entries out.
///
/// Capacity is a template parameter, so each site can size its queue without
/// heap allocation. A fixed ring suits producers with a known upper bound on
/// events per frame. The AssetWatcher is not one of them (its events per poll
/// grow with the number of assets), so it uses its own unbounded queue instead.
///
/// Payloads are copied into fixed slots of #MAX_PAYLOAD bytes. Enqueue() refuses
/// a larger payload instead of truncating it, and refuses an event when the
/// queue is full; both return false so the caller can react. Event headers
/// should static_assert their payload sizes against EVENT_QUEUE_MAX_PAYLOAD.
///
/// | Method    | Threads                    |
/// |-----------|----------------------------|
/// | Enqueue() | Any thread                 |
/// | FlushTo() | One thread only (main)     |
/// | Count()   | Any thread (approximate)   |
///
/// @tparam Capacity Maximum number of queued events.
template<uint32_t Capacity = 32>
class EventQueue {
public:
    /// Largest payload, in bytes, one event can carry.
    static constexpr uint32_t MAX_PAYLOAD = EVENT_QUEUE_MAX_PAYLOAD;

    /// Creates an empty queue.
    EventQueue()  { InitializeCriticalSection(&m_cs); }
    /// Destroys the queue; pending events are dropped.
    ~EventQueue() { DeleteCriticalSection(&m_cs); }

    // Non-copyable — owns a CRITICAL_SECTION
    EventQueue(const EventQueue&)            = delete;
    EventQueue& operator=(const EventQueue&) = delete;

    /// Queues one event. Safe to call from any thread.
    /// @param id       Event type.
    /// @param data     Payload to copy; may be null when @p dataSize is 0.
    /// @param dataSize Payload size in bytes; at most #MAX_PAYLOAD.
    /// @return False, and nothing queued, if the queue is full, @p dataSize
    ///         exceeds #MAX_PAYLOAD, or @p data is null with a non-zero size.
    bool Enqueue(EventID id, const void* data, uint32_t dataSize) {
        if (dataSize > MAX_PAYLOAD || (dataSize > 0 && !data)) return false;

        EnterCriticalSection(&m_cs);
        const bool hasRoom = m_count < Capacity;
        if (hasRoom) {
            Entry& e = m_entries[m_tail];
            e.id     = id;
            memset(e.payload, 0, sizeof(e.payload));
            if (dataSize > 0) memcpy(e.payload, data, dataSize);
            m_tail = (m_tail + 1) % Capacity;
            ++m_count;
        }
        LeaveCriticalSection(&m_cs);
        return hasRoom;
    }

    /// Drains every pending event and publishes them onto a bus. Main thread only.
    ///
    /// The lock is held only while copying the events out; Publish runs lock-free.
    /// @param bus Bus to publish on, or null to drain and discard the events.
    void FlushTo(EventBus* bus) {
        // Snapshot under the lock — never call Publish while holding it
        Entry batch[Capacity];
        uint32_t n = 0;

        EnterCriticalSection(&m_cs);
        n = m_count < Capacity ? m_count : Capacity;
        for (uint32_t i = 0; i < n; ++i) {
            batch[i] = m_entries[m_head];
            m_head = (m_head + 1) % Capacity;
        }
        m_count -= n;
        LeaveCriticalSection(&m_cs);

        for (uint32_t i = 0; i < n; ++i)
            if (bus) bus->Publish(batch[i].id, batch[i].payload);
    }

    /// Returns the number of queued events.
    /// @return The count; approximate, since it may be stale by the time the caller acts on it.
    uint32_t Count() const {
        EnterCriticalSection(&m_cs);
        const uint32_t c = m_count;
        LeaveCriticalSection(&m_cs);
        return c;
    }

private:
    // uint64_t storage gives the payload 8-byte alignment naturally, so
    // subscribers can read an AssetID (two uint64_t) straight from the
    // pointer. An alignas on a byte array would do the same but triggers
    // MSVC C4324 ("padded due to alignment specifier") under /W4 /WX.
    struct Entry {
        EventID  id = 0;
        uint64_t payload[MAX_PAYLOAD / sizeof(uint64_t)] = {};
    };
    static_assert(MAX_PAYLOAD % sizeof(uint64_t) == 0, "payload size must be a multiple of 8");

    Entry    m_entries[Capacity] = {};
    uint32_t m_head  = 0;
    uint32_t m_tail  = 0;
    uint32_t m_count = 0;
    mutable CRITICAL_SECTION m_cs;
};