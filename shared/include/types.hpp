#pragma once

#include <cstdint>

// Primitive types

using entityID = uint32_t;
constexpr entityID invalidEntity = 0;

enum class ErrorCode : uint32_t {
    ok = 0,
    unknown = 1,
    invalid_arg = 2,
    not_found = 3,
    out_of_memory = 4
};

// Math types
// Plain POD structs - safe to pass across DLL boundaries.
// No operator overloads here; add a math utility header later

struct vec2 {float x,y;};
struct vec3 {float x,y,z;};
struct vec4 {float x,y,z,w;};

struct mat4 {
    float m[4][4];
};