#pragma once

#include "types.hpp"

// -- Frustum (Frustum culling) ----------------------------------------------
// The six planes of a view-projection matrix, and conservative tests of a
// sphere and of an oriented box against them. Used by light culling (point
// light spheres) and by DrawMesh (mesh bounds under the world matrix).
// Pure CPU code with no D3D12, so engine.tests checks it without a GPU
// (test_frustum.cpp).
//
// Conservative means: a shape that is visible always passes, and a shape
// near a frustum corner (outside, but not wholly behind any single plane)
// may pass too. Culling never hides something that should be drawn.

namespace nox::render {

    /// A plane `dot(normal, p) + distance >= 0` on the inside, with a unit normal.
    struct FrustumPlane {
        vec3  normal   = {0.f, 0.f, 0.f};
        float distance = 0.f;
        bool  valid    = false; ///< False for a degenerate plane (it culls nothing).
    };

    /// The view frustum of one camera, in world space.
    class Frustum {
    public:
        /// Order of the planes in Planes().
        enum PlaneIndex { Left = 0, Right, Bottom, Top, Near, Far, PlaneCount };

        /// A frustum that culls nothing (every plane degenerate).
        Frustum() = default;

        /// Extracts the planes of @p viewProj (row-major, row vectors,
        /// D3D depth 0..1), Gribb/Hartmann. A matrix that gives a zero-length
        /// or non-finite plane leaves that plane out: it culls nothing.
        static Frustum FromViewProj(const mat4& viewProj);

        /// Whether a sphere touches the frustum. A non-finite centre or radius
        /// counts as inside (never cull what can't be judged).
        bool IntersectsSphere(const vec3& center, float radius) const;

        /// Whether a box touches the frustum: the axis-aligned box
        /// @p localMin..@p localMax in object space, under @p world (row-major,
        /// row vectors, p' = p * world). Exact for rotation, scale and shear;
        /// conservative near corners. Inverted bounds (min > max) are treated
        /// as their absolute size. Non-finite input counts as inside.
        bool IntersectsBox(const vec3& localMin, const vec3& localMax, const mat4& world) const;

        /// The six planes, indexed by PlaneIndex.
        const FrustumPlane* Planes() const { return m_planes; }

    private:
        FrustumPlane m_planes[PlaneCount];
    };

} // namespace nox::render