#include "cooker.hpp"
#include "obj_parser.hpp"
#include "nox_mesh.hpp"
#include "nox_tex.hpp"

#include <stb_image.h>
#include <cstdio>

// ── CookMesh ───────────────────────────────────────────────────────────────

bool CookMesh(const char* src, const char* dst) {
    ObjParser parser;
    if (!parser.Parse(src)) {
        fprintf(stderr, "[cooker] failed to parse '%s'\n", src);
        return false;
    }

    FILE* f = nullptr;
    if (fopen_s(&f, dst, "wb") != 0 || !f) {
        fprintf(stderr, "[cooker] cannot write '%s'\n", dst);
        return false;
    }

    NoxMeshHeader header{};
    header.magic       = NOX_MESH_MAGIC;
    header.version     = NOX_MESH_VERSION;
    header.vertexCount = parser.vertexCount;
    header.indexCount  = parser.indexCount;

    bool ok = true;
    ok = ok && (fwrite(&header,         sizeof(header),   1,                  f) == 1);
    ok = ok && (fwrite(parser.vertices, sizeof(Vertex),   parser.vertexCount, f) == parser.vertexCount);
    ok = ok && (fwrite(parser.indices,  sizeof(uint32_t), parser.indexCount,  f) == parser.indexCount);
    fclose(f);

    if (!ok) {
        fprintf(stderr, "[cooker] failed to write '%s'\n", dst);
        return false;
    }

    fprintf(stdout, "[cooker] %s -> %s (%u verts, %u indices)\n",
            src, dst, parser.vertexCount, parser.indexCount);
    return true;
}

// ── CookTexture ────────────────────────────────────────────────────────────

bool CookTexture(const char* src, const char* dst) {
    int width = 0, height = 0, channels = 0;
    uint8_t* pixels = stbi_load(src, &width, &height, &channels, 4);
    if (!pixels) {
        fprintf(stderr, "[cooker] stbi_load failed for '%s': %s\n",
                src, stbi_failure_reason());
        return false;
    }

    FILE* f = nullptr;
    if (fopen_s(&f, dst, "wb") != 0 || !f) {
        fprintf(stderr, "[cooker] cannot write '%s'\n", dst);
        stbi_image_free(pixels);
        return false;
    }

    NoxTexHeader header{};
    header.magic   = NOX_TEX_MAGIC;
    header.version = NOX_TEX_VERSION;
    header.width   = static_cast<uint32_t>(width);
    header.height  = static_cast<uint32_t>(height);

    const uint64_t pixelBytes = static_cast<uint64_t>(width) * height * 4;
    bool ok = true;
    ok = ok && (fwrite(&header, sizeof(header), 1,          f) == 1);
    ok = ok && (fwrite(pixels,  1,              pixelBytes, f) == pixelBytes);
    fclose(f);
    stbi_image_free(pixels);

    if (!ok) {
        fprintf(stderr, "[cooker] failed to write '%s'\n", dst);
        return false;
    }

    fprintf(stdout, "[cooker] %s -> %s (%dx%d RGBA8)\n", src, dst, width, height);
    return true;
}