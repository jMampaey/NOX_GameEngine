#include <doctest/doctest.h>
#include "gizmo_shapes.hpp"
#include "camera_gizmos.hpp"
#include "light_gizmos.hpp"
#include "component_registry.hpp"
#include "lighting.hpp"
#include "math.hpp"
#include "render_system.hpp"
#include "scene_manager.hpp"

#include <cmath>
#include <vector>

// ── Gizmo shapes (roadmap: Editor billboards & light gizmos, step 5) ──────
// The light and camera shapes taken from the components (light_gizmos.cpp,
// camera_gizmos.cpp), and the line lists drawn for them (gizmo_shapes.cpp).

using namespace nox::editor;

namespace {
    bool Near(const float a, const float b, const float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
    bool Near(const vec3& a, const vec3& b, const float eps = 1e-3f) {
        return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
    }

    struct GizmoScene {
        SceneManager      scene;
        ComponentRegistry registry;

        GizmoScene() {
            scene.Init();
            scene.RegisterComponents(registry);
            scene.SetComponentRegistry(&registry);
        }

        std::vector<GizmoShape> Shapes(const EntityID e, const float cameraAspect = 0.f) {
            std::vector<GizmoShape> out;
            Gizmos::ShapesFor(&scene, e, out, cameraAspect);
            return out;
        }
    };
}

TEST_SUITE("Gizmo shapes") {

    TEST_CASE("A point light's sphere has the light's range as its radius") {
        GizmoScene     s;
        const EntityID lamp = s.scene.CreateEntity("Lamp");
        s.scene.SetLocalPosition(lamp, {2.f, 3.f, -1.f});
        PointLightComponent* light = s.scene.Add<PointLightComponent>(lamp);
        REQUIRE(light != nullptr);
        light->range = 6.5f;

        const std::vector<GizmoShape> shapes = s.Shapes(lamp);
        REQUIRE(shapes.size() == 1);
        CHECK(shapes[0].kind == GizmoShape::Kind::Sphere);
        CHECK(shapes[0].radius == 6.5f);
        CHECK(Near(shapes[0].origin, {2.f, 3.f, -1.f}));

        std::vector<vec3> lines;
        Gizmos::AppendLines(shapes[0], lines);
        CHECK(lines.size() == 3 * Gizmos::kCircleSegments * 2); // three circles, a pair per segment
        for (const vec3& p : lines) CHECK(Near(Math::Length(p - shapes[0].origin), 6.5f));
    }

    TEST_CASE("A directional light's arrow points where the light travels") {
        GizmoScene     s;
        const EntityID sun = s.scene.CreateEntity("Sun");
        REQUIRE(s.scene.Add<DirectionalLightComponent>(sun) != nullptr);

        std::vector<GizmoShape> shapes = s.Shapes(sun);
        REQUIRE(shapes.size() == 1);
        CHECK(shapes[0].kind == GizmoShape::Kind::Arrow);
        CHECK(Near(shapes[0].direction, {0.f, 0.f, -1.f})); // unrotated: down -Z

        s.scene.SetLocalRotation(sun, {-90.f, 0.f, 0.f}); // pitched down: straight down
        shapes = s.Shapes(sun);
        REQUIRE(shapes.size() == 1);
        CHECK(Near(shapes[0].direction, {0.f, -1.f, 0.f}));

        // The shaft: from the entity, kArrowLength along the direction
        std::vector<vec3> lines;
        Gizmos::AppendLines(shapes[0], lines);
        REQUIRE(lines.size() == 10); // shaft + four head lines
        CHECK(Near(lines[0], shapes[0].origin));
        CHECK(Near(lines[1], shapes[0].origin + shapes[0].direction * Gizmos::kArrowLength));
    }

    TEST_CASE("The arrow agrees with the direction the renderer lights with") {
        GizmoScene     s;
        const EntityID pivot = s.scene.CreateEntity("Pivot");
        const EntityID sun   = s.scene.CreateEntity("Sun");
        s.scene.SetParent(sun, pivot);
        s.scene.SetLocalRotation(pivot, {0.f, 45.f, 0.f});
        s.scene.SetLocalRotation(sun, {-30.f, 20.f, 0.f});
        s.scene.SetLocalScale(sun, {2.f, 2.f, 2.f});
        REQUIRE(s.scene.Add<DirectionalLightComponent>(sun) != nullptr);

        SceneLighting lighting;
        RenderSystem::CollectLighting(&s.scene, nullptr, &lighting);
        REQUIRE(lighting.hasDirectional);

        const std::vector<GizmoShape> shapes = s.Shapes(sun);
        REQUIRE(shapes.size() == 1);
        CHECK(Near(shapes[0].direction, lighting.directionalDirection));
        CHECK(Near(Math::Length(shapes[0].direction), 1.f));
    }

    TEST_CASE("A camera's frustum looks down -Z at its field of view") {
        GizmoScene     s;
        const EntityID cam = s.scene.CreateEntity("Camera");
        CameraDesc     desc;
        desc.fovYDegrees = 70.f;
        s.scene.SetCamera(cam, &desc);

        const std::vector<GizmoShape> shapes = s.Shapes(cam);
        REQUIRE(shapes.size() == 1);
        const GizmoShape& f = shapes[0];
        CHECK(f.kind == GizmoShape::Kind::Frustum);
        CHECK(Near(f.forward, {0.f, 0.f, -1.f}));
        CHECK(Near(f.up, {0.f, 1.f, 0.f}));
        CHECK(f.distance == Gizmos::kFrustumDistance);
        CHECK(f.fovYDegrees == 70.f);

        // The top edge of the far rectangle sits at half the field of view above forward
        std::vector<vec3> lines;
        Gizmos::AppendLines(f, lines);
        REQUIRE(lines.size() >= 16);
        const vec3  topLeft  = lines[1];                               // origin -> top-left
        const vec3  topRight = lines[3];                               // origin -> top-right
        const vec3  topMid   = (topLeft + topRight) * 0.5f - f.origin; // straight up from the centre
        const float angle    = std::atan2(Math::Dot(topMid, f.up), Math::Dot(topMid, f.forward)) * 180.f / 3.14159265f;
        CHECK(Near(angle, 35.f, 0.05f));
    }

    TEST_CASE("A frustum is drawn at the Game view's aspect") {
        GizmoScene     s;
        const EntityID cam = s.scene.CreateEntity("Camera");
        CameraDesc     desc;
        s.scene.SetCamera(cam, &desc);

        const std::vector<GizmoShape> shapes = s.Shapes(cam, 4.f / 3.f);
        REQUIRE(shapes.size() == 1);
        CHECK(shapes[0].aspect == doctest::Approx(4.f / 3.f));

        // The far rectangle is 4:3: top edge width over left edge height
        std::vector<vec3> lines;
        Gizmos::AppendLines(shapes[0], lines);
        REQUIRE(lines.size() >= 16);
        const float width  = Math::Length(lines[9] - lines[8]);   // tl -> tr
        const float height = Math::Length(lines[15] - lines[14]); // bl -> tl
        CHECK(width / height == doctest::Approx(4.f / 3.f));
    }

    TEST_CASE("Without a usable Game view aspect the frustum is 16 by 9") {
        GizmoScene     s;
        const EntityID cam = s.scene.CreateEntity("Camera");
        CameraDesc     desc;
        s.scene.SetCamera(cam, &desc);

        for (const float aspect : {0.f, -2.f, 1000.f, std::nanf("")}) {
            CAPTURE(aspect);
            const std::vector<GizmoShape> shapes = s.Shapes(cam, aspect);
            REQUIRE(shapes.size() == 1);
            CHECK(shapes[0].aspect == doctest::Approx(Gizmos::kFrustumAspect));
        }
        CHECK(Gizmos::FrustumAspect(2.f) == 2.f);
    }

    TEST_CASE("The aspect only changes cameras, not lights") {
        GizmoScene     s;
        const EntityID lamp = s.scene.CreateEntity("Lamp");
        REQUIRE(s.scene.Add<PointLightComponent>(lamp) != nullptr);
        const std::vector<GizmoShape> wide = s.Shapes(lamp, 3.f);
        const std::vector<GizmoShape> none = s.Shapes(lamp);
        REQUIRE(wide.size() == 1);
        REQUIRE(none.size() == 1);
        CHECK(wide[0].radius == none[0].radius);
    }

    TEST_CASE("A frustum stops at a far plane nearer than the default distance") {
        GizmoScene     s;
        const EntityID cam = s.scene.CreateEntity("Camera");
        CameraDesc     desc;
        desc.farPlane = 1.5f;
        s.scene.SetCamera(cam, &desc);
        const std::vector<GizmoShape> shapes = s.Shapes(cam);
        REQUIRE(shapes.size() == 1);
        CHECK(shapes[0].distance == 1.5f);
    }

    TEST_CASE("Several components: camera, then directional, then point") {
        GizmoScene     s;
        const EntityID rig = s.scene.CreateEntity("Rig");
        REQUIRE(s.scene.Add<PointLightComponent>(rig) != nullptr);
        REQUIRE(s.scene.Add<DirectionalLightComponent>(rig) != nullptr);
        CameraDesc desc;
        s.scene.SetCamera(rig, &desc);

        const std::vector<GizmoShape> shapes = s.Shapes(rig);
        REQUIRE(shapes.size() == 3);
        CHECK(shapes[0].kind == GizmoShape::Kind::Frustum);
        CHECK(shapes[1].kind == GizmoShape::Kind::Arrow);
        CHECK(shapes[2].kind == GizmoShape::Kind::Sphere);
        CHECK_FALSE(Gizmos::IsLight(shapes[0]));
        CHECK(Gizmos::IsLight(shapes[1]));
        CHECK(Gizmos::IsLight(shapes[2]));
    }

    TEST_CASE("Entities without a light or camera have no shapes") {
        GizmoScene     s;
        const EntityID empty = s.scene.CreateEntity("Empty");
        CHECK(s.Shapes(empty).empty());
        CHECK(s.Shapes(INVALID_ENTITY).empty());

        std::vector<GizmoShape> out(2);
        Gizmos::ShapesFor(nullptr, empty, out);
        CHECK(out.empty());
    }

    TEST_CASE("Degenerate circles draw nothing") {
        std::vector<vec3> lines;
        Gizmos::AppendCircle({}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, 0.f, 48, lines);
        Gizmos::AppendCircle({}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, 1.f, 2, lines);
        CHECK(lines.empty());
    }
}