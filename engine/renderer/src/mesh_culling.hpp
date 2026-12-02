#pragma once

#include "culling_stats.hpp"
#include "frustum.hpp"

// -- Mesh culling (Frustum culling, step 2) ---------------------------------
// The renderer's per-draw culling decision and its counters, without D3D12,
// so engine.tests checks them without a GPU (test_mesh_culling.cpp).
//
// D3D12Renderer: BeginFrame -> BeginFrame(), BeginView -> ResetView(),
// SetCamera -> SetViewProj(), DrawMesh -> ShouldDraw().

namespace nox::render {

    class MeshCuller {
    public:
        /// On by default. With culling off every mesh is drawn (and counted).
        void SetEnabled(const bool enabled) { m_enabled = enabled; }
        bool Enabled() const { return m_enabled; }

        /// Closes the previous frame's counts (LastFrame) and starts new ones.
        void BeginFrame() {
            m_last    = m_current;
            m_current = {};
            m_hasLast = true;
            ResetView();
        }

        /// A new view: no frustum until SetViewProj, so nothing is culled
        /// with the previous view's camera.
        void ResetView() { m_frustum = Frustum{}; }

        /// The open view's camera (row-major view * projection).
        void SetViewProj(const mat4& viewProj) { m_frustum = Frustum::FromViewProj(viewProj); }

        /// Whether a mesh with object-space bounds @p boundsMin..@p boundsMax
        /// under @p world is drawn, and counts the decision.
        bool ShouldDraw(const vec3& boundsMin, const vec3& boundsMax, const mat4& world) {
            ++m_current.submitted;
            const bool draw = !m_enabled || m_frustum.IntersectsBox(boundsMin, boundsMax, world);
            if (draw) ++m_current.drawn;
            else ++m_current.culled;
            return draw;
        }

        /// The last finished frame; false before the first BeginFrame.
        bool LastFrame(CullingStats* out) const {
            if (out) *out = m_hasLast ? m_last : CullingStats{};
            return m_hasLast;
        }

        /// The frame in progress, so far.
        const CullingStats& CurrentFrame() const { return m_current; }

    private:
        Frustum      m_frustum;
        CullingStats m_current;
        CullingStats m_last;
        bool         m_enabled = true;
        bool         m_hasLast = false;
    };

} // namespace nox::render