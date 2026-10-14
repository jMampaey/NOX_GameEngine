#include "upload_ring.hpp"

namespace nox::render {

    bool UploadRing::Attach(void* cpuBase, const uint64_t gpuBase, const uint64_t capacity) {
        Detach();
        if (!cpuBase || capacity == 0 || (gpuBase % kConstantAlignment) != 0) return false;
        m_cpuBase  = static_cast<uint8_t*>(cpuBase);
        m_gpuBase  = gpuBase;
        m_capacity = capacity;
        return true;
    }

    void UploadRing::Detach() {
        m_cpuBase  = nullptr;
        m_gpuBase  = 0;
        m_capacity = 0;
        m_used     = 0;
        m_failed   = 0;
    }

    RingAllocation UploadRing::Allocate(const uint64_t size, const uint64_t alignment) {
        const bool powerOfTwo = alignment != 0 && (alignment & (alignment - 1)) == 0;
        if (!m_cpuBase || size == 0 || !powerOfTwo) {
            ++m_failed;
            return {};
        }

        // Written so nothing can wrap around: aligned <= capacity is checked
        // before capacity - aligned is used
        const uint64_t aligned = (m_used + alignment - 1) & ~(alignment - 1);
        if (aligned < m_used || aligned > m_capacity || size > m_capacity - aligned) {
            ++m_failed;
            return {};
        }

        m_used = aligned + size;

        RingAllocation a;
        a.cpu    = m_cpuBase + aligned;
        a.gpu    = m_gpuBase + aligned;
        a.offset = aligned;
        a.size   = size;
        return a;
    }

    void UploadRing::Reset() {
        m_used   = 0;
        m_failed = 0;
    }

} // namespace nox::render