#include <doctest/doctest.h>
#include "game_context.hpp"

#include <cstring>

// ── GameContext::FirstMissing (Phase 22, Step 2) ───────────────────────────
// Every host checks the context before game.dll gets it, so a pointer a host
// forgot to fill is caught at startup (the old materialRegistry bug).
// Only addresses are needed here: nothing is dereferenced.

namespace {

// A context with every pointer set to a distinct non-null dummy address
GameContext FullContext() {
    static unsigned char storage[16];
    GameContext ctx;
    ctx.scene            = reinterpret_cast<IScene*>(&storage[0]);
    ctx.physics          = reinterpret_cast<IPhysics*>(&storage[1]);
    ctx.audio            = reinterpret_cast<IAudio*>(&storage[2]);
    ctx.renderer         = reinterpret_cast<IRenderer*>(&storage[3]);
    ctx.eventBus         = reinterpret_cast<EventBus*>(&storage[4]);
    ctx.meshRegistry     = reinterpret_cast<MeshRegistry*>(&storage[5]);
    ctx.textureRegistry  = reinterpret_cast<TextureRegistry*>(&storage[6]);
    ctx.materialRegistry = reinterpret_cast<MaterialRegistry*>(&storage[7]);
    ctx.debugDraw        = reinterpret_cast<IDebugDraw*>(&storage[8]);
    ctx.components       = reinterpret_cast<ComponentRegistry*>(&storage[9]);
    ctx.input            = reinterpret_cast<IInput*>(&storage[10]);
    return ctx;
}

} // namespace

TEST_SUITE("GameContext - validation") {

    TEST_CASE("A complete context has nothing missing") {
        CHECK(FullContext().FirstMissing() == nullptr);
    }

    TEST_CASE("debugDraw is optional") {
        GameContext ctx = FullContext();
        ctx.debugDraw   = nullptr;
        CHECK(ctx.FirstMissing() == nullptr);
    }

    TEST_CASE("An empty context reports its first required pointer") {
        const GameContext ctx;
        REQUIRE(ctx.FirstMissing() != nullptr);
        CHECK(std::strcmp(ctx.FirstMissing(), "scene") == 0);
    }

    TEST_CASE("Each required pointer is reported by name when it alone is missing") {
        struct Case {
            const char* name;
            void (*clear)(GameContext&);
        };
        const Case cases[] = {
            {"scene",            [](GameContext& c) { c.scene = nullptr; }},
            {"physics",          [](GameContext& c) { c.physics = nullptr; }},
            {"audio",            [](GameContext& c) { c.audio = nullptr; }},
            {"renderer",         [](GameContext& c) { c.renderer = nullptr; }},
            {"eventBus",         [](GameContext& c) { c.eventBus = nullptr; }},
            {"meshRegistry",     [](GameContext& c) { c.meshRegistry = nullptr; }},
            {"textureRegistry",  [](GameContext& c) { c.textureRegistry = nullptr; }},
            {"materialRegistry", [](GameContext& c) { c.materialRegistry = nullptr; }},
            {"components",       [](GameContext& c) { c.components = nullptr; }},
            {"input",            [](GameContext& c) { c.input = nullptr; }},
        };
        for (const Case& test : cases) {
            CAPTURE(test.name);
            GameContext ctx = FullContext();
            test.clear(ctx);
            const char* missing = ctx.FirstMissing();
            REQUIRE(missing != nullptr);
            CHECK(std::strcmp(missing, test.name) == 0);
        }
    }
}