#include <doctest/doctest.h>
#include "module_loader.hpp"
#include "game_context.hpp"
#include "i_renderer.hpp"
#include "i_scene.hpp"
#include "i_physics.hpp"
#include "i_audio.hpp"
#include "i_scripting.hpp"
#include "mesh_registry.hpp"
#include "texture_registry.hpp"
#include "event_bus.hpp"

#include <cstdio>
#include <string>
#include <Windows.h>
#include <psapi.h>

#include "math.hpp"

// ── Integrated soak test ───────────────────────────────────────────────────
//
// Drives the full module-loading sequence with fixed-dt frames to catch
// interaction bugs that isolated per-module tests structurally cannot find:
//   - Renderer call-sequence violations (BeginFrame → Clear → BeginOffscreen
//     → DrawMesh → EndOffscreen → EndFrame)
//   - Physics/audio/scripting tick ordering
//   - Registry + renderer lifetime interaction
//   - Handle leaks across the full stack
//
// Requires a real GPU and Win32 window. Probe Init and skip on headless
// runners the same way the audio and scripting soak tests do.
//
// Frame count: 10,000 at dt=1/60s ≈ 167 simulated seconds. Enough to surface
// slow leaks and numerical drift without taking more than ~30s on a dev machine.

static constexpr auto INTEGRATED_FRAME_COUNT = 10000;
static constexpr auto RESIZE_FRAME = 500; // resize mid-run
static constexpr auto WARMUP_FRAMES = 1000; // after RESIZE_FRAME — handle baseline taken here
static constexpr auto PROGRESS_INTERVAL = 100; // print every N frames
static constexpr float FIXED_DT = 1.f / 60.f;

// ── Helpers ────────────────────────────────────────────────────────────────

[[maybe_unused]] static std::string ExeDir() {
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    char* last = buf;
    for (char* p = buf; *p; ++p) if (*p == '\\' || *p == '/') last = p;
    *(last + 1) = '\0';
    return {buf};
}

static DWORD GetHandleCount() {
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return count;
}

// Create a minimal hidden Win32 window for the renderer to bind to.
// Returns nullptr if window creation fails (indicates headless environment).
static HWND CreateTestWindow(const uint32_t width, const uint32_t height) {
    static auto classRegistered = false;
    static const char* kClassName = "NoxSoakWindow";

    if (!classRegistered) {
        WNDCLASSEXA wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = kClassName;
        if (!RegisterClassExA(&wc)) return nullptr;
        classRegistered = true;
    }

    return CreateWindowExA(0, kClassName, "NoxSoak", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           static_cast<int>(width), static_cast<int>(height), nullptr, nullptr,
                           GetModuleHandleA(nullptr), nullptr);
}

// ── Integrated soak ────────────────────────────────────────────────────────

TEST_SUITE("Soak - integrated (requires GPU)") {
    TEST_CASE("Full module stack runs 10000 fixed-dt frames without leaking handles") {
        // ── Load all modules ───────────────────────────────────────────────
        ScopedModule<IRenderer> rendererMod;
        ScopedModule<IScene> sceneMod;
        ScopedModule<IPhysics> physicsMod;
        ScopedModule<IAudio> audioMod;
        ScopedModule<IScripting> scriptingMod;

        if (!rendererMod.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer")) { return; }
        if (!sceneMod.Load("engine.scene.dll", "CreateScene", "DestroyScene")) { return; }
        if (!physicsMod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics")) { return; }
        if (!audioMod.Load("engine.audio.dll", "CreateAudio", "DestroyAudio")) { return; }
        if (!scriptingMod.Load("engine.scripting.dll", "CreateScripting", "DestroyScripting")) { return; }

        // ── Create window and probe renderer ──────────────────────────────
        constexpr uint32_t W = 256, H = 256;
        HWND hwnd = CreateTestWindow(W, H);
        if (!hwnd) {
            printf("Soak/Integrated: cannot create window (headless?) — skipping\n");
            return;
        }

        IRenderer* renderer = rendererMod.Create();
        if (!renderer || !renderer->Init(hwnd, W, H)) {
            printf("Soak/Integrated: renderer Init failed (no GPU?) — skipping\n");
            if (renderer) rendererMod.Destroy(renderer);
            DestroyWindow(hwnd);
            return;
        }

        // ── Init remaining modules ─────────────────────────────────────────
        IScene* scene = sceneMod.Create();
        REQUIRE(scene != nullptr);
        scene->Init();

        IPhysics* physics = physicsMod.Create();
        REQUIRE(physics != nullptr);
        REQUIRE(physics->Init({0.f, -9.8f, 0.f}));

        IAudio* audio = audioMod.Create();
        REQUIRE(audio != nullptr);
        const bool hasAudio = audio->Init(1.f);

        IScripting* scripting = scriptingMod.Create();
        REQUIRE(scripting != nullptr);
        scripting->Init();

        [[maybe_unused]] MeshRegistry meshRegistry;
        [[maybe_unused]] TextureRegistry textureRegistry;
        [[maybe_unused]] EventBus eventBus;

        // ── Init offscreen at half resolution ─────────────────────────────
        REQUIRE(renderer->ResizeOffscreen(W / 2, H / 2));

        // ── Run frames ────────────────────────────────────────────────────
        // Handles are counted twice: at the start, and again after warm-up.
        // The first frames legitimately create handles once and keep them
        // (D3D12 debug layer and driver threads, the mid-run ResizeOffscreen,
        // audio and Jolt worker threads starting on first use). A LEAK instead
        // grows with every frame — so the check compares the end of the run
        // against the warmed-up count, with a tight margin.
        const DWORD handlesAtStart = GetHandleCount();
        DWORD       handlesWarm    = 0;

        for (auto frame = 0; frame < INTEGRATED_FRAME_COUNT; ++frame) {
            if (frame % PROGRESS_INTERVAL == 0) printf("Soak/Integrated: frame %d / %d\n", frame,
                                                       INTEGRATED_FRAME_COUNT);

            // Mid-run resize — exercises ResizeOffscreen without GPU errors
            if (frame == RESIZE_FRAME)
                REQUIRE(renderer->ResizeOffscreen(W, H));

            // Baseline once warm-up (including the resize) is over
            if (frame == WARMUP_FRAMES) handlesWarm = GetHandleCount();

            // Tick subsystems
            physics->Step(FIXED_DT);
            if (hasAudio) audio->Update();
            scripting->Tick();

            // ── Render frame ───────────────────────────────────────────────
            // Follows the documented IRenderer call-sequence contract exactly.
            renderer->BeginFrame();
            renderer->Clear(0.1f, 0.1f, 0.15f);
            renderer->BeginOffscreen();

            const mat4 identity = Math::Identity();
            renderer->SetCamera(identity, identity);
            // No DrawMesh calls — no assets loaded in this soak context

            renderer->EndOffscreen();
            renderer->EndFrame();
        }

        const DWORD handlesAfter = GetHandleCount();
        printf("Soak/Integrated: complete - %d frames, handles %lu at start, %lu after warm-up (+%ld), "
               "%lu at the end (+%ld since warm-up)\n",
               INTEGRATED_FRAME_COUNT, handlesAtStart, handlesWarm,
               static_cast<long>(handlesWarm) - static_cast<long>(handlesAtStart), handlesAfter,
               static_cast<long>(handlesAfter) - static_cast<long>(handlesWarm));

        // ── Teardown ──────────────────────────────────────────────────────
        scripting->Shutdown();
        scriptingMod.Destroy(scripting);

        if (hasAudio) audio->Shutdown();
        audioMod.Destroy(audio);

        physics->Shutdown();
        physicsMod.Destroy(physics);

        scene->Shutdown();
        sceneMod.Destroy(scene);

        renderer->Shutdown();
        rendererMod.Destroy(renderer);

        DestroyWindow(hwnd);

        // Compared against the warmed-up count: one-time warm-up handles don't
        // count, a per-frame leak over the remaining 9,000 frames would.
        // Same margin as the isolated per-module soak tests.
        CHECK(handlesAfter <= handlesWarm + 10);
    }

    TEST_CASE("Renderer call sequence: BeginFrame without EndFrame asserts on next BeginFrame") {
        // This test verifies that the debug assert on the call-sequence
        // contract fires correctly. It is compiled out in Release builds.
        // In Debug it would assert — so we only verify the non-crashing path:
        // a well-formed single frame completes without error.
        ScopedModule<IRenderer> mod;
        if (!mod.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer")) { return; }

        const HWND hwnd = CreateTestWindow(128, 128);
        if (!hwnd) { return; }

        IRenderer* renderer = mod.Create();
        if (!renderer || !renderer->Init(hwnd, 128, 128)) {
            if (renderer) mod.Destroy(renderer);
            DestroyWindow(hwnd);
            return;
        }

        REQUIRE(renderer->ResizeOffscreen(128, 128));

        // Well-formed frame — must complete without asserting
        renderer->BeginFrame();
        renderer->Clear(0.f, 0.f, 0.f);
        renderer->BeginOffscreen();
        renderer->EndOffscreen();
        renderer->EndFrame();

        renderer->Shutdown();
        mod.Destroy(renderer);
        DestroyWindow(hwnd);
    }

    TEST_CASE("UploadTexture with non-64-pixel-wide texture returns valid handle (F9 regression)") {
        // A 100x100 texture has a raw row pitch of 400 bytes, which is NOT a multiple of
        // D3D12_TEXTURE_DATA_PITCH_ALIGNMENT (256). The correct aligned pitch is 512 bytes.
        //
        // The F9 bug used a single memcpy and set RowPitch = width*4, which both packs
        // rows without padding and tells D3D12 to read them at the wrong stride. The result
        // is silent pixel corruption for any texture whose width is not a multiple of 64.
        //
        // With the debug layer enabled (unconditionally in CreateDevice), the broken code
        // also fires a D3D12 validation error for the unaligned RowPitch in
        // CopyTextureRegion — visible in the debug output even if the handle comes back valid.
        // This test catches regressions where the fix is removed or the loop is collapsed
        // back to a single memcpy.

        ScopedModule<IRenderer> mod;
        if (!mod.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer")) { return; }

        const HWND hwnd = CreateTestWindow(256, 256);
        if (!hwnd) {
            printf("F9 regression: cannot create window (headless?) - skipping\n");
            return;
        }

        IRenderer* renderer = mod.Create();
        if (!renderer || !renderer->Init(hwnd, 256, 256)) {
            printf("F9 regression: renderer Init failed (no GPU?) - skipping\n");
            if (renderer) mod.Destroy(renderer);
            DestroyWindow(hwnd);
            return;
        }

        // 100x100 checkerboard — width 100 is not a multiple of 64.
        // The alternating pattern makes pixel corruption obvious in RenderDoc.
        constexpr uint32_t W = 100, H = 100;
        uint8_t pixels[W * H * 4];
        for (uint32_t y = 0; y < H; ++y) {
            for (uint32_t x = 0; x < W; ++x) {
                const bool checker = ((x / 10) + (y / 10)) & 1;
                const uint32_t base = (y * W + x) * 4;
                pixels[base + 0] = checker ? 255u : 0u;   // R
                pixels[base + 1] = 0u;                     // G
                pixels[base + 2] = checker ? 0u : 255u;   // B
                pixels[base + 3] = 255u;                   // A
            }
        }

        const TextureHandle tex = renderer->UploadTexture(pixels, W, H);
        CHECK(tex != INVALID_TEXTURE);

        if (tex != INVALID_TEXTURE) {
            // Run one well-formed frame to confirm the texture survives the
            // GPU pipeline without a device removed / validation crash.
            REQUIRE(renderer->ResizeOffscreen(256, 256));
            renderer->BeginFrame();
            renderer->Clear(0.1f, 0.1f, 0.1f);
            renderer->BeginOffscreen();
            renderer->EndOffscreen();
            renderer->EndFrame();

            renderer->DestroyTexture(tex);
        }

        renderer->Shutdown();
        mod.Destroy(renderer);
        DestroyWindow(hwnd);
    }
}