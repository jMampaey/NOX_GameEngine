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
#include <dxgi1_6.h>
#include <filesystem>
#include <memory>
#include <psapi.h>
#include <string>

// ── EngineHost soak (Phase 22, Step 5) ─────────────────────────────────────
//
// What nox_game.exe does, measured for handle leaks.
//
// Creating a D3D12 device and a command queue on the GPU the renderer uses
// keeps ~2 process handles until the process exits, even after every
// reference is released. Measured 2026-10-08 on an RTX 4080 Laptop GPU
// (high-performance adapter): a bare device alone +0, device + command queue
// +2 per creation, the default adapter +0 — the driver's, not Nox's. Every
// Nox host creates one device, so it costs that once. The cost differs per
// GPU and driver, so the boot test MEASURES it (DriverHandlesPerDevice, the
// renderer's adapter + a queue, no Nox code) instead of assuming a number.
// The soak is therefore split:
//
//   1. Play cycles on ONE boot — strict: game.dll load / Init / Shutdown /
//      unload, a scene with physics bodies, 60 frames ending in PresentView,
//      the scene cleared. Everything the runtime repeats per level / session.
//   2. Full boot / shutdown cycles — every module DLL freed each round. The
//      allowance is the per-device cost measured right before; anything
//      above it is ours.
//   3. The driver reference on its own, reported (MESSAGE).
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
constexpr int   kReferenceRounds = 20;
constexpr long  kBootHeadroom    = 1;  // per boot, on top of the measured driver cost (see the boot test)

DWORD HandleCount() {
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return count;
}

// Handles the GPU driver keeps per renderer-like device, with no Nox code:
// a window, a device on the high-performance adapter (as the renderer picks
// it), a command queue, a flip-model swap chain, a few presents, a fence wait,
// everything released. Rounded up per device; -1 if D3D12 isn't available.
long DriverHandlesPerDevice() {
    const HMODULE d3d12 = LoadLibraryA("d3d12.dll");
    const HMODULE dxgi  = LoadLibraryA("dxgi.dll");
    if (!d3d12 || !dxgi) return -1;
    using CreateDeviceFn  = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    using CreateFactoryFn = HRESULT(WINAPI*)(UINT, REFIID, void**);
    const auto createDevice  = reinterpret_cast<CreateDeviceFn>(GetProcAddress(d3d12, "D3D12CreateDevice"));
    const auto createFactory = reinterpret_cast<CreateFactoryFn>(GetProcAddress(dxgi, "CreateDXGIFactory2"));
    if (!createDevice || !createFactory) return -1;

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXA wc   = {};
        wc.cbSize        = sizeof(wc);
        wc.lpfnWndProc   = DefWindowProcA;
        wc.hInstance     = GetModuleHandleA(nullptr);
        wc.lpszClassName = "NoxDriverReference";
        if (!RegisterClassExA(&wc)) return -1;
        registered = true;
    }

    const auto once = [&] {
        const HWND window = CreateWindowExA(0, "NoxDriverReference", "reference", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                                            CW_USEDEFAULT, 64, 64, nullptr, nullptr, GetModuleHandleA(nullptr),
                                            nullptr);
        if (!window) return false;

        IDXGIFactory6*      factory = nullptr;
        IDXGIAdapter1*      adapter = nullptr;
        ID3D12Device*       device  = nullptr;
        ID3D12CommandQueue* queue   = nullptr;
        IDXGISwapChain1*    swap    = nullptr;
        ID3D12Fence*        fence   = nullptr;
        const HANDLE        event   = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        bool ok = event && SUCCEEDED(createFactory(0, __uuidof(IDXGIFactory6), reinterpret_cast<void**>(&factory)));
        if (ok)
            factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1),
                                                reinterpret_cast<void**>(&adapter));
        if (ok)
            ok = SUCCEEDED(createDevice(adapter, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device),
                                        reinterpret_cast<void**>(&device)));
        if (ok) {
            D3D12_COMMAND_QUEUE_DESC desc = {};
            desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            ok = SUCCEEDED(device->CreateCommandQueue(&desc, __uuidof(ID3D12CommandQueue),
                                                      reinterpret_cast<void**>(&queue))) &&
                 SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence),
                                               reinterpret_cast<void**>(&fence)));
        }
        if (ok) {
            DXGI_SWAP_CHAIN_DESC1 desc = {};
            desc.Width       = 64;
            desc.Height      = 64;
            desc.Format      = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc  = {1, 0};
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            ok = SUCCEEDED(factory->CreateSwapChainForHwnd(queue, window, &desc, nullptr, nullptr, &swap));
        }
        if (ok) {
            for (int i = 0; i < 3; ++i) swap->Present(0, 0);
            queue->Signal(fence, 1);
            if (fence->GetCompletedValue() < 1) {
                fence->SetEventOnCompletion(1, event);
                WaitForSingleObject(event, 5000);
            }
        }
        if (swap) swap->Release();
        if (fence) fence->Release();
        if (queue) queue->Release();
        if (device) device->Release();
        if (adapter) adapter->Release();
        if (factory) factory->Release();
        if (event) CloseHandle(event);
        DestroyWindow(window);
        return ok;
    };

    for (int i = 0; i < kWarmupCycles; ++i)
        if (!once()) return -1;
    const DWORD before = HandleCount();
    for (int i = 0; i < kReferenceRounds; ++i) once();
    const long grown = static_cast<long>(HandleCount()) - static_cast<long>(before);
    return grown <= 0 ? 0 : (grown + kReferenceRounds - 1) / kReferenceRounds;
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
    session.SetAnimation(&host.animation); // as nox_game.exe does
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
        RenderSystem::Draw(host.Scene(), &host.meshes, &host.materials, &host.textures, renderer,
                           &host.animation.Poses());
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

    TEST_CASE("15 full boots: only the GPU driver's per-device handles stay") {
        // Measured first, on its own, so it doesn't count against the boots
        const long perDevice = DriverHandlesPerDevice();
        if (perDevice < 0) return; // no D3D12 here
        CAPTURE(perDevice);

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
        // + 1 per boot: a real boot does more GPU work than the reference
        // (views, textures, 60 presented frames). Measured 2026-10-08:
        // reference 4 per device, boots ~5 per boot. Anything leaking per
        // boot in our code is still caught once it passes ~1 handle.
        const long allowed = static_cast<long>(handlesWarm) + boots * (perDevice + kBootHeadroom) + kHandleMargin;
        CHECK(gameLoaded);
        CHECK(static_cast<long>(HandleCount()) <= allowed);
    }

    TEST_CASE("Reference - handles the GPU driver keeps per D3D12 device and queue") {
        // Not our code: the measurement the boot test above uses as its allowance
        const long perDevice = DriverHandlesPerDevice();
        if (perDevice < 0) return;
        const std::string text = "GPU driver: " + std::to_string(perDevice) +
                                 " handle(s) kept per renderer-like D3D12 device (high-performance adapter, queue, swap chain, presents)";
        MESSAGE(doctest::String(text.c_str()));
        CHECK(perDevice <= 8); // a sanity bound: more would hide real leaks in the boot test
    }
}