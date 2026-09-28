#pragma once

#include <cstdint>

// ── event_payload.hpp ──────────────────────────────────────────────────────
// Largest payload a queued event can carry. Lives in its own header so event
// definitions (asset_events.hpp) can static_assert against it without pulling
// in event_queue.hpp — and with it <Windows.h> — into every module.

constexpr uint32_t EVENT_QUEUE_MAX_PAYLOAD = 256;
