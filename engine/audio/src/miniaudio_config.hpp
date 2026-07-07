#pragma once

// ── Miniaudio configuration ────────────────────────────────────────────────
// Include this header in exactly ONE .cpp file with MINIAUDIO_IMPLEMENTATION
// defined to get the implementation, and in all other files without it to
// get declarations only.
//
// Usage in audio_module.cpp (one translation unit only):
//   #define MINIAUDIO_IMPLEMENTATION
//   #include "miniaudio_config.hpp"
//
// Usage everywhere else:
//   #include "miniaudio_config.hpp"

// Disable formats we don't need to reduce compile time (optional)
// #define MA_NO_FLAC
// #define MA_NO_MP3

// Use miniaudio's built-in 3D spatialization
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS  // uncomment to limit backends
// #define MA_ENABLE_WASAPI               // Windows WASAPI only

#include <miniaudio.h>