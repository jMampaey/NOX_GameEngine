#pragma once

#include "../native_component.hpp"
#include "types.hpp"

// ── nox.DebugShowcase ──────────────────────────────────────────────────────
// Marks the entity game.dll centres its debug-draw demo on in Play mode. No
// reflected fields. Not an empty struct: the registry's AddComponent returns a
// reference, which EnTT doesn't provide for empty (tag) types.

struct DebugShowcaseComponent {
    bool enabled = true;
};

NOX_ENGINE_TAG_COMPONENT(DebugShowcaseComponent, "nox.DebugShowcase", 60)
NOX_META(DebugShowcaseComponent) {
    r.Icon("bug");
}