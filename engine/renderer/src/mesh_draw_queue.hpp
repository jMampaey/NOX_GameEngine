#pragma once

#include "types.hpp"

#include <cstdint>
#include <vector>

// ── Mesh draw queue (roadmap: Depth prepass, step 1) ───────────────────────
// DrawMesh no longer records a draw straight into the view's command list.
// It culls, writes the draw's constants into the upload ring (as before) and
// queues one MeshDrawItem here. At the end of the view's scene phase (the
// first overlay, or EndView) the renderer records the queue: once today, and
// with the depth prepass twice (depth, then shading) from the same items.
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
    };

    class MeshDrawQueue {
    public:
        /// Starts a view: drops whatever an earlier view left (a view that
        /// was never ended records nothing).
        void Clear() { m_items.clear(); }

        /// Queues one draw, in submit order. False (and nothing queued) for
        /// an item no recording could draw: no mesh, no indices, or a missing
        /// constants address.
        bool Push(const MeshDrawItem& item) {
            if (item.mesh == INVALID_MESH || item.indexCount == 0) return false;
            if (item.frameConstants == 0 || item.pointLights == 0 || item.drawConstants == 0) return false;
            m_items.push_back(item);
            return true;
        }

        [[nodiscard]] const MeshDrawItem* Items() const { return m_items.data(); }
        [[nodiscard]] uint32_t Count() const { return static_cast<uint32_t>(m_items.size()); }
        [[nodiscard]] bool Empty() const { return m_items.empty(); }

    private:
        // Kept between views and frames: after the first frames no draw allocates
        std::vector<MeshDrawItem> m_items;
    };

} // namespace nox::render