#include <doctest/doctest.h>
#include "support/stub_renderer.hpp"
#include "texture_mips.hpp"
#include "texture_loader.hpp"
#include "cooker.hpp"
#include "asset_meta.hpp"
#include "nox_tex.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── Texture mip tests (PBR step 1) ─────────────────────────────────────────
// The mip math in nox_tex.hpp, the filters in TextureMips, and the cook ->
// .noxtex v4 -> TextureLoader -> UploadTexture path for the mip chain.

namespace fs = std::filesystem;

namespace {

struct ScratchDir {
    fs::path root;
    explicit ScratchDir(const char* name) : root(name) {
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root, error);
    }
    ~ScratchDir() {
        std::error_code error;
        fs::remove_all(root, error);
    }
    [[nodiscard]] std::string operator/(const char* child) const { return (root / child).generic_string(); }
};

bool WriteFile(const std::string& path, const void* data, const size_t size) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
    const bool ok = fwrite(data, 1, size, f) == size;
    fclose(f);
    return ok;
}

// Uncompressed 32-bit TGA, top-left origin, from RGBA pixels
bool WriteTga(const std::string& path, const uint32_t width, const uint32_t height, const uint8_t* rgba) {
    std::vector<uint8_t> tga(18 + static_cast<size_t>(width) * height * 4, 0);
    tga[2]  = 2;
    tga[12] = static_cast<uint8_t>(width & 0xFF);
    tga[13] = static_cast<uint8_t>(width >> 8);
    tga[14] = static_cast<uint8_t>(height & 0xFF);
    tga[15] = static_cast<uint8_t>(height >> 8);
    tga[16] = 32;
    tga[17] = 0x28;
    for (size_t i = 0; i < static_cast<size_t>(width) * height; ++i) { // TGA stores BGRA
        tga[18 + i * 4 + 0] = rgba[i * 4 + 2];
        tga[18 + i * 4 + 1] = rgba[i * 4 + 1];
        tga[18 + i * 4 + 2] = rgba[i * 4 + 0];
        tga[18 + i * 4 + 3] = rgba[i * 4 + 3];
    }
    return WriteFile(path, tga.data(), tga.size());
}

bool ReadHeader(const std::string& path, NoxTexHeader* out) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
    const bool ok = fread(out, sizeof(NoxTexHeader), 1, f) == 1;
    fclose(f);
    return ok;
}

// Length of an encoded normal
double NormalLength(const uint8_t* p) {
    double sum = 0;
    for (int c = 0; c < 3; ++c) {
        const double v = p[c] / 255.0 * 2.0 - 1.0;
        sum += v * v;
    }
    return std::sqrt(sum);
}

} // namespace

TEST_SUITE("Texture mips - sizes") {

    TEST_CASE("NoxTexFullMipCount counts down to 1x1 for any size") {
        CHECK(NoxTexFullMipCount(1, 1) == 1);
        CHECK(NoxTexFullMipCount(2, 2) == 2);
        CHECK(NoxTexFullMipCount(256, 256) == 9);
        CHECK(NoxTexFullMipCount(5, 3) == 3);  // 5x3, 2x1, 1x1
        CHECK(NoxTexFullMipCount(1, 8) == 4);  // 1x8, 1x4, 1x2, 1x1
        CHECK(NoxTexFullMipCount(300, 7) == 9);
        CHECK(NoxTexFullMipCount(0, 4) == 0);
    }

    TEST_CASE("Mip sizes halve, round down and never reach 0") {
        CHECK(NoxTexMipWidth(5, 1) == 2);
        CHECK(NoxTexMipHeight(3, 1) == 1);
        CHECK(NoxTexMipHeight(3, 2) == 1);
        CHECK(NoxTexMipWidth(1, 5) == 1);
        CHECK(NoxTexMipWidth(8, 40) == 1);
    }

    TEST_CASE("NoxTexDataBytes sums every level tightly packed") {
        CHECK(NoxTexDataBytes(2, 2, 1) == 16);
        CHECK(NoxTexDataBytes(2, 2, 2) == 20);
        CHECK(NoxTexDataBytes(5, 3, 3) == (15 + 2 + 1) * 4);
    }

    TEST_CASE("BuildChain of a non-power-of-two image has every level at the right size") {
        std::vector<uint8_t> image(5 * 3 * 4, 200);
        uint32_t mipCount = 0;
        const std::vector<uint8_t> chain =
            TextureMips::BuildChain(image.data(), 5, 3, TextureUsage::Data, false, &mipCount);
        CHECK(mipCount == 3);
        CHECK(chain.size() == NoxTexDataBytes(5, 3, 3));
        CHECK(memcmp(chain.data(), image.data(), image.size()) == 0); // mip 0 is the image
        for (const uint8_t value : chain) CHECK(value == 200);        // a flat image stays flat
    }

    TEST_CASE("BuildChain refuses an empty image") {
        uint32_t mipCount = 7;
        CHECK(TextureMips::BuildChain(nullptr, 4, 4, TextureUsage::Color, false, &mipCount).empty());
        CHECK(mipCount == 0);
        const uint8_t pixel[4] = {};
        CHECK(TextureMips::BuildChain(pixel, 0, 1, TextureUsage::Color, false).empty());
    }
}

TEST_SUITE("Texture mips - filters") {

    TEST_CASE("An odd width averages the last column instead of dropping it") {
        // 3x1 data texture: 0, 0, 255 -> one 1x1 pixel covering all three
        const uint8_t image[3 * 4] = {0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255, 255};
        uint8_t       out[4]       = {};
        TextureMips::Downsample(image, 3, 1, out, 1, 1, TextureUsage::Data);
        CHECK(out[0] == 85);
        CHECK(out[3] == 255);
    }

    TEST_CASE("Colour mips average in linear space, data mips as stored") {
        // Black and white side by side
        const uint8_t image[2 * 4] = {0, 0, 0, 255, 255, 255, 255, 255};
        uint8_t       colour[4]    = {};
        uint8_t       data[4]      = {};
        TextureMips::Downsample(image, 2, 1, colour, 1, 1, TextureUsage::Color);
        TextureMips::Downsample(image, 2, 1, data, 1, 1, TextureUsage::Data);

        CHECK(data[0] == 128);   // (0 + 255) / 2
        CHECK(colour[0] == 188); // linear 0.5, encoded as sRGB: brighter than the byte average
        CHECK(colour[0] == TextureMips::LinearToSrgb(0.5f));
        CHECK(colour[0] != data[0]);
    }

    TEST_CASE("Alpha is averaged as stored in every usage") {
        const uint8_t image[2 * 4] = {255, 255, 255, 0, 255, 255, 255, 255};
        for (const TextureUsage usage : {TextureUsage::Color, TextureUsage::Data, TextureUsage::Normal}) {
            uint8_t out[4] = {};
            TextureMips::Downsample(image, 2, 1, out, 1, 1, usage);
            CHECK(out[3] == 128);
        }
    }

    TEST_CASE("sRGB conversion round-trips every byte") {
        for (int i = 0; i < 256; ++i) {
            CAPTURE(i);
            CHECK(TextureMips::LinearToSrgb(TextureMips::SrgbToLinear(static_cast<uint8_t>(i))) == i);
        }
        CHECK(TextureMips::SrgbToLinear(0) == 0.f);
        CHECK(TextureMips::SrgbToLinear(255) == doctest::Approx(1.f));
    }

    TEST_CASE("Normal map mips stay unit length") {
        // Four different tilted normals in a 2x2 block
        const uint8_t image[4 * 4] = {
            218, 128, 218, 255, // +X tilted
            128, 218, 218, 255, // +Y tilted
            38,  128, 218, 255, // -X tilted
            128, 128, 255, 255, // straight out
        };
        uint8_t data[4] = {}, normal[4] = {};
        TextureMips::Downsample(image, 2, 2, data, 1, 1, TextureUsage::Data);
        TextureMips::Downsample(image, 2, 2, normal, 1, 1, TextureUsage::Normal);

        CHECK(NormalLength(normal) == doctest::Approx(1.0).epsilon(0.02));
        CHECK(NormalLength(data) < 0.95); // plain averaging shortens the vector
    }

    TEST_CASE("Opposite normals average to straight out, not to zero") {
        const uint8_t image[2 * 4] = {255, 128, 128, 255, 0, 128, 128, 255}; // +X and -X
        uint8_t       out[4]       = {};
        TextureMips::Downsample(image, 2, 1, out, 1, 1, TextureUsage::Normal);
        CHECK(out[0] == 128);
        CHECK(out[1] == 128);
        CHECK(out[2] == 255);
    }

    TEST_CASE("flipGreen inverts green in every level and leaves the input alone") {
        const uint8_t image[2 * 2 * 4] = {
            10, 20, 30, 255, 10, 20, 30, 255,
            10, 20, 30, 255, 10, 20, 30, 255,
        };
        uint32_t mipCount = 0;
        const std::vector<uint8_t> chain =
            TextureMips::BuildChain(image, 2, 2, TextureUsage::Data, true, &mipCount);
        REQUIRE(mipCount == 2);
        CHECK(chain[1] == 235);
        CHECK(chain[0] == 10);
        CHECK(chain[2] == 30);
        CHECK(chain[16 + 1] == 235); // mip 1 built from the flipped level
        CHECK(image[1] == 20);
    }
}

TEST_SUITE("Texture mips - cook and load") {

    TEST_CASE("The cook writes every level and the loader uploads them all") {
        ScratchDir dir("mips_cook_load");
        std::vector<uint8_t> image(4 * 2 * 4, 255);
        REQUIRE(WriteTga(dir / "a.tga", 4, 2, image.data()));
        REQUIRE(CookTexture((dir / "a.tga").c_str(), AssetID::Generate(), (dir / "a.noxtex").c_str(),
                            TextureUsage::Color, false));

        NoxTexHeader header;
        REQUIRE(ReadHeader(dir / "a.noxtex", &header));
        CHECK(header.version == NOX_TEX_VERSION);
        CHECK(header.mipCount == 3); // 4x2, 2x1, 1x1
        CHECK(fs::file_size(dir / "a.noxtex") == sizeof(NoxTexHeader) + NoxTexDataBytes(4, 2, 3));

        RecordingRenderer r;
        REQUIRE(TextureLoader::Load((dir / "a.noxtex").c_str(), &r) != INVALID_TEXTURE);
        REQUIRE(r.textureMipCounts.size() == 1);
        CHECK(r.textureMipCounts[0] == 3);
        CHECK(r.lastTexturePixels.size() == NoxTexDataBytes(4, 2, 3));
    }

    TEST_CASE("A normal map meta cooks linear with the normal flag and flipped green") {
        ScratchDir dir("mips_normal_meta");
        const uint8_t pixel[4] = {128, 100, 255, 255};
        REQUIRE(WriteTga(dir / "n.tga", 1, 1, pixel));

        AssetMeta meta;
        meta.id        = AssetID::Generate();
        meta.type      = AssetType::Texture;
        meta.usage     = TextureUsage::Normal;
        meta.flipGreen = true;
        REQUIRE(WriteMeta((dir / "n.tga.meta").c_str(), meta));

        REQUIRE(CookTexture((dir / "n.tga").c_str(), meta.id, (dir / "n.noxtex").c_str()));
        NoxTexHeader header;
        REQUIRE(ReadHeader(dir / "n.noxtex", &header));
        CHECK(header.flags == NOX_TEX_FLAG_NORMAL);

        RecordingRenderer r;
        REQUIRE(TextureLoader::Load((dir / "n.noxtex").c_str(), &r, meta.id) != INVALID_TEXTURE);
        REQUIRE(r.textureSrgb.size() == 1);
        CHECK_FALSE(r.textureSrgb[0]);
        REQUIRE(r.lastTexturePixels.size() == 4);
        CHECK(r.lastTexturePixels[1] == 155); // 255 - 100
    }

    TEST_CASE("A mip count of 0 loads as one level") {
        ScratchDir dir("mips_zero_count");
        NoxTexHeader header{};
        header.magic   = NOX_TEX_MAGIC;
        header.version = NOX_TEX_VERSION;
        header.width   = 2;
        header.height  = 2;
        uint8_t file[sizeof(NoxTexHeader) + 2 * 2 * 4] = {};
        memcpy(file, &header, sizeof(header));
        REQUIRE(WriteFile(dir / "zero.noxtex", file, sizeof(file)));

        RecordingRenderer r;
        REQUIRE(TextureLoader::Load((dir / "zero.noxtex").c_str(), &r) != INVALID_TEXTURE);
        CHECK(r.textureMipCounts[0] == 1);
    }

    TEST_CASE("More mips than the size allows is rejected before upload") {
        ScratchDir dir("mips_too_many");
        NoxTexHeader header{};
        header.magic    = NOX_TEX_MAGIC;
        header.version  = NOX_TEX_VERSION;
        header.width    = 2;
        header.height   = 2;
        header.mipCount = 3; // a 2x2 has 2
        uint8_t file[sizeof(NoxTexHeader) + 64] = {};
        memcpy(file, &header, sizeof(header));
        REQUIRE(WriteFile(dir / "many.noxtex", file, sizeof(file)));

        RecordingRenderer r;
        CHECK(TextureLoader::Load((dir / "many.noxtex").c_str(), &r) == INVALID_TEXTURE);
        CHECK(r.textureUploads == 0);
    }

    TEST_CASE("A file missing part of its mip chain is rejected") {
        ScratchDir dir("mips_truncated");
        NoxTexHeader header{};
        header.magic    = NOX_TEX_MAGIC;
        header.version  = NOX_TEX_VERSION;
        header.width    = 2;
        header.height   = 2;
        header.mipCount = 2;
        uint8_t file[sizeof(NoxTexHeader) + 2 * 2 * 4] = {}; // mip 1 missing
        memcpy(file, &header, sizeof(header));
        REQUIRE(WriteFile(dir / "short.noxtex", file, sizeof(file)));

        RecordingRenderer r;
        CHECK(TextureLoader::Load((dir / "short.noxtex").c_str(), &r) == INVALID_TEXTURE);
        CHECK(r.textureUploads == 0);
    }
}