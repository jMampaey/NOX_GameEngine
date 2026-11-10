#include <doctest/doctest.h>
#include "anim_cook.hpp"
#include "anim_math.hpp"
#include "animation_assets.hpp"
#include "asset_events.hpp"
#include "asset_reloader.hpp"

#include <filesystem>
#include <string>

// ── AssetReloader: skeletons and clips (Skeletal animation, step 3) ────────
// A re-cooked skeleton reloads through the asset events, like a mesh does.

namespace fs = std::filesystem;

namespace {

    ImportedSkin Chain(const int joints) {
        ImportedSkin skin;
        skin.key = "skeleton:Rig";
        skin.joints.resize(static_cast<size_t>(joints));
        for (int j = 0; j < joints; ++j) {
            ImportedJoint& joint = skin.joints[static_cast<size_t>(j)];
            joint.name           = "Bone" + std::to_string(j);
            joint.node           = static_cast<uint32_t>(j + 1);
            joint.parent         = j - 1;
            joint.translation    = {0.f, j == 0 ? 0.f : 0.5f, 0.f};
            joint.inverseBind    = Math::Translate({0.f, -0.5f * static_cast<float>(j), 0.f});
        }
        return skin;
    }

    std::string Cooked(const fs::path& root, const AssetID id, const AssetType type) {
        char path[1024];
        return MakeCookedPath(path, sizeof(path), root.string().c_str(), id, type) ? std::string(path) : std::string();
    }

} // namespace

TEST_SUITE("AssetReloader - animation") {

    TEST_CASE("An updated skeleton is marked stale and reloads") {
        const fs::path root = fs::temp_directory_path() / "nox_asset_reloader_animation";
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root, error);

        const AssetID skelId = AssetID::Generate();
        SkeletonData  two, three;
        if (!BuildSkeleton(Chain(2), 1.f, &two) || !BuildSkeleton(Chain(3), 1.f, &three)) return;
        REQUIRE(WriteNoxSkel(Cooked(root, skelId, AssetType::Skeleton).c_str(), skelId, two));

        SkeletonRegistry      skeletons;
        AnimationClipRegistry clips;
        skeletons.Init(root.string().c_str());
        clips.Init(root.string().c_str());
        REQUIRE(skeletons.Load(skelId) != nullptr);

        EventBus      bus;
        AssetReloader reloader;
        reloader.Init(&bus, nullptr, nullptr, nullptr);
        reloader.SetAnimationRegistries(&skeletons, &clips);

        // Re-cooked with a third joint, then the watcher's event
        REQUIRE(WriteNoxSkel(Cooked(root, skelId, AssetType::Skeleton).c_str(), skelId, three));
        AssetUpdatedEvent event;
        event.id   = skelId;
        event.type = AssetType::Skeleton;
        bus.Publish(EVENT_ASSET_UPDATED, &event);
        CHECK(skeletons.IsPending(skelId));
        skeletons.FlushPending();
        REQUIRE(skeletons.Get(skelId) != nullptr);
        CHECK(skeletons.Get(skelId)->joints.size() == 3);

        reloader.Shutdown();
        skeletons.Shutdown();
        clips.Shutdown();
        fs::remove_all(root, error);
    }
}