#pragma once
#pragma warning(disable: 4201) // nameless struct/union — used for vec swizzle aliases
#include <cstdint>

// ── Primitive types ────────────────────────────────────────────────────────

using EntityID = uint32_t;
constexpr auto INVALID_ENTITY = UINT32_MAX;

enum class ErrorCode : uint32_t {
    ok = 0,
    unknown = 1,
    invalid_arg = 2,
    not_found = 3,
    out_of_memory = 4
};

// ── Mesh types ─────────────────────────────────────────────────────────────
// Opaque handle returned by IRenderer::UploadMesh.
// UINT32_MAX means invalid/unloaded.

using MeshHandle = uint32_t;
constexpr auto INVALID_MESH = UINT32_MAX;

// Vertex layout: position + normal + packed RGBA color.
// Matches the input layout declared in the D3D12 PSO.
struct Vertex {
    float position[3]; // object-space XYZ
    float normal[3]; // object-space normal
    uint32_t colour; // RGBA8 packed — use PackRGBA() from math.hpp
};

// ── Math types ─────────────────────────────────────────────────────────────
// Plain POD structs — safe to pass across DLL boundaries.

struct vec2 {
    union {
        struct {
            float x, y;
        };

        struct {
            float u, v;
        };
    };

    vec2() : x(0.f), y(0.f) {}
    vec2(const float x, const float y) : x(x), y(y) {}

    vec2 operator+(const vec2& o) const { return {x + o.x, y + o.y}; }
    vec2 operator-(const vec2& o) const { return {x - o.x, y - o.y}; }
    vec2 operator*(const float s) const { return {x * s, y * s}; }
    vec2 operator/(const float s) const { return {x / s, y / s}; }

    vec2& operator+=(const vec2& o) {
        x += o.x;
        y += o.y;
        return *this;
    }

    vec2& operator-=(const vec2& o) {
        x -= o.x;
        y -= o.y;
        return *this;
    }

    vec2& operator*=(const float s) {
        x *= s;
        y *= s;
        return *this;
    }

    vec2& operator/=(const float s) {
        x /= s;
        y /= s;
        return *this;
    }

    bool operator==(const vec2& o) const { return x == o.x && y == o.y; }
    bool operator!=(const vec2& o) const { return !(*this == o); }
};

inline vec2 operator*(const float s, const vec2& v) { return v * s; }

struct vec3 {
    union {
        struct {
            float x, y, z;
        };

        struct {
            float r, g, b;
        };
    };

    vec3() : x(0.f), y(0.f), z(0.f) {}
    vec3(const float x, const float y, const float z) : x(x), y(y), z(z) {}

    vec3 operator+(const vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    vec3 operator-(const vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    vec3 operator*(const float s) const { return {x * s, y * s, z * s}; }
    vec3 operator/(const float s) const { return {x / s, y / s, z / s}; }
    vec3 operator-() const { return {-x, -y, -z}; }

    vec3& operator+=(const vec3& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }

    vec3& operator-=(const vec3& o) {
        x -= o.x;
        y -= o.y;
        z -= o.z;
        return *this;
    }

    vec3& operator*=(const float s) {
        x *= s;
        y *= s;
        z *= s;
        return *this;
    }

    vec3& operator/=(const float s) {
        x /= s;
        y /= s;
        z /= s;
        return *this;
    }

    bool operator==(const vec3& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator!=(const vec3& o) const { return !(*this == o); }
};

inline vec3 operator*(const float s, const vec3& v) { return v * s; }

struct vec4 {
    union {
        struct {
            float x, y, z, w;
        };

        struct {
            float r, g, b, a;
        };
    };

    vec4() : x(0.f), y(0.f), z(0.f), w(0.f) {}
    vec4(const float x, const float y, const float z, const float w) : x(x), y(y), z(z), w(w) {}

    vec4 operator+(const vec4& o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
    vec4 operator-(const vec4& o) const { return {x - o.x, y - o.y, z - o.z, w - o.w}; }
    vec4 operator*(const float s) const { return {x * s, y * s, z * s, w * s}; }
    vec4 operator/(const float s) const { return {x / s, y / s, z / s, w / s}; }
    vec4 operator-() const { return {-x, -y, -z, -w}; }

    vec4& operator+=(const vec4& o) {
        x += o.x;
        y += o.y;
        z += o.z;
        w += o.w;
        return *this;
    }

    vec4& operator-=(const vec4& o) {
        x -= o.x;
        y -= o.y;
        z -= o.z;
        w -= o.w;
        return *this;
    }

    vec4& operator*=(const float s) {
        x *= s;
        y *= s;
        z *= s;
        w *= s;
        return *this;
    }

    vec4& operator/=(const float s) {
        x /= s;
        y /= s;
        z /= s;
        w /= s;
        return *this;
    }

    bool operator==(const vec4& o) const { return x == o.x && y == o.y && z == o.z && w == o.w; }
    bool operator!=(const vec4& o) const { return !(*this == o); }
};

inline vec4 operator*(const float s, const vec4& v) { return v * s; }

struct mat4 {
    float m[4][4];

    bool operator==(const mat4& o) const {
        for (auto r = 0; r < 4; ++r) for (auto c = 0; c < 4; ++c) if (m[r][c] != o.m[r][c]) return false;
        return true;
    }

    bool operator!=(const mat4& o) const { return !(*this == o); }
};
