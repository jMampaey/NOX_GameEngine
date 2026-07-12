#include "../../../../shared/include/event_bus.hpp"
#include "cassert"
#include <cstring>

EventBus::EventBus() {
    // Zero-initialize all slots - memset is safe here since EventSlot contains only
    // POD types and raw pointers
    memset(m_slots, 0, sizeof(m_slots));
}

bool EventBus::Subscribe(const EventID event, const EventCallback callback, void* userData) {
    assert(event < MAX_EVENT_TYPES && "EventID exceeds MAX_EVENT_TYPES");
    assert(callback != nullptr && "Cannot subscribe a null callback");

    auto& [subscribers, count] = m_slots[event];

    assert(count < MAX_SUBSCRIBERS && "Subscriber limit reached for this event type");
    if (count >= MAX_SUBSCRIBERS) return false;

    subscribers[count++] = {callback, userData};
    return true;
}

void EventBus::Unsubscribe(const EventID event, const EventCallback callback) {
    assert(event < MAX_EVENT_TYPES && "EventID exceeds MAX_EVENT_TYPES");

    auto& [subscribers, count] = m_slots[event];

    for (uint32_t i = 0; i < count; ++i)
    {
        if (subscribers[i].callback != callback) continue;

        // Swap with the last subscriber and shrink the count -
        // order of subscription doesn't matter so this avoids a shift
        subscribers[i] = subscribers[--count];
        subscribers[count] = {};
        return;
    }
}

void EventBus::Publish(const EventID event, const void* eventData) const {
    assert(event < MAX_EVENT_TYPES && "EventID exceeds MAX_EVENT_TYPES");

    const auto& [subscribers, count] = m_slots[event];
    for (uint32_t i = 0; i < count; ++i)
        subscribers[i].callback(eventData, subscribers[i].userData);
}

void EventBus::Clear() {
    memset(m_slots, 0, sizeof(m_slots));
}
