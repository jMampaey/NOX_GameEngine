#include <doctest/doctest.h>
#include "engine_host.hpp"
#include "game_context.hpp"
#include "i_game_module.hpp"
#include "math.hpp"
#include "module_loader.hpp"
#include "play_session.hpp"
#include "render_system.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <filesystem>
#include <memory>
#include <psapi.h>
#include <string>

// ── EngineHost soak (Phase 22, Step 5) ─────────────────────────────────────
//
// What nox_game.exe does, measured for handle leaks.
//
// One D3D12 device per process. Creating a device costs ~2 process handles
// that the D3D12 runtime / GPU driver keep until the process exits, even
// after every reference is released — measured 2026-10-07 in Debug AND
// Release (so not the debug layer), and reproduced with a bare
// D3D12CreateDevice (the last test). Every Nox host creates exactly one
// device, so that cost is paid once. The soak is therefore split:
//
//   1. Play cycles on ONE boot — strict: game.dll load / Init / Shutdown /
//      unload, a scene with physics bodies, 60 frames ending in PresentView,
//      the scene cleared. Everything the runtime repeats per level / session.
//   2. Full boot / shutdown cycles — every module DLL freed each round. The
//      allowance is the measured per-device cost; anything above it is ours.
//   3. A bare D3D12 device, reported (MESSAGE), as the evidence for 2.
//
// Needs a GPU and a desktop: when the first boot fails (headless runner) the
// tests return without checking anything, like the integrated soak.

namespace {

constexpr int   kPlayCycles      = 40;
constexpr int   kBootCycles      = 15;
constexpr int   kWarmupCycles    = 3;
constexpr int   kFramesPerCycle  = 60;
constexpr float kDt              = 1.f / 60.f;
constexpr long  kHandleMargin    = 10; // same as the other soaks
constexpr long  kDeviceHandles   = 3;  // per D3D12 device the runtime keeps (measured 2, one spare)

DWORD HandleCount() {
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return count;
}

bool StartHost(EngineHost& host) {
    EngineHostDesc desc;
    desc.windowTitle   = "Nox EngineHost soak";
    desc.width         = 256;
    desc.height        = 256;
    desc.loadScripting = false; // the runtime's configuration
    desc.loadDebugDraw = false;
    if (!host.Start(desc)) return false;

    const std::string cooked = (std::filesystem::temp_directory_path() / "nox_engine_host_soak").string();
    host.InitAssetRegistries(cooked.c_str());
    return true;
}

// A dynamic box above a static floor: bodies to create, step and destroy
void BuildScene(IScene* scene) {
    const EntityID floor = scene->CreateEntity("Floor");
    RigidBodyDesc  ground;
    ground.motion      = MotionType::Static;
    ground.halfExtents = {10.f, 0.5f, 10.f};
    scene->SetRigidBody(floor, &ground);

    const EntityID box = scene->CreateEntity("Box");
    scene->SetLocalPosition(box, {0.f, 5.f, 0.f});
    RigidBodyDesc falling;
    scene->SetRigidBody(box, &falling);
}

// One play cycle on a running host: game.dll and a scene in, 60 frames, all out
void PlayCycle(EngineHost& host, const ViewHandle view, bool* gameLoaded) {
    IRenderer* renderer = host.Renderer();

    // game.dll the way nox_game.exe loads it (Decision G)
    auto         gameModule = std::make_unique<ScopedModule<IGameModule>>();
    IGameModule* game       = nullptr;
    if (gameModule->Load("game.dll", "CreateGame", "DestroyGame")) {
        const GameContext ctx = host.MakeGameContext();
        REQUIRE(ctx.FirstMissing() == nullptr);
        game = gameModule->Create();
        REQUIRE(game != nullptr);
        REQUIRE(game->Init(ctx));
        *gameLoaded = true;
    }

    BuildScene(host.Scene());
    PlaySession session;
    session.SetPhysicsSettings({0.f, -9.8f, 0.f}, 60);
    CHECK(session.Begin(host.Scene(), host.Physics()) == 2);

    for (int frame = 0; frame < kFramesPerCycle; ++frame) {
        host.Platform()->PollEvents();
        host.Audio()->Update();
        host.FlushAssets();

        renderer->BeginFrame();
        renderer->Clear(0.f, 0.f, 0.f);
        session.Tick(kDt, game);
        renderer->BeginView(view);
        const mat4 identity = Math::Identity();
        renderer->SetCamera(identity, identity);
        RenderSystem::Draw(host.Scene(), &host.meshes, &host.materials, &host.textures, renderer);
        renderer->EndView();
        renderer->PresentView(view);
        renderer->EndFrame();
    }

    // The box fell: physics really ran
    vec3 position, rotation, scale;
    host.Scene()->GetLocalTransform(host.Scene()->FindEntityByName("Box"), &position, &rotation, &scale);
    CHECK(position.y < 5.f);

    // nox_game.exe's shutdown order, then a clean scene for the next cycle
    session.End();
    if (game) {
        game->Shutdown();
        host.components.UnregisterAllOwnedBy(ComponentOwner::Game);
        gameModule->Destroy(game);
    }
    gameModule.reset();
    host.Scene()->Clear();
}

} // namespace

TEST_SUITE("Soak - EngineHost (requires GPU)") {

    TEST_CASE("40 play cycles on one boot leak no handles") {
        EngineHost host;
        if (!StartHost(host)) return; // headless: nothing to measure

        const ViewHandle view = host.Renderer()->CreateView(host.Width(), host.Height());
        REQUIRE(view != INVALID_VIEW);

        DWORD handlesWarm = 0;
        bool  gameLoaded  = false;
        for (int cycle = 0; cycle < kPlayCycles; ++cycle) {
            CAPTURE(cycle);
            if (cycle == kWarmupCycles) handlesWarm = HandleCount();
            PlayCycle(host, view, &gameLoaded);
        }
        const DWORD handlesEnd = HandleCount();

        host.Shutdown();
        CHECK(gameLoaded); // game.dll is built with the soak target: it must have been exercised
        CHECK(static_cast<long>(handlesEnd) <= static_cast<long>(handlesWarm) + kHandleMargin);
    }

    TEST_CASE("15 full boots: only the D3D12 runtime's per-device handles stay") {
        DWORD handlesWarm = 0;
        bool  gameLoaded  = false;

        for (int boot = 0; boot < kBootCycles; ++boot) {
            CAPTURE(boot);
            if (boot == kWarmupCycles) handlesWarm = HandleCount();
            {
                EngineHost host;
                const bool started = StartHost(host);
                if (!started && boot == 0) return; // headless
                REQUIRE(started);                  // it started once, so it must start every time

                const ViewHandle view = host.Renderer()->CreateView(host.Width(), host.Height());
                REQUIRE(view != INVALID_VIEW);
                PlayCycle(host, view, &gameLoaded);
                host.Shutdown();
            } // host destroyed: every module DLL freed
        }

        const long boots   = kBootCycles - kWarmupCycles;
        const long allowed = static_cast<long>(handlesWarm) + boots * kDeviceHandles + kHandleMargin;
        CHECK(gameLoaded);
        CHECK(static_cast<long>(HandleCount()) <= allowed);
    }

    TEST_CASE("Reference - handles a bare D3D12 device keeps per creation") {
        // Not our code at all: D3D12CreateDevice + Release, nothing else. The
        // number reported here is the allowance the boot test above uses.
        const HMODULE d3d12 = LoadLibraryA("d3d12.dll");
        if (!d3d12) return;
        using CreateDeviceFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
        const auto createDevice = reinterpret_cast<CreateDeviceFn>(GetProcAddress(d3d12, "D3D12CreateDevice"));
        if (!createDevice) {
            FreeLibrary(d3d12);
            return;
        }

        auto once = [createDevice] {
            ID3D12Device* device = nullptr;
            if (FAILED(createDevice(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device),
                                    reinterpret_cast<void**>(&device))) || !device)
                return false;
            device->Release();
            return true;
        };

        for (int i = 0; i < kWarmupCycles; ++i)
            if (!once()) {
                FreeLibrary(d3d12);
                return; // no D3D12 device here
            }
        const DWORD before = HandleCount();
        for (int i = 0; i < 20; ++i) once();
        const long grown = static_cast<long>(HandleCount()) - static_cast<long>(before);
        FreeLibrary(d3d12);

        const std::string text = "bare D3D12 device: +" + std::to_string(grown) + " handles over 20 creations";
        MESSAGE(doctest::String(text.c_str()));
        CHECK(grown <= 20 * kDeviceHandles); // the allowance above must cover what D3D12 itself keeps
    }
}
