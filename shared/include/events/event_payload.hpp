#pragma once

#include <cstdint>

/// @file
/// The largest payload a queued event can carry.
///
/// Lives in its own header so event definitions (asset_events.hpp) can
/// static_assert against it without pulling in event_queue.hpp, and with it
/// `<Windows.h>`, into every module.

/// Largest payload, in bytes, that an EventQueue slot can hold.
constexpr uint32_t EVENT_QUEUE_MAX_PAYLOAD = 256;