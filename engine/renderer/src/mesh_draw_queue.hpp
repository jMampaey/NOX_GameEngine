#pragma once

#include "types.hpp"

#include <cstdint>
#include <vector>

// ── Mesh draw queue (roadmap: Depth prepass, step 1; Shadows, step 3) ──────
// DrawMesh no longer records a draw straight into the view's command list.
// It culls, writes the draw's constants into the upload ring (as before) and
// queues one MeshDrawItem here. At the end of the view's scene phase (the
// first overlay, or EndView) the renderer records the queue: the shadow pass
// (each cascade draws the items with its bit set), then with the depth
// prepass a depth pass and a shading pass, without it one pass. The camera
// passes draw only the visible items.
//
// Plain CPU data, no D3D12: GPU addresses are kept as uint64_t
// (D3D12_GPU_VIRTUAL_ADDRESS is a uint64_t), so engine.tests can test it.
//
// Every item carries the frame constants and point lights it was submitted
// with: SetCamera, SetLighting and SetViewMode may change them between two
// DrawMesh calls of one view, and each draw must keep the ones it saw.

namespace nox::render {

    struct MeshDrawItem {
        MeshHandle mesh           = INVALID_MESH;
        uint32_t   firstIndex     = 0;
        uint32_t   indexCount     = 0;
        uint64_t   frameConstants = 0; // b0
        uint64_t   pointLights    = 0; // t5
        uint64_t   drawConstants  = 0; // b1
        // The material as DrawMesh received it: its texture handles (resolved
        // to an SRV, or the slot's default, when the item is recorded) and its
        // alpha mode (picks the pipeline). The factors are in drawConstants.
        Material   material;
        // Shadows (step 3): whether the camera sees the mesh (drawn by the
        // depth and shading passes), and the cascades it casts into (bit i:
        // cascade i, drawn by the shadow pass). A shadow-only item is not
        // visible and has at least one bit.
        bool       visible        = true;
        uint32_t   shadowCascades = 0;
    };

    /// What DrawMesh does with a mesh.
    enum class DrawQueueing : uint32_t {
        Skip,       ///< Neither the camera nor any cascade sees it: nothing is written or queued.
        Visible,    ///< The camera sees it: queued for every pass (and the shadow pass if it casts).
        ShadowOnly, ///< Outside the camera but casting into a cascade: queued for the shadow pass only.
    };

    /// Decides what DrawMesh does with a mesh.
    /// @param visible     The camera's frustum test (with culling off: always true).
    /// @param casterMask  The cascades it may cast into (CascadeCasterMask), 0 when
    ///                    it doesn't cast or the view has no shadows.
    inline DrawQueueing ClassifyDraw(const bool visible, const uint32_t casterMask) {
        if (visible) return DrawQueueing::Visible;
        return casterMask != 0 ? DrawQueueing::ShadowOnly : DrawQueueing::Skip;
    }

    class MeshDrawQueue {
    public:
        /// Starts a view: drops whatever an earlier view left (a view that
        /// was never ended records nothing).
        void Clear() {
            m_items.clear();
            m_shadowCascades = 0;
        }

        /// Queues one draw, in submit order. False (and nothing queued) for
        /// an item no recording could draw: no mesh, no indices, a missing
        /// constants address, or neither visible nor casting.
        bool Push(const MeshDrawItem& item) {
            if (item.mesh == INVALID_MESH || item.indexCount == 0) return false;
            if (item.frameConstants == 0 || item.pointLights == 0 || item.drawConstants == 0) return false;
            if (!item.visible && item.shadowCascades == 0) return false;
            m_items.push_back(item);
            m_shadowCascades |= item.shadowCascades;
            return true;
        }

        [[nodiscard]] const MeshDrawItem* Items() const { return m_items.data(); }
        [[nodiscard]] uint32_t Count() const { return static_cast<uint32_t>(m_items.size()); }
        [[nodiscard]] bool Empty() const { return m_items.empty(); }

        /// The cascades at least one queued item casts into (bit i: cascade i).
        [[nodiscard]] uint32_t ShadowCascades() const { return m_shadowCascades; }

        /// How many queued items the camera sees (the depth and shading passes draw these).
        [[nodiscard]] uint32_t VisibleCount() const {
            uint32_t n = 0;
            for (const MeshDrawItem& item : m_items)
                if (item.visible) ++n;
            return n;
        }

        /// How many queued items cascade @p cascade draws.
        [[nodiscard]] uint32_t CasterCount(const uint32_t cascade) const {
            if (cascade >= 32) return 0;
            uint32_t n = 0;
            for (const MeshDrawItem& item : m_items)
                if (item.shadowCascades & (1u << cascade)) ++n;
            return n;
        }

    private:
        // Kept between views and frames: after the first frames no draw allocates
        std::vector<MeshDrawItem> m_items;
        uint32_t                  m_shadowCascades = 0;
    };

} // namespace nox::render