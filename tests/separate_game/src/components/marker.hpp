#pragma once

#include "reflection.hpp"

// Only registered if nox_add_game() generated the include for it
struct Marker {
    int32_t value = 0;
};
NOX_COMPONENT(Marker, "separate_game.Marker", value)