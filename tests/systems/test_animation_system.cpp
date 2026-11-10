#include <doctest/doctest.h>
#include "support/stub_renderer.hpp"
#include "anim_cook.hpp"
#include "anim_math.hpp"
#include "animation_events.hpp"
#include "animation_system.hpp"
#include "animator_component.hpp"
#include "joint_attachment_component.hpp"
#include "mesh_registry.hpp"
#include "mesh_tangents.hpp"
#include "model_cook.hpp"
#include "play_session.hpp"
#include "render_system.hpp"
#include "scene_manager.hpp"
#include "skeleton_debug.hpp"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

// ── AnimationSystem and nox.Animator (Skeletal animation, steps 3 and 4) ───
// A cooked two-joint rig (skinned quad, skeleton, a 1 s clip with a "Hit"
// notify at 0.5 s), played through AnimationSystem and through PlaySession,
// and drawn through RenderSystem.

namespace fs = std::filesystem;

namespace {

    vec4 AxisAngle(const vec3& axis, const float degrees) {
        const float half = degrees * Math::TO_RAD * 0.5f;
        return {axis.x * sinf(half), axis.y * sinf(half), axis.z * sinf(half), cosf(half)};
    }

    ImportedSkin TwoJoints() {
        ImportedSkin skin;
        skin.key = "skeleton:Rig";
        skin.joints.resize(2);
        skin.joints[0].name        = "Hip";
        skin.joints[0].node        = 1;
        skin.joints[0].translation = {0.f, 1.f, 0.f};
        skin.joints[1].name        = "Spine";
        skin.joints[1].node        = 2;
        skin.joints[1].parent      = 0;
        skin.joints[1].translation = {0.f, 0.5f, 0.f};
        skin.joints[0].inverseBind = Math::Translate({0.f, -1.f, 0.f});
        skin.joints[1].inverseBind = Math::Translate({0.f, -1.5f, 0.f});
        return skin;
    }

    ClipData SpineTurn() {
        const vec4        end = AxisAngle({0.f, 1.f, 0.f}, 90.f);
        ImportedAnimation a;
        a.key = "anim:Turn";
        ImportedChannel ch;
        ch.node   = 2;
        ch.path   = ImportedChannelPath::Rotation;
        ch.times  = {0.f, 1.f};
        ch.values = {0.f, 0.f, 0.f, 1.f, end.x, end.y, end.z, end.w};
        a.channels.push_back(ch);
        a.end = 1.f;
        ClipData clip;
        REQUIRE(ResampleClip(a, TwoJoints(), 1.f, &clip));
        return clip;
    }

    ImportedMesh SkinnedQuad() {
        ImportedMesh mesh;
        mesh.key  = "mesh:Quad";
        mesh.skin = 0;
        ImportedPrimitive p;
        const float positions[4][3] = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 1.f, 0.f}, {0.f, 1.f, 0.f}};
        p.vertices.assign(4, Vertex{});
        p.skin.assign(4, ImportedSkinWeights{});
        for (int v = 0; v < 4; ++v) {
            for (int c = 0; c < 3; ++c) p.vertices[v].position[c] = positions[v][c];
            p.vertices[v].normal[2] = 1.f;
            p.skin[v].joints[0]     = v < 2 ? 0 : 1;
            p.skin[v].weights[0]    = 1.f;
        }
        p.indices = {0, 1, 2, 0, 2, 3};
        mesh.primitives.push_back(std::move(p));
        return mesh;
    }

    // Cooked rig in a scratch folder, loaded registries and a scene with one
    // animated entity
    struct Rig {
        fs::path              root;
        AssetID               meshId  = AssetID::Generate();
        AssetID               skelId  = AssetID::Generate();
        AssetID               clipId  = AssetID::Generate();
        RecordingRenderer     renderer;
        MeshRegistry          meshes;
        SkeletonRegistry      skeletons;
        AnimationClipRegistry clips;
        EventBus              bus;
        AnimationSystem       animation;
        SceneManager          scene;
        EntityID              entity{};
        bool                  ready = false;

        explicit Rig(const char* name) {
            root = fs::temp_directory_path() / "nox_animation_system_tests" / name;
            std::error_code error;
            fs::remove_all(root, error);
            fs::create_directories(root, error);
            const std::string dir = root.string();

            ModelMeshData data;
            SkeletonData  skeleton;
            if (!BuildModelMesh(SkinnedQuad(), ModelImportSettings{}, &data)) return;
            if (!BuildSkeleton(TwoJoints(), 1.f, &skeleton)) return;
            NoxAnimNotify hit{};
            hit.time     = 0.5f;
            hit.nameHash = NoxNotifyHash("Hit");
            std::memcpy(hit.name, "Hit", 4);
            if (!WriteNoxMesh(Cooked(meshId, AssetType::Mesh).c_str(), meshId, data.vertices, data.indices,
                              data.submeshes, data.skin, skelId))
                return;
            if (!WriteNoxSkel(Cooked(skelId, AssetType::Skeleton).c_str(), skelId, skeleton)) return;
            if (!WriteNoxAnim(Cooked(clipId, AssetType::AnimationClip).c_str(), clipId, skelId, SpineTurn(), {hit}))
                return;

            meshes.Init(dir.c_str());
            skeletons.Init(dir.c_str());
            clips.Init(dir.c_str());
            if (meshes.Load(meshId, &renderer) == INVALID_MESH) return;
            animation.Init(&meshes, &skeletons, &clips, &bus);

            scene.Init();
            entity = scene.CreateEntity("Hero");
            scene.SetMesh(entity, meshId);
            AnimatorComponent* animator = scene.Add<AnimatorComponent>(entity);
            if (!animator) return;
            animator->clip = clipId;
            ready          = true;
        }
        ~Rig() {
            meshes.Shutdown(&renderer);
            std::error_code error;
            fs::remove_all(root, error);
        }
        Rig(const Rig&)            = delete;
        Rig& operator=(const Rig&) = delete;

        [[nodiscard]] std::string Cooked(const AssetID id, const AssetType type) const {
            char path[1024];
            return MakeCookedPath(path, sizeof(path), root.string().c_str(), id, type) ? std::string(path)
                                                                                         : std::string();
        }

        // The first update requests the skeleton, the second (once the
        // skeleton is there) the clip; FlushPending loads them. dt 0 doesn't
        // start the clip.
        void Warm() {
            for (int i = 0; i < 2; ++i) {
                animation.Update(&scene, 0.f);
                skeletons.FlushPending();
                clips.FlushPending();
            }
        }

        // Edit mode: Preview requests the skeleton, then the clip
        void WarmPreview() {
            for (int i = 0; i < 2; ++i) {
                animation.Preview(&scene);
                skeletons.FlushPending();
                clips.FlushPending();
            }
        }

        [[nodiscard]] AnimatorComponent* Animator() { return scene.Get<AnimatorComponent>(entity); }
    };

    struct NotifyLog {
        std::vector<AnimationNotifyEvent> events;
        static void On(const void* data, void* user) {
            static_cast<NotifyLog*>(user)->events.push_back(*static_cast<const AnimationNotifyEvent*>(data));
        }
    };

    // Picks the clip in its Update, the way game code does
    struct ClipPickingGame : IGameModule {
        SceneManager* scene = nullptr;
        EntityID      entity{};
        AssetID       clip;

        bool Init(const GameContext&) override { return true; }
        void Shutdown() override {}
        void Update(float) override {
            if (AnimatorComponent* animator = scene->Get<AnimatorComponent>(entity)) animator->clip = clip;
        }
        void SaveState(StateBlob&) override {}
        void LoadState(const StateBlob&) override {}
    };

} // namespace

TEST_SUITE("AnimationSystem") {

    TEST_CASE("nox.Animator is registered as an engine component") {
        SceneManager scene;
        scene.Init();
        ComponentRegistry registry;
        scene.RegisterComponents(registry);
        const ComponentInfo* info = registry.Find("nox.Animator");
        REQUIRE(info != nullptr);
        CHECK(info->id == ComponentID<AnimatorComponent>());
        CHECK(info->size == sizeof(AnimatorDesc));
        CHECK(info->fieldCount == 12);
    }

    TEST_CASE("An Animator on a skinned mesh plays its clip and keeps its state in the component") {
        Rig rig("plays");
        if (!rig.ready) return;
        rig.Warm();

        rig.animation.Update(&rig.scene, 0.25f);
        const EntityPose* pose = rig.animation.Poses().Find(rig.entity);
        REQUIRE(pose != nullptr);
        CHECK(pose->local.size() == 2);
        CHECK(pose->model.size() == 2);

        const AnimatorComponent* animator = rig.Animator();
        REQUIRE(animator != nullptr);
        CHECK(animator->playing == rig.clipId);
        CHECK(animator->started);
        CHECK(animator->time == doctest::Approx(0.25f));

        // Halfway through the turn: the spine has rotated about 45 degrees
        rig.animation.Update(&rig.scene, 0.25f);
        pose = rig.animation.Poses().Find(rig.entity);
        REQUIRE(pose != nullptr);
        CHECK(pose->local[1].rotation[1] == doctest::Approx(AxisAngle({0.f, 1.f, 0.f}, 45.f).y).epsilon(0.02));
    }

    TEST_CASE("Speed scales the time and a loop wraps") {
        Rig rig("speed");
        if (!rig.ready) return;
        rig.Warm();
        rig.Animator()->speed = 2.f;

        rig.animation.Update(&rig.scene, 0.25f);
        CHECK(rig.Animator()->time == doctest::Approx(0.5f));
        rig.animation.Update(&rig.scene, 0.375f);
        CHECK(rig.Animator()->time == doctest::Approx(0.25f));
    }

    TEST_CASE("Passed notifies are published with the entity and the clip") {
        Rig rig("notify");
        if (!rig.ready) return;
        NotifyLog log;
        rig.bus.Subscribe(EVENT_ANIMATION_NOTIFY, NotifyLog::On, &log);
        rig.Warm();

        rig.animation.Update(&rig.scene, 0.3f);
        CHECK(log.events.empty());
        rig.animation.Update(&rig.scene, 0.3f);
        REQUIRE(log.events.size() == 1);
        CHECK(log.events[0].entity == rig.entity);
        CHECK(log.events[0].clip == rig.clipId);
        CHECK(log.events[0].nameHash == NoxNotifyHash("Hit"));
        CHECK(log.events[0].time == doctest::Approx(0.5f));

        rig.animation.Update(&rig.scene, 0.3f);
        CHECK(log.events.size() == 1);
    }

    TEST_CASE("Changing the clip crossfades and no clip shows the rest pose") {
        Rig rig("switch");
        if (!rig.ready) return;
        rig.Warm();
        rig.animation.Update(&rig.scene, 0.5f);

        rig.Animator()->clip = INVALID_ASSET;
        rig.animation.Update(&rig.scene, 0.1f);
        const AnimatorComponent* animator = rig.Animator();
        CHECK_FALSE(animator->playing.IsValid());
        CHECK_FALSE(animator->fadingOut.IsValid()); // nothing to fade into: a cut
        const EntityPose* pose = rig.animation.Poses().Find(rig.entity);
        REQUIRE(pose != nullptr);
        CHECK(pose->local[1].rotation[3] == doctest::Approx(1.f)); // rest: no turn

        rig.Animator()->clip = rig.clipId;
        rig.animation.Update(&rig.scene, 0.1f);
        CHECK(rig.Animator()->playing == rig.clipId);
    }

    TEST_CASE("The pose goes when the Animator or the skinned mesh goes") {
        Rig rig("remove");
        if (!rig.ready) return;
        rig.Warm();
        rig.animation.Update(&rig.scene, 0.1f);
        REQUIRE(rig.animation.Poses().Count() == 1);

        rig.scene.Remove<AnimatorComponent>(rig.entity);
        rig.animation.Update(&rig.scene, 0.1f);
        CHECK(rig.animation.Poses().Count() == 0);

        rig.scene.Add<AnimatorComponent>(rig.entity)->clip = rig.clipId;
        rig.animation.Update(&rig.scene, 0.1f);
        CHECK(rig.animation.Poses().Count() == 1);
        rig.scene.SetMesh(rig.entity, AssetID::Generate()); // not a loaded skinned mesh
        rig.animation.Update(&rig.scene, 0.1f);
        CHECK(rig.animation.Poses().Count() == 0);
    }

    TEST_CASE("A missing clip asset leaves time standing and is requested only once") {
        Rig rig("missing");
        if (!rig.ready) return;
        rig.Animator()->clip = AssetID::Generate(); // never cooked
        rig.Warm();
        rig.animation.Update(&rig.scene, 0.5f);
        CHECK(rig.Animator()->time == 0.f);
        CHECK_FALSE(rig.clips.IsPending(rig.Animator()->clip)); // failed once, not asked again
        CHECK(rig.animation.Poses().Count() == 1);              // rest pose
    }
}

TEST_SUITE("AnimationSystem - PlaySession") {

    TEST_CASE("Animation runs after the game update, so the game's clip plays the same frame") {
        Rig rig("session");
        if (!rig.ready) return;
        rig.Animator()->clip = INVALID_ASSET;
        rig.Warm();

        ClipPickingGame game;
        game.scene  = &rig.scene;
        game.entity = rig.entity;
        game.clip   = rig.clipId;

        PlaySession session;
        session.SetAnimation(&rig.animation);
        session.Begin(&rig.scene, nullptr);
        session.Tick(0.1f, &game); // requests the clip
        rig.clips.FlushPending();
        session.Tick(0.1f, &game);
        CHECK(rig.Animator()->playing == rig.clipId);
        CHECK(rig.Animator()->time == doctest::Approx(0.1f));
        CHECK(rig.animation.Poses().Count() == 1);

        session.End();
        CHECK(rig.animation.Poses().Count() == 0);
    }

    TEST_CASE("Without SetAnimation nothing is animated") {
        Rig rig("no_animation");
        if (!rig.ready) return;
        rig.Warm();

        PlaySession session;
        session.Begin(&rig.scene, nullptr);
        session.Tick(0.1f, nullptr);
        CHECK(rig.Animator()->time == 0.f);
        CHECK_FALSE(rig.Animator()->started);
    }
}

TEST_SUITE("AnimationSystem - Edit mode") {

    TEST_CASE("Preview builds the pose at time 0 and leaves the component untouched") {
        Rig rig("preview");
        if (!rig.ready) return;
        NotifyLog log;
        rig.bus.Subscribe(EVENT_ANIMATION_NOTIFY, NotifyLog::On, &log);
        rig.WarmPreview();

        for (int i = 0; i < 10; ++i) rig.animation.Preview(&rig.scene);
        const EntityPose* pose = rig.animation.Poses().Find(rig.entity);
        REQUIRE(pose != nullptr);
        CHECK(pose->local[1].rotation[3] == doctest::Approx(1.f)); // the clip's first frame: no turn yet

        const AnimatorComponent* animator = rig.Animator();
        CHECK_FALSE(animator->playing.IsValid());
        CHECK(animator->time == 0.f);
        CHECK_FALSE(animator->started);
        CHECK(log.events.empty());
    }

    TEST_CASE("Preview drops the pose of an entity that lost its Animator") {
        Rig rig("preview_remove");
        if (!rig.ready) return;
        rig.WarmPreview();
        REQUIRE(rig.animation.Poses().Count() == 1);
        rig.scene.Remove<AnimatorComponent>(rig.entity);
        rig.animation.Preview(&rig.scene);
        CHECK(rig.animation.Poses().Count() == 0);
    }
}

TEST_SUITE("SkeletonDebug") {

    TEST_CASE("One bone per joint with a parent, plus a stub for each leaf, in world space") {
        Rig rig("overlay");
        if (!rig.ready) return;
        rig.WarmPreview();
        rig.scene.SetLocalPosition(rig.entity, {2.f, 0.f, 0.f});

        std::vector<SkeletonDebug::Bone> bones;
        std::vector<vec3>                joints;
        CHECK(SkeletonDebug::Collect(&rig.scene, rig.animation.Poses(), &rig.skeletons, &bones, &joints) == 1);
        REQUIRE(joints.size() == 2);
        REQUIRE(bones.size() == 2);                      // Hip -> Spine, and the Spine's stub (it is a leaf)
        CHECK(bones[0].from.x == doctest::Approx(2.f));
        CHECK(bones[0].from.y == doctest::Approx(1.f));  // Hip
        CHECK(bones[0].to.y == doctest::Approx(1.5f));   // Spine
        CHECK(bones[1].from.y == doctest::Approx(1.5f)); // stub: from the Spine ...
        CHECK(bones[1].to.y == doctest::Approx(2.f));    // ... on by its own offset from the Hip
        CHECK(joints[1].x == doctest::Approx(2.f));
    }

    TEST_CASE("Nothing is collected without poses or a loaded skeleton") {
        Rig rig("overlay_empty");
        if (!rig.ready) return;
        std::vector<SkeletonDebug::Bone> bones(3);
        CHECK(SkeletonDebug::Collect(&rig.scene, rig.animation.Poses(), &rig.skeletons, &bones, nullptr) == 0);
        CHECK(bones.empty());

        rig.WarmPreview();
        rig.skeletons.Unload(rig.skelId);
        CHECK(SkeletonDebug::Collect(&rig.scene, rig.animation.Poses(), &rig.skeletons, &bones, nullptr) == 0);
    }
}

TEST_SUITE("AnimationSystem - rendering") {

    TEST_CASE("A skinned mesh uploads its skin stream") {
        Rig rig("skin_upload");
        if (!rig.ready) return;
        CHECK(rig.renderer.skinnedUploads == 1);
        REQUIRE(rig.renderer.lastSkin.size() == rig.renderer.lastVertexCount);
        // The cook's weights add up to exactly 255 per vertex
        for (const NoxSkinVertex& v : rig.renderer.lastSkin)
            CHECK(v.weights[0] + v.weights[1] + v.weights[2] + v.weights[3] == 255);
    }

    TEST_CASE("RenderSystem draws an animated entity with its skinning matrices") {
        Rig rig("skin_draw");
        if (!rig.ready) return;
        rig.Warm();
        rig.animation.Update(&rig.scene, 0.5f);
        const EntityPose* pose = rig.animation.Poses().Find(rig.entity);
        REQUIRE(pose != nullptr);

        RenderSystem::Draw(&rig.scene, &rig.meshes, nullptr, nullptr, &rig.renderer, &rig.animation.Poses());
        REQUIRE_FALSE(rig.renderer.draws.empty());
        for (const auto& draw : rig.renderer.draws) {
            REQUIRE(draw.joints.size() == 2);
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) CHECK(draw.joints[1].m[r][c] == pose->skinning[1].m[r][c]);
        }
    }

    TEST_CASE("Without poses, or with a pose for another skeleton, the mesh draws in bind pose") {
        Rig rig("skin_none");
        if (!rig.ready) return;
        rig.Warm();
        rig.animation.Update(&rig.scene, 0.1f);

        RenderSystem::Draw(&rig.scene, &rig.meshes, nullptr, nullptr, &rig.renderer);
        REQUIRE_FALSE(rig.renderer.draws.empty());
        CHECK(rig.renderer.draws[0].joints.empty());

        AnimationPoses other; // a pose for a skeleton the mesh doesn't use
        SkeletonAsset  stranger;
        stranger.id = AssetID::Generate();
        stranger.joints.resize(2);
        other.Acquire(rig.entity, stranger);
        rig.renderer.draws.clear();
        RenderSystem::Draw(&rig.scene, &rig.meshes, nullptr, nullptr, &rig.renderer, &other);
        REQUIRE_FALSE(rig.renderer.draws.empty());
        CHECK(rig.renderer.draws[0].joints.empty());
    }
}

TEST_SUITE("AnimationSystem - joint attachments") {

    // A child of the rig with a nox.JointAttachment on the named joint
    EntityID AttachTo(Rig& rig, const char* joint, const vec3& offset = {}) {
        const EntityID child = rig.scene.CreateEntity("Sword");
        rig.scene.SetParent(child, rig.entity);
        JointAttachmentComponent* attachment = rig.scene.Add<JointAttachmentComponent>(child);
        REQUIRE(attachment != nullptr);
        std::memcpy(attachment->joint, joint, std::strlen(joint) + 1); // short names only
        attachment->position = offset;
        return child;
    }

    TEST_CASE("An attached child sits on its joint, offset in the joint's space") {
        Rig rig("attach");
        if (!rig.ready) return;
        const EntityID sword = AttachTo(rig, "Spine", {0.f, 0.25f, 0.f});
        rig.WarmPreview();

        vec3 position, rotation, scale;
        rig.scene.GetLocalTransform(sword, &position, &rotation, &scale);
        CHECK(position.x == doctest::Approx(0.f));
        CHECK(position.y == doctest::Approx(1.75f)); // Spine at 1.5, plus the offset
        CHECK(scale.y == doctest::Approx(1.f));
    }

    TEST_CASE("The attached child turns with its joint while playing") {
        Rig rig("attach_play");
        if (!rig.ready) return;
        const EntityID sword = AttachTo(rig, "Spine");
        rig.Warm();
        rig.animation.Update(&rig.scene, 0.5f); // halfway: the spine has turned 45 degrees about Y

        vec3 position, rotation, scale;
        rig.scene.GetLocalTransform(sword, &position, &rotation, &scale);
        CHECK(position.y == doctest::Approx(1.5f));
        CHECK(rotation.y == doctest::Approx(45.f).epsilon(0.02));
    }

    TEST_CASE("An unknown joint, or a parent without a pose, leaves the child alone") {
        Rig rig("attach_none");
        if (!rig.ready) return;
        const EntityID lost = AttachTo(rig, "Tail");
        rig.scene.SetLocalPosition(lost, {7.f, 0.f, 0.f});

        const EntityID orphan = rig.scene.CreateEntity("Orphan"); // a root: no parent pose
        std::memcpy(rig.scene.Add<JointAttachmentComponent>(orphan)->joint, "Spine", 6);
        rig.scene.SetLocalPosition(orphan, {3.f, 0.f, 0.f});

        rig.WarmPreview();
        vec3 position;
        rig.scene.GetLocalTransform(lost, &position, nullptr, nullptr);
        CHECK(position.x == 7.f);
        rig.scene.GetLocalTransform(orphan, &position, nullptr, nullptr);
        CHECK(position.x == 3.f);
    }
}