#pragma once

#include <cstdint>

/// @file
/// EventBus: synchronous, main-thread publish/subscribe.

/// Maximum number of distinct event types the bus can handle.
static constexpr size_t MAX_EVENT_TYPES = 64;

/// Maximum number of subscribers per event type.
static constexpr size_t MAX_SUBSCRIBERS = 16;

/// Subscriber callback. A plain function pointer: no std::function, no heap allocation.
/// @param eventData The payload passed to EventBus::Publish.
/// @param userData  The pointer passed to EventBus::Subscribe.
using EventCallback = void(*)(const void *eventData, void *userData);

/// Identifies an event type. Create IDs with #EVENT_ID.
using EventID = uint32_t;

/// Synchronous publish/subscribe for engine-wide events.
///
/// Events are identified by EventID, and each one has a payload struct that
/// publisher and subscribers agree on (see asset_events.hpp for an example).
/// Storage is fixed: no heap allocation.
///
/// ## Threading
/// EventBus is **not** thread-safe. Subscribe(), Unsubscribe(), Publish() and
/// Clear() must all be called from the main thread.
///
/// Background threads that need to fire events enqueue them into a
/// thread-safe intermediary (an EventQueue, or the AssetWatcher's own queue)
/// that is flushed onto the bus on the main thread at the top of each frame.
/// That avoids holding a lock while dispatching, which would risk deadlock if
/// a subscriber subscribes or unsubscribes during a callback.
class EventBus {
public:
    /// Creates an empty bus.
    EventBus();

    /// Registers a callback for an event type. Main thread only.
    /// @param event    Event type to listen to.
    /// @param callback Function to call on Publish().
    /// @param userData Passed back to the callback on dispatch; typically the
    ///                 owning system, so the callback can reach it.
    /// @return False if the callback could not be registered.
    bool Subscribe(EventID event, EventCallback callback, void *userData = nullptr);

    /// Removes a callback from an event type. Main thread only.
    /// @param event    Event type.
    /// @param callback Function to remove.
    void Unsubscribe(EventID event, EventCallback callback);

    /// Fires an event: calls every subscriber synchronously, in registration order. Main thread only.
    /// @param event     Event type.
    /// @param eventData Payload; must point to the struct type that subscribers expect.
    void Publish(EventID event, const void *eventData) const;

    /// Removes all subscribers for all event types.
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

/// Creates an EventID from a number.
///
/// Keep IDs unique across the codebase; allocate them in a central header per
/// area (see the ranges in asset_events.hpp).
/// @code
/// constexpr auto EVENT_ON_COLLISION = EVENT_ID(32);
/// @endcode
/// @param n The numeric ID.
#define EVENT_ID(n) static_cast<EventID>(n)