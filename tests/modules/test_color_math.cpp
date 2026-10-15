#include <doctest/doctest.h>
#include "color_math.hpp"

// ── Colour math (roadmap: Lighting, step 2) ────────────────────────────────
// The CPU copy of shaders/color_common.hlsl: the sRGB transfer functions and
// the ACES tonemap curve the tonemap pass applies to every view.

namespace cm = nox::render;

TEST_SUITE("ColorMath") {

    TEST_CASE("sRGB decode matches known values") {
        CHECK(cm::SrgbToLinear(0.f) == 0.f);
        CHECK(cm::SrgbToLinear(1.f) == doctest::Approx(1.f));
        CHECK(cm::SrgbToLinear(0.5f) == doctest::Approx(0.214041f).epsilon(1e-4));
        CHECK(cm::SrgbToLinear(0.04f) == doctest::Approx(0.04f / 12.92f)); // the linear toe
    }

    TEST_CASE("sRGB encode and decode round-trip") {
        for (int i = 0; i <= 255; ++i) {
            const float c = static_cast<float>(i) / 255.f;
            CAPTURE(i);
            CHECK(cm::LinearToSrgb(cm::SrgbToLinear(c)) == doctest::Approx(c).epsilon(1e-4));
        }
    }

    TEST_CASE("The sRGB curve is continuous where its two pieces meet") {
        const float below = cm::SrgbToLinear(0.04045f);
        const float above = cm::SrgbToLinear(0.04046f);
        CHECK(above >= below);
        CHECK(above - below < 1e-5f);
    }

    TEST_CASE("ACES maps black to black and white to about 0.8") {
        CHECK(cm::AcesFitted(0.f) == 0.f);
        CHECK(cm::AcesFitted(1.f) == doctest::Approx(0.80380f).epsilon(1e-4));
    }

    TEST_CASE("ACES is monotonic and never leaves 0 to 1") {
        float previous = 0.f;
        for (float x = 0.f; x <= 64.f; x += 0.05f) {
            const float y = cm::AcesFitted(x);
            CAPTURE(x);
            CHECK(y >= previous);
            CHECK(y >= 0.f);
            CHECK(y <= 1.f);
            previous = y;
        }
        CHECK(cm::AcesFitted(1000.f) == doctest::Approx(1.f));
        CHECK(cm::AcesFitted(-5.f) == 0.f); // negative light clamps
    }

    TEST_CASE("Exposure doubles per EV") {
        CHECK(cm::ExposureScale(0.f) == 1.f);
        CHECK(cm::ExposureScale(1.f) == doctest::Approx(2.f));
        CHECK(cm::ExposureScale(-2.f) == doctest::Approx(0.25f));
    }

    TEST_CASE("More exposure is brighter on screen") {
        CHECK(cm::TonemapToDisplay(0.18f, 1.f) > cm::TonemapToDisplay(0.18f, 0.f));
        CHECK(cm::TonemapToDisplay(0.18f, -1.f) < cm::TonemapToDisplay(0.18f, 0.f));
        // Middle grey lands mid-screen at 0 EV, not crushed or blown out
        const float grey = cm::TonemapToDisplay(0.18f, 0.f);
        CHECK(grey > 0.4f);
        CHECK(grey < 0.7f);
    }
}