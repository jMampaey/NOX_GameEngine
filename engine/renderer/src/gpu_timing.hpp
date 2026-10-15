#pragma once

#include "render_passes.hpp"

#include <cstdint>

// -- GPU pass timing (Lighting, step 7) ---------------------------------------
// The arithmetic behind IRenderer::GetPassTimings, with no D3D12, so
// engine.tests checks it without a GPU (test_gpu_timing in test_gpu_constants.cpp).
//
// While recording, the renderer writes a timestamp each time a view's pass
// changes ("marks"): BeginView marks Scene, the tonemap marks Tonemap, an
// overlay marks its kind, EndView marks the end. Each mark's pass ran until the
// next mark, so a pass's time is the sum of those intervals. Marks of one view
// are on one command list, so their timestamps are in order; an end mark keeps
// the gap between two views out of every pass.

namespace nox::render {

    /// The mark EndView writes: no pass runs after it.
    inline constexpr uint32_t kPassMarkEnd = 0xFFFFFFFFu;

    /// Timestamps per frame for pass marks (two views with every overlay use
    /// about 12). Past it, a view keeps timing into the pass it was in.
    inline constexpr uint32_t kMaxPassMarks = 64;

    /// Whether another mark fits: a pass mark must leave room for its view's
    /// end mark, so a full frame never runs one view into the next.
    constexpr bool PassMarkFits(const uint32_t used, const uint32_t mark) {
        return mark == kPassMarkEnd ? used < kMaxPassMarks : used + 1 < kMaxPassMarks;
    }

    /// Adds each mark's interval to its pass, in milliseconds.
    /// @param marks     RenderPass values or kPassMarkEnd, in recording order.
    /// @param ticks     The timestamp of each mark.
    /// @param count     Number of marks.
    /// @param frequency Timestamp ticks per second (0: nothing is added).
    /// @param outMs     kRenderPassCount values, added to (not cleared).
    /// Intervals that run backwards (an unordered or garbage timestamp) and
    /// marks with an unknown pass are skipped.
    inline void SumPassTimes(const uint32_t* marks, const uint64_t* ticks, const uint32_t count,
                             const uint64_t frequency, float* outMs) {
        if (!marks || !ticks || !outMs || frequency == 0) return;
        const double toMs = 1000.0 / static_cast<double>(frequency);
        for (uint32_t i = 0; i + 1 < count; ++i) {
            if (marks[i] >= kRenderPassCount) continue; // an end mark: nothing runs until the next view
            if (ticks[i + 1] < ticks[i]) continue;
            outMs[marks[i]] += static_cast<float>(static_cast<double>(ticks[i + 1] - ticks[i]) * toMs);
        }
    }

    /// Averages per-frame pass times over the last kWindow frames, so the
    /// Performance panel shows steady numbers.
    class PassTimingAverager {
    public:
        static constexpr uint32_t kWindow = 30;

        /// One frame's times: kRenderPassCount pass values and the whole frame.
        void Add(const float* passMs, const float frameMs) {
            if (!passMs) return;
            Sample& slot = m_samples[m_next];
            for (uint32_t p = 0; p < kRenderPassCount; ++p) slot.ms[p] = passMs[p];
            slot.frameMs = frameMs;
            m_next       = (m_next + 1) % kWindow;
            if (m_count < kWindow) ++m_count;
        }

        /// The average of the frames added so far (at most the last kWindow).
        [[nodiscard]] PassTimings Average() const {
            PassTimings out;
            out.frames = m_count;
            if (m_count == 0) return out;
            for (uint32_t i = 0; i < m_count; ++i) {
                for (uint32_t p = 0; p < kRenderPassCount; ++p) out.ms[p] += m_samples[i].ms[p];
                out.frameMs += m_samples[i].frameMs;
            }
            const float scale = 1.f / static_cast<float>(m_count);
            for (float& value : out.ms) value *= scale;
            out.frameMs *= scale;
            return out;
        }

        void Reset() {
            m_count = 0;
            m_next  = 0;
        }

    private:
        struct Sample {
            float ms[kRenderPassCount] = {};
            float frameMs              = 0.f;
        };
        Sample   m_samples[kWindow];
        uint32_t m_count = 0;
        uint32_t m_next  = 0;
    };

} // namespace nox::render