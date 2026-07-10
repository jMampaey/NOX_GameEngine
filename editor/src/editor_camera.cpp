#include "editor_camera.hpp"
#include <cmath>
#include <cstdio>

static constexpr float kDegToRad = 3.14159265f / 180.f;

void EditorCamera::Update(IPlatform* platform, const float deltaTime, const bool active) {
    if (!platform) return;

    const auto [mouseX, mouseY] = platform->GetMousePosition();

    if (!active) {
        m_lastMouseX = mouseX;
        m_lastMouseY = mouseY;
        m_firstFrame = true;

        // Debug print on space — edge triggered so it fires once per press
        const bool spaceDown = platform->IsKeyDown(KeyCode::Space);
        if (spaceDown && !m_spaceWasDown) {
            printf("=== EditorCamera ===\n");
            printf("  Position : (%.3f, %.3f, %.3f)\n", position.x, position.y, position.z);
            printf("  Yaw      : %.2f deg\n", yaw);
            printf("  Pitch    : %.2f deg\n", pitch);
            printf("  Speed    : %.2f (fast: %.2f)\n", moveSpeed, fastSpeed);
            printf("  Mouse    : (%d, %d)\n", mouseX, mouseY);
            printf("====================\n");
        }
        m_spaceWasDown = spaceDown;
        return;
    }

    // ── Mouse look ─────────────────────────────────────────────────────────
    if (!m_firstFrame) {
        const auto dx = static_cast<float>(mouseX - m_lastMouseX);
        const auto dy = static_cast<float>(mouseY - m_lastMouseY);

        yaw += dx * mouseSensitivity;
        pitch += dy * mouseSensitivity; // mouse down = look down

        // Clamp pitch so the camera doesn't flip
        if (pitch > 89.f) pitch = 89.f;
        if (pitch < -89.f) pitch = -89.f;
    }
    m_firstFrame = false;
    m_lastMouseX = mouseX;
    m_lastMouseY = mouseY;

    // ── Build forward/right/up vectors from yaw+pitch ──────────────────────
    const float yawRad = yaw * kDegToRad;
    const float pitchRad = pitch * kDegToRad;

    const float cosPitch = cosf(pitchRad);
    const float sinPitch = sinf(pitchRad);
    const float cosYaw = cosf(yawRad);
    const float sinYaw = sinf(yawRad);

    // Forward vector (must match GetViewMatrix — looking down -Z)
    const vec3 forward = {sinYaw * cosPitch, -sinPitch, -cosYaw * cosPitch};

    // Right vector (forward × worldUp, matches GetViewMatrix)
    const vec3 right = {
        forward.y * 0.f - forward.z * 1.f, forward.z * 0.f - forward.x * 0.f, forward.x * 1.f - forward.y * 0.f
    };

    const vec3 up = {0.f, 1.f, 0.f};

    // ── Keyboard movement ──────────────────────────────────────────────────
    const float speed = platform->IsKeyDown(KeyCode::Shift) ? fastSpeed : moveSpeed;
    const float step = speed * deltaTime;

    if (platform->IsKeyDown(KeyCode::W)) position = position + forward * step;
    if (platform->IsKeyDown(KeyCode::S)) position = position - forward * step;
    if (platform->IsKeyDown(KeyCode::D)) position = position + right * step;
    if (platform->IsKeyDown(KeyCode::A)) position = position - right * step;
    if (platform->IsKeyDown(KeyCode::E)) position = position + up * step;
    if (platform->IsKeyDown(KeyCode::Q)) position = position - up * step;
}

mat4 EditorCamera::GetViewMatrix() const {
    const float yawRad = yaw * kDegToRad;
    const float pitchRad = pitch * kDegToRad;

    const float cosPitch = cosf(pitchRad);
    const float sinPitch = sinf(pitchRad);
    const float cosYaw = cosf(yawRad);
    const float sinYaw = sinf(yawRad);

    // Forward = direction the camera looks (looking down -Z by default)
    const vec3 f = {
        sinYaw * cosPitch, // X
        -sinPitch, // Y
        -cosYaw * cosPitch // Z  (negated: camera looks down -Z)
    };

    // World up is always (0,1,0) — Y is up
    const vec3 worldUp = {0.f, 1.f, 0.f};

    // Right = forward × worldUp (gives +X when yaw=0, looking down -Z, Y-up)
    vec3 r = {f.y * worldUp.z - f.z * worldUp.y, f.z * worldUp.x - f.x * worldUp.z, f.x * worldUp.y - f.y * worldUp.x};
    // Normalize right
    const float rLen = sqrtf(r.x * r.x + r.y * r.y + r.z * r.z);
    if (rLen > 1e-6f) {
        r.x /= rLen;
        r.y /= rLen;
        r.z /= rLen;
    }

    // True up = right × forward
    const vec3 u = {r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x};

    // Row-major view matrix for D3D (vec * mat convention):
    //   columns 0-2 are the basis vectors (r, u, f) in world space
    //   row 3 is the negated dot of camera position with each basis vector
    mat4 view = {};
    view.m[0][0] = r.x;
    view.m[0][1] = u.x;
    view.m[0][2] = f.x;
    view.m[0][3] = 0.f;
    view.m[1][0] = r.y;
    view.m[1][1] = u.y;
    view.m[1][2] = f.y;
    view.m[1][3] = 0.f;
    view.m[2][0] = r.z;
    view.m[2][1] = u.z;
    view.m[2][2] = f.z;
    view.m[2][3] = 0.f;
    view.m[3][0] = -(r.x * position.x + r.y * position.y + r.z * position.z);
    view.m[3][1] = -(u.x * position.x + u.y * position.y + u.z * position.z);
    view.m[3][2] = -(f.x * position.x + f.y * position.y + f.z * position.z);
    view.m[3][3] = 1.f;

    return view;
}

mat4 EditorCamera::GetProjMatrix(const float aspectRatio, const float fovYDeg, const float nearPlane,
                                 const float farPlane) {
    // Row-major perspective matrix for D3D12 (depth range [0,1]).
    // In HLSL we do mul(vec, mat) so the matrix is row-major in memory.
    // This is the transpose of the standard column-major D3D projection.
    const float fovY = fovYDeg * kDegToRad;
    const float yScale = 1.f / tanf(fovY * 0.5f);
    const float xScale = yScale / aspectRatio;
    const float zn = nearPlane;
    const float zf = farPlane;

    // Standard column-major D3D12 LH perspective (depth [0,1]):
    //  [xScale,      0,             0,  0]
    //  [0,      yScale,             0,  0]
    //  [0,           0,    zf/(zf-zn),  1]
    //  [0,           0, -zn*zf/(zf-zn), 0]
    //
    // Transposed for row-major storage (vec * mat):
    mat4 proj = {};
    proj.m[0][0] = xScale;
    proj.m[1][1] = yScale;
    proj.m[2][2] = zf / (zf - zn);
    proj.m[3][2] = -zn * zf / (zf - zn);
    proj.m[2][3] = 1.f;
    proj.m[3][3] = 0.f;

    return proj;
}
