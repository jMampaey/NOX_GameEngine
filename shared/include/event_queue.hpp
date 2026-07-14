#pragma once

#include "event_bus.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdint>
#include <cstring>

// ── EventQueue ────────────────────────────────────────────────────────────
//
// Thread-safe fixed-capacity ring buffer for cross-thread event delivery.
//
// Intended use: a background thread calls Enqueue; the main thread calls
// Drain (or FlushTo) once per frame. EventBus::Publish is never called
// under the lock — the lock is held only long enough to copy one entry.
//
// Capacity is a template parameter so each site can size appropriately
// without heap allocation. The default of 32 covers any realistic burst
// from the asset watcher's 500 ms poll interval.
//
// Threading contract:
//   Enqueue  — safe to call from any thread
//   Drain    — must be called from one thread only (the main thread)
//   FlushTo  — must be called from one thread only (the main thread)

template<uint32_t Capacity = 32>
class EventQueue {
public:
    EventQueue()  { InitializeCriticalSection(&m_cs); }
    ~EventQueue() { DeleteCriticalSection(&m_cs); }

    // Non-copyable — owns a CRITICAL_SECTION
    EventQueue(const EventQueue&)            = delete;
    EventQueue& operator=(const EventQueue&) = delete;

    // Enqueue one event. If the queue is full the event is silently dropped.
    // Safe to call from any thread.
    void Enqueue(EventID id, const void* data, uint32_t dataSize) {
        EnterCriticalSection(&m_cs);
        if (m_count < Capacity) {
            Entry& e    = m_entries[m_tail];
            e.id        = id;
            const uint32_t n = dataSize < sizeof(e.payload) ? dataSize : sizeof(e.payload);
            memcpy(e.payload, data, n);
            m_tail = (m_tail + 1) % Capacity;
            ++m_count;
        }
        LeaveCriticalSection(&m_cs);
    }

    // Drain up to outCapacity entries into out[]. Returns number drained.
    // Must be called from the main thread only.
    uint32_t Drain(EventID* outIds, void** outPayloads, uint32_t outCapacity) = delete; // use FlushTo

    // Drain all pending events and publish them onto bus.
    // Holds the lock only during the drain step; Publish runs lock-free.
    // Must be called from the main thread only.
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

    // Returns the number of events currently in the queue.
    // Approximate — may be stale by the time the caller acts on it.
    uint32_t Count() const {
        EnterCriticalSection(&m_cs);
        const uint32_t c = m_count;
        LeaveCriticalSection(&m_cs);
        return c;
    }

private:
    static constexpr uint32_t MAX_PAYLOAD = 256;

    struct Entry {
        EventID id = 0;
        uint8_t payload[MAX_PAYLOAD] = {};
    };

    Entry    m_entries[Capacity] = {};
    uint32_t m_head  = 0;
    uint32_t m_tail  = 0;
    uint32_t m_count = 0;
    mutable CRITICAL_SECTION m_cs;
};