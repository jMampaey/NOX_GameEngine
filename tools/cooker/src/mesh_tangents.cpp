#include "mesh_tangents.hpp"

#include <mikktspace.h>

#include <cmath>
#include <cstring>
#include <unordered_map>

namespace MeshTangents {

    namespace {
        // The unwelded mesh MikkTSpace works on: one Vertex per triangle corner
        struct Corners {
            std::vector<Vertex> vertices; // 3 per face
        };

        Corners& Data(const SMikkTSpaceContext* context) { return *static_cast<Corners*>(context->m_pUserData); }

        int GetNumFaces(const SMikkTSpaceContext* context) {
            return static_cast<int>(Data(context).vertices.size() / 3);
        }

        int GetNumVerticesOfFace(const SMikkTSpaceContext*, const int) { return 3; }

        const Vertex& Corner(const SMikkTSpaceContext* context, const int face, const int vert) {
            return Data(context).vertices[static_cast<size_t>(face) * 3 + static_cast<size_t>(vert)];
        }

        void GetPosition(const SMikkTSpaceContext* context, float out[], const int face, const int vert) {
            const Vertex& v = Corner(context, face, vert);
            out[0] = v.position[0];
            out[1] = v.position[1];
            out[2] = v.position[2];
        }

        void GetNormal(const SMikkTSpaceContext* context, float out[], const int face, const int vert) {
            const Vertex& v = Corner(context, face, vert);
            out[0] = v.normal[0];
            out[1] = v.normal[1];
            out[2] = v.normal[2];
        }

        void GetTexCoord(const SMikkTSpaceContext* context, float out[], const int face, const int vert) {
            const Vertex& v = Corner(context, face, vert);
            out[0] = v.uv[0];
            out[1] = 1.f - v.uv[1]; // back to the authored frame (V up); Vertex stores it flipped for D3D
        }

        void SetTSpaceBasic(const SMikkTSpaceContext* context, const float tangent[], const float sign,
                            const int face, const int vert) {
            Vertex& v = Data(context).vertices[static_cast<size_t>(face) * 3 + static_cast<size_t>(vert)];
            v.tangent[0] = tangent[0];
            v.tangent[1] = tangent[1];
            v.tangent[2] = tangent[2];
            v.tangent[3] = sign < 0.f ? -1.f : 1.f;
        }

        float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

        // Any unit vector perpendicular to n (n need not be unit); +X for a zero n
        void AnyPerpendicular(const float n[3], float out[3]) {
            const float len = std::sqrt(Dot3(n, n));
            if (!(len > 1e-12f)) {
                out[0] = 1.f;
                out[1] = 0.f;
                out[2] = 0.f;
                return;
            }
            const float unit[3] = {n[0] / len, n[1] / len, n[2] / len};
            // Cross with the axis least aligned with n
            const float helper[3] = {std::fabs(unit[0]) < 0.9f ? 1.f : 0.f, std::fabs(unit[0]) < 0.9f ? 0.f : 1.f,
                                     0.f};
            float c[3] = {helper[1] * unit[2] - helper[2] * unit[1], helper[2] * unit[0] - helper[0] * unit[2],
                          helper[0] * unit[1] - helper[1] * unit[0]};
            const float cl = std::sqrt(Dot3(c, c));
            out[0] = c[0] / cl;
            out[1] = c[1] / cl;
            out[2] = c[2] / cl;
        }

        // Makes a corner's tangent unit length and perpendicular to its normal,
        // or replaces it when that isn't possible
        void Finish(Vertex& v) {
            float t[3] = {v.tangent[0], v.tangent[1], v.tangent[2]};
            const bool finite = std::isfinite(t[0]) && std::isfinite(t[1]) && std::isfinite(t[2]) &&
                                std::isfinite(v.tangent[3]);

            const float nLen = std::sqrt(Dot3(v.normal, v.normal));
            if (finite && nLen > 1e-12f) {
                // Gram-Schmidt against the normal (MikkTSpace already does this
                // for its own normal; this guards against unnormalised input)
                const float n[3] = {v.normal[0] / nLen, v.normal[1] / nLen, v.normal[2] / nLen};
                const float d    = Dot3(t, n);
                for (int i = 0; i < 3; ++i) t[i] -= n[i] * d;
            }

            const float tLen = std::sqrt(Dot3(t, t));
            if (finite && tLen > 1e-6f) {
                for (int i = 0; i < 3; ++i) v.tangent[i] = t[i] / tLen;
                v.tangent[3] = v.tangent[3] < 0.f ? -1.f : 1.f;
                return;
            }

            float p[3];
            AnyPerpendicular(v.normal, p);
            v.tangent[0] = p[0];
            v.tangent[1] = p[1];
            v.tangent[2] = p[2];
            v.tangent[3] = 1.f;
        }

        // Whole-vertex key for re-welding: exact bytes, plus the input vertex
        // when the caller tracks sources (else 0 for every corner). Vertex has
        // no padding (all 4-byte members), so equal bytes means an equal vertex
        static_assert(sizeof(Vertex) == 13 * 4, "Vertex must have no padding for byte-wise welding");

        struct WeldKey {
            Vertex   vertex;
            uint32_t source;
        };

        struct WeldHash {
            size_t operator()(const WeldKey& key) const {
                // FNV-1a over the bytes
                const auto* bytes = reinterpret_cast<const unsigned char*>(&key.vertex);
                uint64_t    hash  = 1469598103934665603ull;
                for (size_t i = 0; i < sizeof(Vertex); ++i) {
                    hash ^= bytes[i];
                    hash *= 1099511628211ull;
                }
                hash ^= key.source;
                hash *= 1099511628211ull;
                return static_cast<size_t>(hash);
            }
        };

        struct WeldEqual {
            bool operator()(const WeldKey& a, const WeldKey& b) const {
                return a.source == b.source && memcmp(&a.vertex, &b.vertex, sizeof(Vertex)) == 0;
            }
        };
    } // namespace

    bool Generate(const Vertex* vertices, const uint32_t vertexCount, const uint32_t* indices,
                  const uint32_t indexCount, std::vector<Vertex>& outVertices, std::vector<uint32_t>& outIndices,
                  std::vector<uint32_t>* outSource) {
        outVertices.clear();
        outIndices.clear();
        if (outSource) outSource->clear();
        if (!vertices || !indices || vertexCount == 0 || indexCount == 0 || indexCount % 3 != 0) return false;
        for (uint32_t i = 0; i < indexCount; ++i)
            if (indices[i] >= vertexCount) return false;

        // ── Unweld: one vertex per corner ──────────────────────────────────
        Corners corners;
        corners.vertices.resize(indexCount);
        for (uint32_t i = 0; i < indexCount; ++i) {
            corners.vertices[i]            = vertices[indices[i]];
            corners.vertices[i].tangent[0] = 0.f;
            corners.vertices[i].tangent[1] = 0.f;
            corners.vertices[i].tangent[2] = 0.f;
            corners.vertices[i].tangent[3] = 0.f;
        }

        // ── MikkTSpace ─────────────────────────────────────────────────────
        SMikkTSpaceInterface callbacks = {};
        callbacks.m_getNumFaces          = GetNumFaces;
        callbacks.m_getNumVerticesOfFace = GetNumVerticesOfFace;
        callbacks.m_getPosition          = GetPosition;
        callbacks.m_getNormal            = GetNormal;
        callbacks.m_getTexCoord          = GetTexCoord;
        callbacks.m_setTSpaceBasic       = SetTSpaceBasic;

        SMikkTSpaceContext context = {};
        context.m_pInterface       = &callbacks;
        context.m_pUserData        = &corners;
        genTangSpaceDefault(&context); // on failure every corner keeps a zero tangent: Finish replaces it

        for (Vertex& v : corners.vertices) Finish(v);

        // ── Re-weld on the whole vertex (and its input, when tracked) ──────
        std::unordered_map<WeldKey, uint32_t, WeldHash, WeldEqual> welded;
        welded.reserve(indexCount);
        outVertices.reserve(vertexCount);
        outIndices.reserve(indexCount);
        if (outSource) outSource->reserve(vertexCount);

        for (uint32_t i = 0; i < indexCount; ++i) {
            const uint32_t source = outSource ? indices[i] : 0;
            const auto [it, inserted] =
                welded.try_emplace(WeldKey{corners.vertices[i], source}, static_cast<uint32_t>(outVertices.size()));
            if (inserted) {
                outVertices.push_back(corners.vertices[i]);
                if (outSource) outSource->push_back(source);
            }
            outIndices.push_back(it->second);
        }
        return true;
    }

} // namespace MeshTangents