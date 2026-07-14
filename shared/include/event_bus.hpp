#pragma once

#include <cstdint>

// Maximum number of distinct event types the bus can handle
static constexpr size_t MAX_EVENT_TYPES = 64;

// Maximum number of subscribers per event type;
static constexpr size_t MAX_SUBSCRIBERS = 16;

// Plain function pointer - no std::function, no heap allocation
using EventCallback = void(*)(const void *eventData, void *userData);

// Each event type is identified by a unique uint32_t ID.
using EventID = uint32_t;

// ── Threading contract ─────────────────────────────────────────────────────
// EventBus is NOT thread-safe. All calls to Subscribe, Unsubscribe, Publish,
// and Clear must be made from the same thread (the main thread).
//
// Background threads that need to fire events must enqueue them into a
// thread-safe intermediary (e.g. AssetWatcher::EventQueue) and flush onto
// the main thread at the top of each frame via FlushEvents(EventBus*).
// This avoids holding a lock while dispatching (which would risk deadlock
// if a subscriber tries to Subscribe/Unsubscribe during a callback).
// ──────────────────────────────────────────────────────────────────────────
class EventBus {
public:
    EventBus();

    // Register a callback for a given event type.
    // userData is passed back to the callback on dispatch — use it to pass a
    // system pointer so the callback can access its owner.
    // Must be called from the main thread only.
    bool Subscribe(EventID event, EventCallback callback, void *userData = nullptr);

    // Unsubscribe a specific callback from an event type.
    // Must be called from the main thread only.
    void Unsubscribe(EventID event, EventCallback callback);

    // Fire an event — calls all subscribers synchronously, in registration order.
    // eventData must point to a struct whose type matches what subscribers expect.
    // Must be called from the main thread only.
    void Publish(EventID event, const void *eventData) const;

    // Remove all subscribers for all event types
    void Clear();

private:
    struct Subscriber {
        EventCallback callback = nullptr;
        void *userData = nullptr;
    };

    struct EventSlot {
        Subscriber subscribers[MAX_SUBSCRIBERS];
        uint32_t count = 0;
    };

    EventSlot m_slots[MAX_EVENT_TYPES] = {};
};

// Event ID helper
// Usage: constexpr EventId k_event_on_collision = EVENT_ID(1);
// Keep IDs unique across your codebase — use an enum or central header.
#define EVENT_ID(n) static_cast<EventID>(n)