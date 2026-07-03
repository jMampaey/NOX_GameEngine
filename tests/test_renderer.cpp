#include <doctest/doctest.h>
#include "i_renderer.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

// Load the renderer DLL and resolve factory functions for each test.
// We do this manually rather than linking against engine.renderer directly
// because the renderer is a SHARED library — its internals aren't exposed.
struct RendererFixture
{
    using FnCreate  = IRenderer*(*)();
    using FnDestroy = void(*)(IRenderer*);

    HMODULE   lib     = nullptr;
    FnCreate  create  = nullptr;
    FnDestroy destroy = nullptr;
    bool      valid   = false;

    RendererFixture()
    {
        lib = LoadLibraryA("engine.renderer.dll");
        if (!lib) return;

        create  = reinterpret_cast<FnCreate> (GetProcAddress(lib, "CreateRenderer"));
        destroy = reinterpret_cast<FnDestroy>(GetProcAddress(lib, "DestroyRenderer"));
        valid   = create && destroy;
    }

    ~RendererFixture()
    {
        if (lib) FreeLibrary(lib);
    }
};

TEST_SUITE("Renderer — DLL boundary")
{
    TEST_CASE("DLL loads and factory functions resolve")
    {
        RendererFixture f;
        CHECK(f.lib     != nullptr);
        CHECK(f.create  != nullptr);
        CHECK(f.destroy != nullptr);
    }

    TEST_CASE("CreateRenderer returns a non-null pointer")
    {
        RendererFixture f;
        REQUIRE(f.valid);

        IRenderer* renderer = f.create();
        CHECK(renderer != nullptr);
        f.destroy(renderer);
    }

    TEST_CASE("Init fails gracefully with a null window handle")
    {
        RendererFixture f;
        REQUIRE(f.valid);

        IRenderer* renderer = f.create();
        REQUIRE(renderer != nullptr);

        // Passing nullptr as the window handle should return false, not crash
        bool result = renderer->Init(nullptr, 1280, 720);
        CHECK_FALSE(result);

        f.destroy(renderer);
    }

    TEST_CASE("Init fails gracefully with zero dimensions")
    {
        RendererFixture f;
        REQUIRE(f.valid);

        IRenderer* renderer = f.create();
        REQUIRE(renderer != nullptr);

        bool result = renderer->Init(nullptr, 0, 0);
        CHECK_FALSE(result);

        f.destroy(renderer);
    }

    TEST_CASE("Shutdown is safe to call without Init")
    {
        RendererFixture f;
        REQUIRE(f.valid);

        IRenderer* renderer = f.create();
        REQUIRE(renderer != nullptr);

        // Should not crash — Shutdown on an uninitialised renderer must be safe
        renderer->Shutdown();
        f.destroy(renderer);
    }

    TEST_CASE("DestroyRenderer is safe to call after Shutdown")
    {
        RendererFixture f;
        REQUIRE(f.valid);

        IRenderer* renderer = f.create();
        REQUIRE(renderer != nullptr);
        renderer->Shutdown();

        // Double-cleanup should not crash
        f.destroy(renderer);
    }
}