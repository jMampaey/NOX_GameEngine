#pragma once

#include "i_scene.hpp"

// In a folder of its own, with another file that includes it by name: only
// builds if nox_add_game() finds sources and headers in every folder of src/
bool HasMarker(IScene& scene, int32_t value);