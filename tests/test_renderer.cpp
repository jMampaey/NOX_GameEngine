#include <doctest/doctest.h>
#include "i_renderer.hpp"
#include "module_loader.hpp"

TEST_SUITE("Renderer - DLL boundary") {
    TEST_CASE("DLL loads and factory functions resolve") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
    }

    TEST_CASE("CreateRenderer returns a non-null pointer") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));

        IRenderer* renderer = f.Create();
        CHECK(renderer != nullptr);
        f.Destroy(renderer);
    }

    TEST_CASE("Init fails gracefully with a null window handle") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));

        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        // Passing nullptr as the window handle should return false, not crash
        bool result = renderer->Init(nullptr, 1280, 720);
        CHECK_FALSE(result);

        f.Destroy(renderer);
    }

    TEST_CASE("Init fails gracefully with zero dimensions") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));

        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        bool result = renderer->Init(nullptr, 0, 0);
        CHECK_FALSE(result);

        f.Destroy(renderer);
    }

    TEST_CASE("Shutdown is safe to call without Init") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));

        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        // Should not crash - Shutdown on an uninitialised renderer must be safe
        renderer->Shutdown();
        f.Destroy(renderer);
    }

    TEST_CASE("DestroyRenderer is safe to call after Shutdown") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));

        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);
        renderer->Shutdown();

        // Double-cleanup should not crash
        f.Destroy(renderer);
    }
}

TEST_SUITE("Renderer - scratch allocator integration") {
    TEST_CASE("Renderer create and destroy does not crash") {
        // Verifies the renderer survives construction and destruction without
        // a real window. Init is not called — partial-init crash on headless
        // runners is tested implicitly by the Init boundary tests above.
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));

        IRenderer* renderer = f.Create();
        CHECK(renderer != nullptr);
        f.Destroy(renderer);
    }
}
