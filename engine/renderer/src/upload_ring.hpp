#pragma once

#include <cstdint>
#include <cstring>

// ── Upload ring ────────────────────────────────────────────────────────────
// Bump allocator over one persistently mapped UPLOAD buffer. The renderer
// keeps one per frame in flight; together they form the ring. Each frame
// resets its own one in BeginFrame, which is safe because EndFrame already
// waited on that frame's fence: the GPU has finished reading everything
// written there two frames ago.
//
// No D3D12 here: the buffer's CPU pointer and GPU virtual address are
// passed in by the renderer, so the offset arithmetic is tested in
// engine.tests without a GPU (like debug_text).

namespace nox::render {

    /// One block handed out by UploadRing::Allocate.
    struct RingAllocation {
        void*    cpu    = nullptr; ///< Where to write; null when the allocation failed
        uint64_t gpu    = 0;       ///< GPU virtual address of the same bytes
        uint64_t offset = 0;       ///< Offset from the start of the buffer
        uint64_t size   = 0;       ///< Bytes requested

        [[nodiscard]] bool IsValid() const { return cpu != nullptr; }
    };

    class UploadRing {
    public:
        /// D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT: a CBV must start on 256 bytes.
        static constexpr uint64_t kConstantAlignment = 256;

        /// Uses @p capacity bytes at @p cpuBase / @p gpuBase. The GPU base must
        /// be 256-byte aligned (buffers are 64 KB aligned, so it always is).
        /// @return False (and stays detached) for a null base, zero capacity or a misaligned GPU base.
        bool Attach(void* cpuBase, uint64_t gpuBase, uint64_t capacity);
        void Detach();

        /// Reserves @p size bytes at the next multiple of @p alignment.
        /// @param alignment A power of two.
        /// @return An invalid allocation when detached, for size 0, for a bad
        ///         alignment or when the rest of the buffer is too small
        ///         (counted in FailedCount(), nothing is reserved).
        RingAllocation Allocate(uint64_t size, uint64_t alignment = kConstantAlignment);

        /// Allocates sizeof(T) bytes (256-aligned) and copies @p value there.
        template <typename T>
        RingAllocation Push(const T& value) {
            const RingAllocation a = Allocate(sizeof(T));
            if (a.IsValid()) std::memcpy(a.cpu, &value, sizeof(T));
            return a;
        }

        /// Starts the frame over: everything is free, the failure count is 0.
        void Reset();

        [[nodiscard]] bool     IsAttached() const { return m_cpuBase != nullptr; }
        [[nodiscard]] uint64_t Used() const { return m_used; }
        [[nodiscard]] uint64_t Capacity() const { return m_capacity; }
        [[nodiscard]] uint32_t FailedCount() const { return m_failed; }

    private:
        uint8_t* m_cpuBase  = nullptr;
        uint64_t m_gpuBase  = 0;
        uint64_t m_capacity = 0;
        uint64_t m_used     = 0;
        uint32_t m_failed   = 0;
    };

} // namespace nox::render