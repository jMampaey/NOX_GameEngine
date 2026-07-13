#include <doctest/doctest.h>
#include "i_renderer.hpp"
#include "module_loader.hpp"
#include "texture_loader.hpp"
#include "nox_tex.hpp"

#include <cstdio>

// ── Renderer texture API boundary tests ────────────────────────────────────
// These tests use the real renderer DLL but do not call Init — they verify
// that the texture API handles invalid inputs gracefully without a GPU device.

TEST_SUITE("Renderer - texture API boundary") {

    TEST_CASE("UploadTexture with null data returns INVALID_TEXTURE") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = f.Create();
        REQUIRE(r != nullptr);

        TextureHandle h = r->UploadTexture(nullptr, 4, 4);
        CHECK(h == INVALID_TEXTURE);

        f.Destroy(r);
    }

    TEST_CASE("UploadTexture with zero width returns INVALID_TEXTURE") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = f.Create();
        REQUIRE(r != nullptr);

        uint8_t pixels[64] = {};
        TextureHandle h = r->UploadTexture(pixels, 0, 4);
        CHECK(h == INVALID_TEXTURE);

        f.Destroy(r);
    }

    TEST_CASE("UploadTexture with zero height returns INVALID_TEXTURE") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = f.Create();
        REQUIRE(r != nullptr);

        uint8_t pixels[64] = {};
        TextureHandle h = r->UploadTexture(pixels, 4, 0);
        CHECK(h == INVALID_TEXTURE);

        f.Destroy(r);
    }

    TEST_CASE("DestroyTexture with INVALID_TEXTURE does not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = f.Create();
        REQUIRE(r != nullptr);

        r->DestroyTexture(INVALID_TEXTURE);

        f.Destroy(r);
    }
}

// ── TextureLoader boundary tests ───────────────────────────────────────────

TEST_SUITE("TextureLoader") {

    TEST_CASE("Load returns INVALID_TEXTURE for null path") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = f.Create();
        REQUIRE(r != nullptr);

        CHECK(TextureLoader::Load(nullptr, r) == INVALID_TEXTURE);
        f.Destroy(r);
    }

    TEST_CASE("Load returns INVALID_TEXTURE for null renderer") {
        CHECK(TextureLoader::Load("any.noxtex", nullptr) == INVALID_TEXTURE);
    }

    TEST_CASE("Load returns INVALID_TEXTURE for missing file") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = f.Create();
        REQUIRE(r != nullptr);

        CHECK(TextureLoader::Load("does_not_exist.noxtex", r) == INVALID_TEXTURE);
        f.Destroy(r);
    }

    TEST_CASE("Load returns INVALID_TEXTURE for wrong magic") {
        const char* path = "bad_magic.noxtex";

        FILE* f = nullptr;
        fopen_s(&f, path, "wb");
        REQUIRE(f != nullptr);

        NoxTexHeader header;
        header.magic   = 0xDEADBEEF;
        header.version = NOX_TEX_VERSION;
        header.width   = 1;
        header.height  = 1;
        uint8_t pixel[4] = {255, 255, 255, 255};
        fwrite(&header, sizeof(header), 1, f);
        fwrite(pixel, 1, 4, f);
        fclose(f);

        ScopedModule<IRenderer> mod;
        REQUIRE(mod.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = mod.Create();
        REQUIRE(r != nullptr);

        CHECK(TextureLoader::Load(path, r) == INVALID_TEXTURE);
        mod.Destroy(r);
        remove(path);
    }

    TEST_CASE("Load returns INVALID_TEXTURE for wrong version") {
        const char* path = "bad_version.noxtex";

        FILE* f = nullptr;
        fopen_s(&f, path, "wb");
        REQUIRE(f != nullptr);

        NoxTexHeader header;
        header.magic   = NOX_TEX_MAGIC;
        header.version = NOX_TEX_VERSION + 1;
        header.width   = 1;
        header.height  = 1;
        uint8_t pixel[4] = {255, 255, 255, 255};
        fwrite(&header, sizeof(header), 1, f);
        fwrite(pixel, 1, 4, f);
        fclose(f);

        ScopedModule<IRenderer> mod;
        REQUIRE(mod.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = mod.Create();
        REQUIRE(r != nullptr);

        CHECK(TextureLoader::Load(path, r) == INVALID_TEXTURE);
        mod.Destroy(r);
        remove(path);
    }

    TEST_CASE("Load returns INVALID_TEXTURE for zero dimensions") {
        const char* path = "zero_dims.noxtex";

        FILE* f = nullptr;
        fopen_s(&f, path, "wb");
        REQUIRE(f != nullptr);

        NoxTexHeader header;
        header.magic   = NOX_TEX_MAGIC;
        header.version = NOX_TEX_VERSION;
        header.width   = 0;
        header.height  = 0;
        fwrite(&header, sizeof(header), 1, f);
        fclose(f);

        ScopedModule<IRenderer> mod;
        REQUIRE(mod.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* r = mod.Create();
        REQUIRE(r != nullptr);

        CHECK(TextureLoader::Load(path, r) == INVALID_TEXTURE);
        mod.Destroy(r);
        remove(path);
    }
}