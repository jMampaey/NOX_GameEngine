#include <doctest/doctest.h>
#include "environment_cook.hpp"
#include "cooker.hpp"
#include "asset_meta.hpp"
#include "nox_env.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

// ── Environment cook (HDR environment maps and sky, step 1) ────────────────
// The .noxenv format helpers (nox_env.hpp), each stage of the cook on small
// cubes, and the whole .hdr -> .noxenv cook through the .meta and the
// UUID-based paths. Sizes stay tiny (16-32 texel faces) so this runs in
// well under a second.

namespace fs = std::filesystem;
using namespace EnvironmentCook;

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct ScratchDir {
    fs::path root;
    explicit ScratchDir(const char* name) : root(fs::path("env_cook") / name) {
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

bool WriteText(const std::string& path, const std::string& text) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    return ok;
}

// An uncompressed Radiance .hdr (flat RGBE scanlines) from linear RGB, rows top to bottom
bool WriteHdr(const std::string& path, const uint32_t width, const uint32_t height, const std::vector<float>& rgb) {
    std::string bytes = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " + std::to_string(height) + " +X " +
                        std::to_string(width) + "\n";
    for (size_t i = 0; i < static_cast<size_t>(width) * height; ++i) {
        const float r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
        const float m = std::max({r, g, b});
        unsigned char rgbe[4] = {0, 0, 0, 0};
        if (m > 1e-32f) {
            int         e     = 0;
            const float scale = std::frexp(m, &e) * 256.f / m;
            rgbe[0] = static_cast<unsigned char>(r * scale);
            rgbe[1] = static_cast<unsigned char>(g * scale);
            rgbe[2] = static_cast<unsigned char>(b * scale);
            rgbe[3] = static_cast<unsigned char>(e + 128);
        }
        bytes.append(reinterpret_cast<const char*>(rgbe), 4);
    }
    return WriteText(path, bytes);
}

// Builds an equirectangular image from a function of the direction
template<typename Fn>
Image MakeImage(const uint32_t width, Fn&& radiance) {
    Image image;
    image.width  = width;
    image.height = width / 2;
    image.rgb.resize(static_cast<size_t>(image.width) * image.height * 3);
    for (uint32_t y = 0; y < image.height; ++y)
        for (uint32_t x = 0; x < image.width; ++x) {
            // Inverse of NoxEnvEquirectUv at the pixel centre
            const float u     = (x + 0.5f) / image.width;
            const float v     = (y + 0.5f) / image.height;
            const float phi   = (u - 0.5f) * 2.f * kPi;
            const float theta = v * kPi;
            const float d[3]  = {std::sin(theta) * std::sin(phi), std::cos(theta), -std::sin(theta) * std::cos(phi)};
            float       rgb[3];
            radiance(d, rgb);
            std::copy(rgb, rgb + 3, &image.rgb[(static_cast<size_t>(y) * image.width + x) * 3]);
        }
    return image;
}

const float* Texel(const CubeMip& mip, const uint32_t face, const uint32_t x, const uint32_t y) {
    return &mip.faces[face][(static_cast<size_t>(y) * mip.size + x) * 3];
}

// Solid-angle-weighted mean of channel 0 over a whole cube mip
double MeanRadiance(const CubeMip& mip) {
    double sum = 0.0, weight = 0.0;
    for (uint32_t face = 0; face < NOX_ENV_FACE_COUNT; ++face)
        for (uint32_t y = 0; y < mip.size; ++y)
            for (uint32_t x = 0; x < mip.size; ++x) {
                const double s = (x + 0.5) / mip.size * 2.0 - 1.0, t = (y + 0.5) / mip.size * 2.0 - 1.0;
                const double w = 1.0 / std::pow(1.0 + s * s + t * t, 1.5);
                sum += Texel(mip, face, x, y)[0] * w;
                weight += w;
            }
    return sum / weight;
}

// A spread of unit directions, including the axes and the diagonals
std::vector<std::array<float, 3>> Directions() {
    std::vector<std::array<float, 3>> out = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int i = 0; i < 40; ++i) {
        const float z = 1.f - 2.f * (i + 0.5f) / 40.f, r = std::sqrt(1.f - z * z), a = 2.399963f * i;
        out.push_back({r * std::cos(a), z, r * std::sin(a)});
    }
    return out;
}

} // namespace

TEST_SUITE("Environment - format") {

    TEST_CASE("Mip counts stop at 8x8 and the data size covers six faces") {
        CHECK(NoxEnvMipCount(512) == 7);
        CHECK(NoxEnvMipCount(32) == 3);
        CHECK(NoxEnvMipCount(8) == 1);
        CHECK(NoxEnvMipCount(4) == 1);
        CHECK(NoxEnvMipCount(0) == 0);
        CHECK(NoxEnvDataBytes(16, 2) == (16 * 16 + 8 * 8) * 6 * 4);
        CHECK(NoxEnvIsValidFaceSize(512));
        CHECK_FALSE(NoxEnvIsValidFaceSize(300));
        CHECK_FALSE(NoxEnvIsValidFaceSize(0));
        CHECK_FALSE(NoxEnvIsValidFaceSize(8192));
    }

    TEST_CASE("Texel offsets are face-major") {
        // 16x16 face with 2 mips: 256 + 64 texels per face
        CHECK(NoxEnvTexelOffset(16, 2, 0, 0) == 0);
        CHECK(NoxEnvTexelOffset(16, 2, 0, 1) == 256);
        CHECK(NoxEnvTexelOffset(16, 2, 1, 0) == 320);
        CHECK(NoxEnvTexelOffset(16, 2, 5, 1) == 5 * 320 + 256);
    }

    TEST_CASE("R11G11B10 keeps values within its precision") {
        const float values[] = {1.f, 0.5f, 0.001f, 3.25f, 100.f, 12345.f, 1e-5f};
        for (const float v : values) {
            CAPTURE(v);
            const float in[3] = {v, v, v};
            float       out[3];
            NoxEnvUnpack(NoxEnvPack(in), out);
            CHECK(out[0] == doctest::Approx(v).epsilon(1.0 / 64)); // 6 mantissa bits
            CHECK(out[1] == doctest::Approx(v).epsilon(1.0 / 64));
            CHECK(out[2] == doctest::Approx(v).epsilon(1.0 / 32)); // 5 mantissa bits
        }
    }

    TEST_CASE("R11G11B10 maps zero, negative and NaN to 0 and clamps the very bright") {
        const float in[3] = {-1.f, std::numeric_limits<float>::quiet_NaN(), 0.f};
        CHECK(NoxEnvPack(in) == 0u);

        const float huge[3] = {1e9f, std::numeric_limits<float>::infinity(), 70000.f};
        float       out[3];
        NoxEnvUnpack(NoxEnvPack(huge), out);
        CHECK(out[0] == NOX_ENV_MAX_VALUE);
        CHECK(out[1] == NOX_ENV_MAX_VALUE);
        CHECK(out[2] == 64512.f);

        const float one[3] = {1.f, 0.f, 0.f};
        CHECK(NoxEnvPack(one) == (15u << 6)); // exponent 15 (bias), mantissa 0, in red
    }

    TEST_CASE("A header is checked against its file size and asset") {
        NoxEnvHeader header{};
        header.magic    = NOX_ENV_MAGIC;
        header.version  = NOX_ENV_VERSION;
        header.faceSize = 32;
        header.mipCount = NoxEnvMipCount(32);
        header.format   = NOX_ENV_FORMAT_R11G11B10F;
        const uint64_t size = sizeof(NoxEnvHeader) + NoxEnvDataBytes(32, header.mipCount);
        CHECK(NoxEnvIsValidHeader(header, size));
        CHECK_FALSE(NoxEnvIsValidHeader(header, size - 1));

        NoxEnvHeader wrongMips = header;
        wrongMips.mipCount     = 6;
        CHECK_FALSE(NoxEnvIsValidHeader(wrongMips, size));
        NoxEnvHeader wrongVersion = header;
        wrongVersion.version      = NOX_ENV_VERSION + 1;
        CHECK_FALSE(NoxEnvIsValidHeader(wrongVersion, size));
    }
}

TEST_SUITE("Environment - directions") {

    TEST_CASE("Each face's centre looks down its axis") {
        const float axes[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (uint32_t face = 0; face < 6; ++face) {
            CAPTURE(face);
            float d[3];
            NoxEnvFaceDirection(face, 0.f, 0.f, d);
            for (int c = 0; c < 3; ++c) CHECK(d[c] == axes[face][c]);
        }
        // +X: s to the right is -Z, t down is -Y (the D3D cube convention)
        float d[3];
        NoxEnvFaceDirection(0, 1.f, 1.f, d);
        CHECK(d[1] == -1.f);
        CHECK(d[2] == -1.f);
    }

    TEST_CASE("Direction to face position and back is exact") {
        for (const auto& dir : Directions()) {
            uint32_t face;
            float    s, t;
            NoxEnvFaceFromDirection(dir.data(), &face, &s, &t);
            CHECK(std::fabs(s) <= 1.f);
            CHECK(std::fabs(t) <= 1.f);
            float back[3];
            NoxEnvFaceDirection(face, s, t, back);
            const float length = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
            for (int c = 0; c < 3; ++c) CHECK(back[c] / length == doctest::Approx(dir[c]).epsilon(1e-5));
        }
    }

    TEST_CASE("The image centre is -Z, a quarter turn right is +X, the top row is +Y") {
        float u, v;
        const float forward[3] = {0, 0, -1}, right[3] = {1, 0, 0}, up[3] = {0, 1, 0}, down[3] = {0, -1, 0};
        NoxEnvEquirectUv(forward, &u, &v);
        CHECK(u == doctest::Approx(0.5f));
        CHECK(v == doctest::Approx(0.5f));
        NoxEnvEquirectUv(right, &u, &v);
        CHECK(u == doctest::Approx(0.75f));
        NoxEnvEquirectUv(up, &u, &v);
        CHECK(v == doctest::Approx(0.f));
        NoxEnvEquirectUv(down, &u, &v);
        CHECK(v == doctest::Approx(1.f));
    }
}

TEST_SUITE("Environment - cook stages") {

    TEST_CASE("A bright spot in the image lands on the matching face") {
        // Bright only within ~10 degrees of +X
        const Image image = MakeImage(128, [](const float d[3], float rgb[3]) {
            const float value = d[0] > 0.985f ? 50.f : 0.1f;
            rgb[0] = rgb[1] = rgb[2] = value;
        });
        const CubeMip cube = EquirectToCube(image, 16);
        CHECK(Texel(cube, 0, 8, 8)[0] > 10.f);   // +X centre
        for (uint32_t face = 1; face < 6; ++face) // every other face's centre stays dark
            CHECK(Texel(cube, face, 8, 8)[0] == doctest::Approx(0.1f));
    }

    TEST_CASE("A uniform environment stays uniform at every roughness (white furnace)") {
        const Image image = MakeImage(64, [](const float*, float rgb[3]) { rgb[0] = rgb[1] = rgb[2] = 1.f; });
        const CubeChain source   = BuildBoxChain(EquirectToCube(image, 16));
        const CubeChain filtered = Prefilter(source, NoxEnvMipCount(16), 64);
        REQUIRE(filtered.size() == 2);
        for (const CubeMip& mip : filtered)
            for (uint32_t face = 0; face < 6; ++face)
                for (const float value : mip.faces[face]) CHECK(value == doctest::Approx(1.f).epsilon(1e-4));

        for (const bool soften : {false, true}) {
            float sh[NOX_ENV_SH_FLOATS];
            ProjectIrradiance(source, soften, sh);
            for (const auto& dir : Directions()) {
                float rgb[3];
                NoxEnvEvalSh(sh, dir.data(), rgb);
                CHECK(rgb[0] == doctest::Approx(1.f).epsilon(1e-3));
            }
        }
    }

    TEST_CASE("Prefiltering keeps the overall brightness at every mip") {
        // A sky brighter above than below, with a sun
        const Image image = MakeImage(128, [](const float d[3], float rgb[3]) {
            const float sky = 0.2f + std::max(0.f, d[1]);
            const float sun = (d[1] > 0.9f && d[0] > 0.2f) ? 20.f : 0.f;
            rgb[0] = rgb[1] = rgb[2] = sky + sun;
        });
        const CubeChain source   = BuildBoxChain(EquirectToCube(image, 32));
        const CubeChain filtered = Prefilter(source, NoxEnvMipCount(32), 128);
        REQUIRE(filtered.size() == 3);
        const double mean = MeanRadiance(filtered[0]);
        for (size_t mip = 1; mip < filtered.size(); ++mip) {
            CAPTURE(mip);
            CHECK(MeanRadiance(filtered[mip]) == doctest::Approx(mean).epsilon(0.05));
        }
    }

    TEST_CASE("Rougher mips spread a bright spot out") {
        const Image image = MakeImage(128, [](const float d[3], float rgb[3]) {
            rgb[0] = rgb[1] = rgb[2] = d[2] < -0.97f ? 100.f : 0.f; // around -Z
        });
        const CubeChain source   = BuildBoxChain(EquirectToCube(image, 32));
        const CubeChain filtered = Prefilter(source, NoxEnvMipCount(32), 128);

        // Brightest texel on -Z (face 5) drops mip by mip, and a direction 45
        // degrees away from the spot only receives light at the roughest mip
        float previousPeak = std::numeric_limits<float>::max();
        for (const CubeMip& mip : filtered) {
            float peak = 0.f;
            for (const float value : mip.faces[5]) peak = std::max(peak, value);
            CHECK(peak < previousPeak);
            previousPeak = peak;
        }
        const float away[3] = {0.7071f, 0.f, -0.7071f};
        float       sharp[3], rough[3];
        SampleCube({filtered[0]}, away, 0.f, sharp);
        SampleCube({filtered.back()}, away, 0.f, rough);
        CHECK(sharp[0] == doctest::Approx(0.f));
        CHECK(rough[0] > 0.1f);
    }

    TEST_CASE("Irradiance of a linear gradient matches the analytic result") {
        // L = 1 + y: diffuse ambient is 1 + (2/3) n.y
        const Image image = MakeImage(128, [](const float d[3], float rgb[3]) { rgb[0] = rgb[1] = rgb[2] = 1.f + d[1]; });
        const CubeChain source = BuildBoxChain(EquirectToCube(image, 32));
        float           sh[NOX_ENV_SH_FLOATS];
        ProjectIrradiance(source, false, sh);
        for (const auto& dir : Directions()) {
            CAPTURE(dir[1]);
            float rgb[3];
            NoxEnvEvalSh(sh, dir.data(), rgb);
            CHECK(rgb[0] == doctest::Approx(1.f + 2.f / 3.f * dir[1]).epsilon(0.01));
        }
    }

    TEST_CASE("Softening keeps the irradiance of a small sun non-negative everywhere") {
        // A small, very bright sun straight up and an almost black rest: the
        // raw SH rings below zero about 120 degrees from the sun
        const Image image = MakeImage(128, [](const float d[3], float rgb[3]) {
            rgb[0] = rgb[1] = rgb[2] = d[1] > 0.995f ? 5000.f : 0.01f;
        });
        const CubeChain source = BuildBoxChain(EquirectToCube(image, 32));
        float           raw[NOX_ENV_SH_FLOATS], soft[NOX_ENV_SH_FLOATS];
        ProjectIrradiance(source, false, raw);
        ProjectIrradiance(source, true, soft);

        float rawMin = std::numeric_limits<float>::max(), softMin = rawMin;
        for (const auto& dir : Directions()) {
            float a[3], b[3];
            NoxEnvEvalSh(raw, dir.data(), a);
            NoxEnvEvalSh(soft, dir.data(), b);
            rawMin  = std::min(rawMin, a[0]);
            softMin = std::min(softMin, b[0]);
        }
        CHECK(rawMin < 0.f);
        CHECK(softMin >= 0.f);

        // Facing the sun barely changes: band 0 is untouched
        const float up[3] = {0.f, 1.f, 0.f};
        float       rawUp[3], softUp[3];
        NoxEnvEvalSh(raw, up, rawUp);
        NoxEnvEvalSh(soft, up, softUp);
        CHECK(softUp[0] == doctest::Approx(rawUp[0]).epsilon(0.2));
    }

    TEST_CASE("ClampRadiance caps the brightest channel and keeps the hue") {
        Image image;
        image.width  = 2;
        image.height = 1;
        image.rgb    = {100.f, 50.f, 10.f, 1.f, 2.f, 3.f};
        ClampRadiance(image, 20.f);
        CHECK(image.rgb[0] == doctest::Approx(20.f));
        CHECK(image.rgb[1] == doctest::Approx(10.f));
        CHECK(image.rgb[2] == doctest::Approx(2.f));
        CHECK(image.rgb[3] == 1.f); // under the cap: unchanged
        ClampRadiance(image, 0.f);  // off
        CHECK(image.rgb[0] == doctest::Approx(20.f));
    }
}

TEST_SUITE("Environment - cook") {

    TEST_CASE("An .hdr cooks to a .noxenv that reads back") {
        ScratchDir dir("cook");
        std::vector<float> white(32 * 16 * 3, 1.f);
        REQUIRE(WriteHdr(dir / "sky.hdr", 32, 16, white));

        Settings settings;
        settings.faceSize    = 32;
        settings.sampleCount = 32;
        const AssetID id     = AssetID::Generate();
        REQUIRE(CookEnvironment((dir / "sky.hdr").c_str(), id, (dir / "sky.noxenv").c_str(), settings));

        NoxEnvHeader          header{};
        std::vector<uint32_t> texels;
        REQUIRE(ReadNoxEnv((dir / "sky.noxenv").c_str(), id, &header, &texels));
        CHECK(header.faceSize == 32);
        CHECK(header.mipCount == 3);
        CHECK(header.id == id);
        CHECK(fs::file_size(dir / "sky.noxenv") == sizeof(NoxEnvHeader) + NoxEnvDataBytes(32, 3));

        // White everywhere, in the cube and in the irradiance
        for (const uint32_t face : {0u, 3u, 5u})
            for (const uint32_t mip : {0u, 2u}) {
                float rgb[3];
                NoxEnvUnpack(texels[NoxEnvTexelOffset(32, 3, face, mip)], rgb);
                CHECK(rgb[0] == doctest::Approx(1.f).epsilon(0.02));
            }
        const float up[3] = {0.f, 1.f, 0.f};
        float       irradiance[3];
        NoxEnvEvalSh(header.irradianceSh, up, irradiance);
        CHECK(irradiance[1] == doctest::Approx(1.f).epsilon(0.01));

        // Someone else's ID is refused
        CHECK_FALSE(ReadNoxEnv((dir / "sky.noxenv").c_str(), AssetID::Generate(), &header, nullptr));
    }

    TEST_CASE("An image that isn't 2:1 is refused and writes nothing") {
        ScratchDir dir("not_equirect");
        std::vector<float> square(16 * 16 * 3, 1.f);
        REQUIRE(WriteHdr(dir / "square.hdr", 16, 16, square));
        CHECK_FALSE(CookEnvironment((dir / "square.hdr").c_str(), AssetID::Generate(), (dir / "square.noxenv").c_str()));
        CHECK_FALSE(fs::exists(dir / "square.noxenv"));
        CHECK_FALSE(CookEnvironment((dir / "missing.hdr").c_str(), AssetID::Generate(), (dir / "x.noxenv").c_str()));
    }

    TEST_CASE("The cook takes its settings from the .meta") {
        ScratchDir dir("meta_settings");
        std::vector<float> white(32 * 16 * 3, 1.f);
        REQUIRE(WriteHdr(dir / "sky.hdr", 32, 16, white));

        AssetMeta meta;
        meta.id             = AssetID::Generate();
        meta.type           = AssetType::Environment;
        meta.envFaceSize    = 64;
        meta.envSampleCount = 16;
        REQUIRE(WriteMeta((dir / "sky.hdr.meta").c_str(), meta));

        REQUIRE(CookEnvironment((dir / "sky.hdr").c_str(), meta.id, (dir / "sky.noxenv").c_str()));
        NoxEnvHeader header{};
        REQUIRE(ReadNoxEnv((dir / "sky.noxenv").c_str(), meta.id, &header, nullptr));
        CHECK(header.faceSize == 64);
        CHECK(header.mipCount == 4);
    }

    TEST_CASE("CookSourceFile gives an .hdr an environment .meta and a .noxenv") {
        ScratchDir dir("source_file");
        std::vector<float> white(32 * 16 * 3, 0.5f);
        REQUIRE(WriteHdr(dir / "sky.hdr", 32, 16, white));

        // Small settings first, so the cook stays fast
        AssetMeta meta;
        meta.id             = AssetID::Generate();
        meta.type           = AssetType::Environment;
        meta.envFaceSize    = 32;
        meta.envSampleCount = 16;
        REQUIRE(WriteMeta((dir / "sky.hdr.meta").c_str(), meta));

        AssetID id;
        REQUIRE(CookSourceFile((dir / "sky.hdr").c_str(), (dir / "cooked").c_str(), &id));
        CHECK(id == meta.id);
        char cooked[1024];
        REQUIRE(MakeCookedPath(cooked, sizeof(cooked), (dir / "cooked").c_str(), id, AssetType::Environment));
        CHECK(std::string(cooked).ends_with(".noxenv"));
        NoxEnvHeader header{};
        CHECK(ReadNoxEnv(cooked, id, &header, nullptr));
    }
}

TEST_SUITE("Environment - meta") {

    TEST_CASE("The type has a name, an extension and a source extension") {
        CHECK(std::strcmp(AssetTypeName(AssetType::Environment), "environment") == 0);
        AssetType type = AssetType::Mesh;
        REQUIRE(AssetTypeFromName("environment", &type));
        CHECK(type == AssetType::Environment);
        REQUIRE(AssetTypeFromSourcePath("skies/Noon.HDR", &type));
        CHECK(type == AssetType::Environment);
    }

    TEST_CASE("Environment settings round-trip and are only written for environments") {
        ScratchDir dir("meta_round_trip");
        AssetMeta  meta;
        meta.id                  = AssetID::Generate();
        meta.type                = AssetType::Environment;
        meta.envFaceSize         = 1024;
        meta.envSampleCount      = 512;
        meta.envClampRadiance    = 200.f;
        meta.envSoftenIrradiance = false;
        REQUIRE(WriteMeta((dir / "a.hdr.meta").c_str(), meta));

        AssetMeta read;
        REQUIRE(ReadMeta((dir / "a.hdr.meta").c_str(), &read) == MetaReadResult::Ok);
        CHECK(read.type == AssetType::Environment);
        CHECK(read.envFaceSize == 1024);
        CHECK(read.envSampleCount == 512);
        CHECK(read.envClampRadiance == 200.f);
        CHECK_FALSE(read.envSoftenIrradiance);

        // A mesh's meta has none of these keys
        AssetMeta mesh;
        mesh.id   = AssetID::Generate();
        mesh.type = AssetType::Mesh;
        REQUIRE(WriteMeta((dir / "m.obj.meta").c_str(), mesh));
        FILE* f = nullptr;
        REQUIRE(fopen_s(&f, (dir / "m.obj.meta").c_str(), "rb") == 0);
        if (!f) return; // REQUIRE already failed; /analyze can't see that it stops here
        char text[512] = {};
        const size_t bytesRead = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        CHECK(bytesRead > 0);
        CHECK(std::string(text).find("faceSize") == std::string::npos);
    }

    TEST_CASE("Missing settings are the defaults, bad ones make the meta malformed") {
        ScratchDir dir("meta_bad");
        const std::string head = "{ \"uuid\": \"3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47\", \"type\": \"environment\", ";

        REQUIRE(WriteText(dir / "ok.meta", head + "\"metaVersion\": 1 }"));
        AssetMeta meta;
        REQUIRE(ReadMeta((dir / "ok.meta").c_str(), &meta) == MetaReadResult::Ok);
        CHECK(meta.envFaceSize == 512);
        CHECK(meta.envSampleCount == 256);
        CHECK(meta.envClampRadiance == 0.f);
        CHECK(meta.envSoftenIrradiance);

        const char* bad[] = {
            "\"faceSize\": 300, ",        // not a power of two
            "\"faceSize\": 4096, ",       // too large
            "\"faceSize\": \"512\", ",    // text
            "\"sampleCount\": 8, ",       // too few
            "\"clampRadiance\": -1, ",    // negative
            "\"softenIrradiance\": 1, ",  // not a bool
        };
        for (const char* setting : bad) {
            CAPTURE(setting);
            REQUIRE(WriteText(dir / "bad.meta", head + setting + "\"metaVersion\": 1 }"));
            CHECK(ReadMeta((dir / "bad.meta").c_str(), &meta) == MetaReadResult::Malformed);
        }

        AssetMeta out;
        out.id          = AssetID::Generate();
        out.type        = AssetType::Environment;
        out.envFaceSize = 100;
        CHECK_FALSE(WriteMeta((dir / "refused.meta").c_str(), out));
    }
}