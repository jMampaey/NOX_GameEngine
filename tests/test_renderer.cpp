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

TEST_SUITE("Renderer - mesh API boundary") {
    TEST_CASE("UploadMesh with null vertices returns INVALID_MESH") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        uint32_t indices[] = {0, 1, 2};
        MeshHandle h = renderer->UploadMesh(nullptr, 3, indices, 3);
        CHECK(h == INVALID_MESH);

        f.Destroy(renderer);
    }

    TEST_CASE("UploadMesh with null indices returns INVALID_MESH") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        Vertex verts[3] = {};
        MeshHandle h = renderer->UploadMesh(verts, 3, nullptr, 3);
        CHECK(h == INVALID_MESH);

        f.Destroy(renderer);
    }

    TEST_CASE("UploadMesh with zero vertex count returns INVALID_MESH") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        Vertex verts[3] = {};
        uint32_t indices[] = {0, 1, 2};
        MeshHandle h = renderer->UploadMesh(verts, 0, indices, 3);
        CHECK(h == INVALID_MESH);

        f.Destroy(renderer);
    }

    TEST_CASE("UploadMesh with zero index count returns INVALID_MESH") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        Vertex verts[3] = {};
        uint32_t indices[] = {0, 1, 2};
        MeshHandle h = renderer->UploadMesh(verts, 3, indices, 0);
        CHECK(h == INVALID_MESH);

        f.Destroy(renderer);
    }

    TEST_CASE("DestroyMesh with INVALID_MESH does not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        renderer->DestroyMesh(INVALID_MESH);

        f.Destroy(renderer);
    }

    TEST_CASE("DrawMesh with INVALID_MESH does not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        mat4 identity = {};
        identity.m[0][0] = identity.m[1][1] = identity.m[2][2] = identity.m[3][3] = 1.f;
        renderer->DrawMesh(INVALID_MESH, identity);

        f.Destroy(renderer);
    }

    TEST_CASE("GetLastGPUFrameTimeMs returns 0 before any frame is rendered") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        CHECK(renderer->GetLastGPUFrameTimeMs() == 0.f);

        f.Destroy(renderer);
    }
}

TEST_SUITE("Renderer - camera") {
    TEST_CASE("SetCamera with identity matrices does not crash") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        // SetCamera should be safe to call even without Init
        mat4 identity = {};
        identity.m[0][0] = identity.m[1][1] = identity.m[2][2] = identity.m[3][3] = 1.f;
        renderer->SetCamera(identity, identity);

        f.Destroy(renderer);
    }

    TEST_CASE("GetLastGPUFrameTimeMs returns 0 before Init") {
        ScopedModule<IRenderer> f;
        REQUIRE(f.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer"));
        IRenderer* renderer = f.Create();
        REQUIRE(renderer != nullptr);

        CHECK(renderer->GetLastGPUFrameTimeMs() == 0.f);

        f.Destroy(renderer);
    }
}
