#include <doctest/doctest.h>
#include "i_physics.hpp"
#include "module_loader.hpp"
#include <initializer_list>

// ── Collision matrix (Physics triggers and a first attack, step 2) ──────────
// CollisionMatrix itself, and the real engine.physics.dll obeying it.

namespace {

constexpr float kStep = 1.f / 60.f;

struct LayerWorld {
    ScopedModule<IPhysics> mod;
    IPhysics*              p = nullptr;

    LayerWorld() {
        REQUIRE(mod.Load("engine.physics.dll", "CreatePhysics", "DestroyPhysics"));
        p = mod.Create();
        REQUIRE(p != nullptr);
        REQUIRE(p->Init({0.f, -9.81f, 0.f}));
    }
    ~LayerWorld() {
        if (!p) return;
        p->Shutdown();
        mod.Destroy(p);
    }

    void AddFloor() const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = {0.f, -0.5f, 0.f};
        desc.half_extents = {10.f, 0.5f, 10.f};
        desc.is_static    = true;
        REQUIRE(p->CreateBody(desc) != INVALID_BODY);
    }

    BodyID AddBox(const vec3& position) const {
        BodyDesc desc;
        desc.shape        = ShapeType::Box;
        desc.position     = position;
        desc.half_extents = {0.5f, 0.5f, 0.5f};
        return p->CreateBody(desc); // Auto -> Dynamic
    }

    void Run(const float seconds) const {
        const int steps = static_cast<int>(seconds / kStep + 0.5f);
        for (int i = 0; i < steps; ++i) p->Step(kStep);
    }

    float Height(const BodyID body) const {
        vec3 position;
        p->GetTransform(body, &position, nullptr);
        return position.y;
    }
};

CollisionMatrix Without(const CollisionLayer a, const CollisionLayer b) {
    CollisionMatrix m = CollisionMatrix::Default();
    m.Set(a, b, false);
    return m;
}

} // namespace

TEST_SUITE("Physics - collision matrix") {
    TEST_CASE("The default matrix is the table the engine always had") {
        constexpr CollisionMatrix m = CollisionMatrix::Default();
        static_assert(m.IsSymmetric());

        using L = CollisionLayer;
        CHECK_FALSE(m.Collides(L::World, L::World));
        CHECK_FALSE(m.Collides(L::World, L::Trigger));
        CHECK_FALSE(m.Collides(L::Trigger, L::World));
        CHECK_FALSE(m.Collides(L::Trigger, L::Trigger));
        constexpr L kMoving[] = {L::Dynamic, L::Character, L::Enemy};
        constexpr L kAll[]    = {L::World, L::Dynamic, L::Character, L::Enemy, L::Trigger};
        for (const L moving : kMoving) {
            CAPTURE(static_cast<int>(moving));
            for (const L other : kAll) {
                CHECK(m.Collides(moving, other));
                CHECK(m.Collides(other, moving));
            }
        }
        CHECK_FALSE(m.Collides(L::Auto, L::Dynamic));
    }

    TEST_CASE("Set writes both cells, and Auto is ignored") {
        CollisionMatrix m = CollisionMatrix::Default();
        m.Set(CollisionLayer::Character, CollisionLayer::Enemy, false);
        CHECK_FALSE(m.Collides(CollisionLayer::Character, CollisionLayer::Enemy));
        CHECK_FALSE(m.Collides(CollisionLayer::Enemy, CollisionLayer::Character));
        CHECK(m.IsSymmetric());

        const CollisionMatrix before = m;
        m.Set(CollisionLayer::Auto, CollisionLayer::World, true);
        CHECK(m == before);
    }

    TEST_CASE("A new physics world starts with the default matrix and keeps what it is given") {
        LayerWorld w;
        CHECK(w.p->GetCollisionMatrix() == CollisionMatrix::Default());

        const CollisionMatrix m = Without(CollisionLayer::Dynamic, CollisionLayer::Enemy);
        w.p->SetCollisionMatrix(m);
        CHECK(w.p->GetCollisionMatrix() == m);
    }

    TEST_CASE("A matrix that isn't symmetric is made symmetric: either cell colliding is enough") {
        LayerWorld w;
        CollisionMatrix m = CollisionMatrix::Default();
        m.rows[static_cast<uint32_t>(CollisionLayer::World)] &= ~LayerBit(CollisionLayer::Dynamic); // one cell only
        REQUIRE_FALSE(m.IsSymmetric());

        w.p->SetCollisionMatrix(m);
        const CollisionMatrix used = w.p->GetCollisionMatrix();
        CHECK(used.IsSymmetric());
        CHECK(used.Collides(CollisionLayer::World, CollisionLayer::Dynamic));
    }

    TEST_CASE("Clearing World and Dynamic lets a box fall through the floor") {
        SUBCASE("default: it lands") {
            LayerWorld w;
            w.AddFloor();
            const BodyID box = w.AddBox({0.f, 2.f, 0.f});
            w.Run(2.f);
            CHECK(w.Height(box) > 0.3f);
        }
        SUBCASE("cleared: it falls through") {
            LayerWorld w;
            w.p->SetCollisionMatrix(Without(CollisionLayer::World, CollisionLayer::Dynamic));
            w.AddFloor();
            const BodyID box = w.AddBox({0.f, 2.f, 0.f});
            w.Run(2.f);
            CHECK(w.Height(box) < -2.f);
        }
    }

    TEST_CASE("A box asleep on the floor falls when the pair is cleared while it lies there") {
        LayerWorld w;
        w.AddFloor();
        const BodyID box = w.AddBox({0.f, 0.5f, 0.f});
        w.Run(3.f); // long enough for Jolt to put it to sleep
        REQUIRE(w.Height(box) > 0.3f);

        w.p->SetCollisionMatrix(Without(CollisionLayer::World, CollisionLayer::Dynamic));
        w.Run(1.f);
        CHECK(w.Height(box) < -1.f); // woken, not left floating
    }

    TEST_CASE("With Dynamic against Dynamic cleared, a falling box passes through another") {
        LayerWorld w;
        w.p->SetCollisionMatrix(Without(CollisionLayer::Dynamic, CollisionLayer::Dynamic));
        w.AddFloor();
        const BodyID bottom = w.AddBox({0.f, 0.5f, 0.f});
        const BodyID top    = w.AddBox({0.f, 2.f, 0.f});
        w.Run(2.f);
        CHECK(w.Height(bottom) > 0.3f);
        CHECK(w.Height(top) < 1.f); // ends on the floor inside the bottom box instead of on top of it
    }

    TEST_CASE("A character falls through a floor its layer no longer collides with") {
        LayerWorld w;
        w.AddFloor();
        CharacterDesc desc;
        desc.position = {0.f, 0.f, 0.f};
        const CharacterID c = w.p->CreateCharacter(desc);
        REQUIRE(c != INVALID_CHARACTER);

        w.p->SetCollisionMatrix(Without(CollisionLayer::World, CollisionLayer::Character));
        float vy = 0.f;
        for (int i = 0; i < 60; ++i) {
            vy -= 9.81f * kStep;
            w.p->MoveCharacter(c, {0.f, vy, 0.f}, kStep);
            w.p->Step(kStep);
        }
        CharacterState state;
        w.p->GetCharacterState(c, &state);
        CHECK(state.position.y < -2.f);
        CHECK(state.ground == GroundState::InAir);
    }
}

TEST_SUITE("Physics - effective body layer") {
    TEST_CASE("Auto resolves from the motion type") {
        LayerFix fix = LayerFix::UnknownLayer;
        CHECK(EffectiveBodyLayer(CollisionLayer::Auto, MotionType::Static, &fix) == CollisionLayer::World);
        CHECK(fix == LayerFix::None);
        CHECK(EffectiveBodyLayer(CollisionLayer::Auto, MotionType::Dynamic) == CollisionLayer::Dynamic);
        CHECK(EffectiveBodyLayer(CollisionLayer::Auto, MotionType::Kinematic) == CollisionLayer::Dynamic);
    }

    TEST_CASE("Real layers are kept") {
        CHECK(EffectiveBodyLayer(CollisionLayer::Enemy, MotionType::Dynamic) == CollisionLayer::Enemy);
        CHECK(EffectiveBodyLayer(CollisionLayer::Character, MotionType::Kinematic) == CollisionLayer::Character);
        CHECK(EffectiveBodyLayer(CollisionLayer::World, MotionType::Static) == CollisionLayer::World);
    }

    TEST_CASE("A moving body is taken off World") {
        for (const MotionType motion : {MotionType::Dynamic, MotionType::Kinematic}) {
            LayerFix fix = LayerFix::None;
            CHECK(EffectiveBodyLayer(CollisionLayer::World, motion, &fix) == CollisionLayer::Dynamic);
            CHECK(fix == LayerFix::MovingOnWorld);
        }
    }

    TEST_CASE("An unknown layer falls back to the motion type's default") {
        const auto bad = static_cast<CollisionLayer>(42);
        LayerFix   fix = LayerFix::None;
        CHECK(EffectiveBodyLayer(bad, MotionType::Static, &fix) == CollisionLayer::World);
        CHECK(fix == LayerFix::UnknownLayer);
        CHECK(EffectiveBodyLayer(bad, MotionType::Dynamic, &fix) == CollisionLayer::Dynamic);
        CHECK(fix == LayerFix::UnknownLayer);
    }

    TEST_CASE("Always a real layer, never Auto") {
        for (uint32_t l = 0; l <= static_cast<uint32_t>(CollisionLayer::Auto) + 1; ++l)
            for (const MotionType m : {MotionType::Static, MotionType::Dynamic, MotionType::Kinematic})
                CHECK(static_cast<uint32_t>(EffectiveBodyLayer(static_cast<CollisionLayer>(l), m)) <
                      COLLISION_LAYER_COUNT);
    }

    TEST_CASE("The physics module puts bodies on the same layer") {
        LayerWorld w;
        BodyDesc   desc;
        desc.shape        = ShapeType::Box;
        desc.half_extents = {0.5f, 0.5f, 0.5f};
        desc.layer        = CollisionLayer::World; // moving body on World: Dynamic
        const BodyID body = w.p->CreateBody(desc);
        REQUIRE(body != INVALID_BODY);
        w.p->Step(kStep); // queries see the world as of the last step

        // A ray that only sees Dynamic finds it; one that only sees World doesn't
        RayHit hit;
        REQUIRE(w.p->RayCast({0.f, 5.f, 0.f}, {0.f, -1.f, 0.f}, 10.f, LayerBit(CollisionLayer::Dynamic), &hit));
        CHECK(hit.body == body);
        CHECK_FALSE(w.p->RayCast({0.f, 5.f, 0.f}, {0.f, -1.f, 0.f}, 10.f, LayerBit(CollisionLayer::World), nullptr));
    }
}