#include "obj_parser.hpp"
#include "nox_mesh.hpp"

#include <cstdio>

// ── engine.cooker.exe ─────────────────────────────────────────────────────
//
// Usage:
//   engine.cooker.exe <input.obj> <output.noxmesh>
//
// Reads an OBJ file, welds vertices, and writes a .noxmesh binary.
// Exit code 0 on success, 1 on any failure.

int main(const int argc, char* argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: engine.cooker.exe <input.obj> <output.noxmesh>\n");
        return 1;
    }

    const char* srcPath = argv[1];
    const char* dstPath = argv[2];

    // ── Parse OBJ ─────────────────────────────────────────────────────────
    ObjParser parser;
    if (!parser.Parse(srcPath)) {
        fprintf(stderr, "error: failed to parse '%s'\n", srcPath);
        return 1;
    }

    fprintf(stdout, "parsed '%s': %u vertices, %u indices (%u triangles)\n", srcPath, parser.vertexCount,
            parser.indexCount, parser.indexCount / 3);

    // ── Write .noxmesh ────────────────────────────────────────────────────
    FILE* f = nullptr;
    if (fopen_s(&f, dstPath, "wb") != 0 || !f) {
        fprintf(stderr, "error: cannot open '%s' for writing\n", dstPath);
        return 1;
    }

    NoxMeshHeader header{};
    header.magic = NOX_MESH_MAGIC;
    header.version = NOX_MESH_VERSION;
    header.vertexCount = parser.vertexCount;
    header.indexCount = parser.indexCount;

    auto ok = true;
    ok = ok && (fwrite(&header, sizeof(header), 1, f) == 1);
    ok = ok && (fwrite(parser.vertices, sizeof(Vertex), parser.vertexCount, f) == parser.vertexCount);
    ok = ok && (fwrite(parser.indices, sizeof(uint32_t), parser.indexCount, f) == parser.indexCount);
    fclose(f);

    if (!ok) {
        fprintf(stderr, "error: failed to write '%s'\n", dstPath);
        return 1;
    }

    fprintf(stdout, "wrote '%s'\n", dstPath);
    return 0;
}
