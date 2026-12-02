#include "texture_loader.hpp"
#include "nox_tex.hpp"
#include "log.hpp"

#include <cstdio>
#include <cstdlib>

namespace TextureLoader {

    TextureHandle Load(const char* path, IRenderer* renderer, const AssetID expected) {
        if (!path || !renderer) return INVALID_TEXTURE;

        // ── Open file ──────────────────────────────────────────────────────────
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return INVALID_TEXTURE;

        // ── Read and validate header ───────────────────────────────────────────
        NoxTexHeader header = {};
        if (fread(&header, sizeof(header), 1, f) != 1) { fclose(f); return INVALID_TEXTURE; }
        if (header.magic   != NOX_TEX_MAGIC)            { fclose(f); return INVALID_TEXTURE; }
        if (header.version != NOX_TEX_VERSION)           { fclose(f); return INVALID_TEXTURE; }

        if (expected.IsValid() && header.id != expected) {
            char want[AssetID::kStringSize], got[AssetID::kStringSize];
            expected.ToString(want, sizeof(want));
            header.id.ToString(got, sizeof(got));
            Log::Warning("[TextureLoader] '{}' contains asset {} but {} was requested - rejected", path, got, want);
            fclose(f);
            return INVALID_TEXTURE;
        }

        if (header.width == 0 || header.height == 0)     { fclose(f); return INVALID_TEXTURE; }

        // A mip count of 0 is a single level; more levels than a full chain
        // has is a corrupt file (and would read past the real data)
        const uint32_t mipCount = header.mipCount == 0 ? 1u : header.mipCount;
        if (mipCount > NoxTexFullMipCount(header.width, header.height)) {
            Log::Warning("[TextureLoader] '{}': {} mips is more than a {}x{} texture has - rejected", path,
                         mipCount, header.width, header.height);
            fclose(f);
            return INVALID_TEXTURE;
        }

        // ── Allocate pixel buffer (every level) ────────────────────────────────
        const uint64_t pixelBytes = NoxTexDataBytes(header.width, header.height, mipCount);
        auto* pixels = static_cast<uint8_t*>(malloc(pixelBytes));
        if (!pixels) { fclose(f); return INVALID_TEXTURE; }

        // ── Read pixel data ────────────────────────────────────────────────────
        if (fread(pixels, 1, pixelBytes, f) != pixelBytes) {
            free(pixels);
            fclose(f);
            return INVALID_TEXTURE;
        }
        fclose(f);

        // ── Upload to GPU ──────────────────────────────────────────────────────
        // The colour space travels with the file: sRGB colour is sampled
        // through an sRGB view (shaders see linear values), data as stored
        const bool          srgb   = (header.flags & NOX_TEX_FLAG_SRGB) != 0;
        const TextureHandle handle = renderer->UploadTexture(pixels, header.width, header.height, srgb, mipCount);
        free(pixels);
        return handle;
    }

} // namespace TextureLoader