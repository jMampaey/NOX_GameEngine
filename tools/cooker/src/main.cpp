#include "cooker.hpp"

#include <cstdio>
#include <cstring>

// ── engine.cooker.exe ─────────────────────────────────────────────────────
//
// Usage:
//   engine.cooker.exe <input.obj>   <output.noxmesh>
//   engine.cooker.exe <input.png>   <output.noxtex>
//   engine.cooker.exe <input.jpg>   <output.noxtex>
//   engine.cooker.exe <input.jpeg>  <output.noxtex>
//   engine.cooker.exe <input.tga>   <output.noxtex>
//
// Dispatches to CookMesh or CookTexture based on the source file extension.
// Exit code 0 on success, 1 on any failure.
//
// The actual cook logic lives in cooker.cpp and is shared with AssetWatcher
// so both sites stay in sync automatically.

static bool EndsWithI(const char* str, const char* suffix) {
    const size_t slen = strlen(str);
    const size_t xlen = strlen(suffix);
    if (xlen > slen) return false;
    return _stricmp(str + slen - xlen, suffix) == 0;
}

int main(const int argc, char* argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: engine.cooker.exe <source> <output>\n");
        fprintf(stderr, "  Mesh:    engine.cooker.exe mesh.obj    mesh.noxmesh\n");
        fprintf(stderr, "  Texture: engine.cooker.exe texture.png texture.noxtex\n");
        return 1;
    }

    const char* src = argv[1];
    const char* dst = argv[2];

    if (EndsWithI(src, ".obj")) {
        return CookMesh(src, dst) ? 0 : 1;
    }

    if (EndsWithI(src, ".png")  ||
        EndsWithI(src, ".jpg")  ||
        EndsWithI(src, ".jpeg") ||
        EndsWithI(src, ".tga")) {
        return CookTexture(src, dst) ? 0 : 1;
        }

    fprintf(stderr, "error: unrecognised source extension for '%s'\n", src);
    fprintf(stderr, "  supported: .obj  .png  .jpg  .jpeg  .tga\n");
    return 1;
}