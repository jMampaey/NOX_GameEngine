#include "texture_loader.hpp"
#include "nox_tex.hpp"

#include <cstdio>
#include <cstdlib>

namespace TextureLoader {

    TextureHandle Load(const char* path, IRenderer* renderer) {
        if (!path || !renderer) return INVALID_TEXTURE;

        // ── Open file ──────────────────────────────────────────────────────────
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return INVALID_TEXTURE;

        // ── Read and validate header ───────────────────────────────────────────
        NoxTexHeader header = {};
        if (fread(&header, sizeof(header), 1, f) != 1) { fclose(f); return INVALID_TEXTURE; }
        if (header.magic   != NOX_TEX_MAGIC)            { fclose(f); return INVALID_TEXTURE; }
        if (header.version != NOX_TEX_VERSION)           { fclose(f); return INVALID_TEXTURE; }
        if (header.width == 0 || header.height == 0)     { fclose(f); return INVALID_TEXTURE; }

        // ── Allocate pixel buffer ──────────────────────────────────────────────
        const uint64_t pixelBytes = static_cast<uint64_t>(header.width) * header.height * 4;
        auto* pixels = static_cast<uint8_t*>(malloc(pixelBytes));
        if (!pixels) { fclose(f); return INVALID_TEXTURE; }

        // ── Read pixel data ────────────────────────────────────────────────────
        const uint64_t pixelCount = static_cast<uint64_t>(header.width) * header.height * 4;
        if (fread(pixels, 1, pixelCount, f) != pixelCount) {
            free(pixels);
            fclose(f);
            return INVALID_TEXTURE;
        }
        fclose(f);

        // ── Upload to GPU ──────────────────────────────────────────────────────
        TextureHandle handle = renderer->UploadTexture(pixels, header.width, header.height);
        free(pixels);
        return handle;
    }

} // namespace TextureLoader