#pragma once

#include "asset_id.hpp"
#include "nox_anim.hpp"
#include "nox_skel.hpp"
#include "resource_registry.hpp"

#include <cstdint>
#include <memory>
#include <vector>

/// @file
/// Skeletons and animation clips at runtime: their loaders and registries
/// (Skeletal animation, step 1).
///
/// Both are CPU data — the animation update samples clips and builds poses on
/// the CPU (D4) — so unlike meshes and textures nothing is uploaded. The
/// registries follow ResourceRegistry (load on request, hot reload on
/// MarkStale, AssetID keys, `<cookedRoot>/<uuid>.noxskel` / `.noxanim`), with
/// the loaded data kept in the registry and handed out by pointer.
///
/// Main thread only, like every registry.

/// A loaded .noxskel: the joint table, parents first (IsValidJointTable).
struct SkeletonAsset {
    AssetID               id;     ///< The asset.
    std::vector<NoxJoint> joints; ///< Parents first; 1 .. NOX_SKEL_MAX_JOINTS.
};

/// A loaded .noxanim: frames of local joint poses for one skeleton.
struct AnimationClipAsset {
    AssetID                    id;               ///< The asset.
    AssetID                    skeleton;         ///< The skeleton the poses are for.
    uint32_t                   jointCount = 0;   ///< Joints per frame; the skeleton's joint count.
    uint32_t                   frameCount = 0;   ///< At least 1.
    float                      duration   = 0.f; ///< Seconds; 0 for a single frame.
    float                      boundsMin[3] = {0.f, 0.f, 0.f}; ///< Model-space bounds over every frame (D11).
    float                      boundsMax[3] = {0.f, 0.f, 0.f}; ///< See #boundsMin.
    std::vector<NoxAnimNotify> notifies;         ///< Sorted by time.
    std::vector<NoxJointPose>  poses;            ///< frameCount * jointCount, frame-major.

    /// @param frame Frame index (< #frameCount). @return That frame's joint poses (#jointCount of them).
    [[nodiscard]] const NoxJointPose* Frame(const uint32_t frame) const {
        return poses.data() + static_cast<size_t>(frame) * jointCount;
    }
};

/// Reads cooked skeletons and clips. Every check of the format is done here,
/// so the runtime can trust what it gets.
namespace AnimationLoader {
    /// Loads a .noxskel file.
    /// @param path     Path to the file.
    /// @param expected The AssetID the file must contain; INVALID_ASSET skips the check (tests and tools).
    /// @param[out] out Receives the skeleton; untouched on failure.
    /// @return False for a missing file, wrong magic or version, an AssetID
    ///         mismatch, a joint count out of range, a file of the wrong size,
    ///         or an invalid joint table (IsValidJointTable).
    bool LoadSkeleton(const char* path, AssetID expected, SkeletonAsset* out);

    /// Loads a .noxanim file.
    /// @param path     Path to the file.
    /// @param expected The AssetID the file must contain; INVALID_ASSET skips the check.
    /// @param[out] out Receives the clip; untouched on failure.
    /// @return False for a missing file, wrong magic or version, an AssetID
    ///         mismatch, no skeleton, counts out of range, a file of the
    ///         wrong size, a bad duration (not finite, negative, or 0 with
    ///         several frames), notifies out of order or outside the clip,
    ///         or a pose that isn't finite.
    bool LoadClip(const char* path, AssetID expected, AnimationClipAsset* out);
} // namespace AnimationLoader

/// A registry of CPU assets of one kind: AssetID to loaded data.
///
/// ResourceRegistry does the bookkeeping (request, load, retry, hot reload);
/// its "handle" is a slot in this registry's own storage. Get() returns a
/// pointer that stays valid until that asset is reloaded (FlushPending) or
/// unloaded — don't keep it across frames.
///
/// @tparam Data     SkeletonAsset or AnimationClipAsset.
/// @tparam kType    The asset type, for the cooked path.
/// @tparam LoadFile AnimationLoader::LoadSkeleton or LoadClip.
template <typename Data, AssetType kType, bool (*LoadFile)(const char*, AssetID, Data*)>
class CpuAssetRegistry {
public:
    /// Maximum number of assets.
    static constexpr uint32_t kCapacity = 256;

    CpuAssetRegistry() = default;
    CpuAssetRegistry(const CpuAssetRegistry&)            = delete;
    CpuAssetRegistry& operator=(const CpuAssetRegistry&) = delete;

    /// Sets the cooked-asset folder; see ResourceRegistry::Init.
    /// @param cookedRoot Folder holding the cooked assets.
    void Init(const char* cookedRoot) { m_registry.Init(cookedRoot); }

    /// Registers an asset and loads it now; see ResourceRegistry::Load.
    /// @param id The asset.
    /// @return The data, or nullptr when it couldn't be loaded.
    const Data* Load(const AssetID& id) {
        m_registry.Load(id, this);
        return Get(id);
    }

    /// Registers an asset to load at the next FlushPending(); see ResourceRegistry::Request.
    /// @param id The asset.
    void Request(const AssetID& id) { m_registry.Request(id); }

    /// @param id The asset. @return Its data, or nullptr when unknown or not loaded.
    [[nodiscard]] const Data* Get(const AssetID& id) const {
        const uint32_t slot = m_registry.Get(id);
        return slot < m_slots.size() ? m_slots[slot].get() : nullptr;
    }

    /// @param id The asset. @return True if FlushPending() will (re)load it.
    [[nodiscard]] bool IsPending(const AssetID& id) const { return m_registry.IsPending(id); }

    /// Schedules a reload at the next FlushPending(); see ResourceRegistry::MarkStale.
    /// @param id The asset.
    void MarkStale(const AssetID& id) { m_registry.MarkStale(id); }

    /// (Re)loads every requested or stale asset; see ResourceRegistry::FlushPending.
    void FlushPending() { m_registry.FlushPending(this); }

    /// Unloads one asset; see ResourceRegistry::Unload.
    /// @param id The asset.
    void Unload(const AssetID& id) { m_registry.Unload(id, this); }

    /// Unloads everything.
    void Shutdown() {
        m_registry.Shutdown(this);
        m_slots.clear();
    }

    /// @return Number of registered assets, including failed loads.
    [[nodiscard]] uint32_t Count() const { return m_registry.Count(); }

private:
    struct Traits {
        using Handle  = uint32_t;         // a slot in m_slots
        using Context = CpuAssetRegistry; // the registry itself

        static constexpr Handle      kInvalid  = UINT32_MAX;
        static constexpr uint32_t    kCapacity = CpuAssetRegistry::kCapacity;
        static constexpr const char* kName     = kType == AssetType::Skeleton ? "SkeletonRegistry" : "AnimationClipRegistry";

        static Handle Load(const AssetID& id, const char* cookedRoot, CpuAssetRegistry* self) {
            char path[1024];
            if (!MakeCookedPath(path, sizeof(path), cookedRoot, id, kType)) return kInvalid;
            auto data = std::make_unique<Data>();
            if (!LoadFile(path, id, data.get())) return kInvalid;
            return self->Store(std::move(data));
        }

        static void Destroy(const Handle slot, CpuAssetRegistry* self) {
            if (slot < self->m_slots.size()) self->m_slots[slot].reset();
        }
    };

    // A free slot (or a new one); the unique_ptr keeps every Data in place
    // when m_slots grows, so pointers from Get() stay valid
    uint32_t Store(std::unique_ptr<Data> data) {
        for (uint32_t i = 0; i < m_slots.size(); ++i)
            if (!m_slots[i]) {
                m_slots[i] = std::move(data);
                return i;
            }
        m_slots.push_back(std::move(data));
        return static_cast<uint32_t>(m_slots.size() - 1);
    }

    ResourceRegistry<AssetID, Traits>  m_registry;
    std::vector<std::unique_ptr<Data>> m_slots;
};

/// Skeletons by AssetID (`.noxskel`).
using SkeletonRegistry = CpuAssetRegistry<SkeletonAsset, AssetType::Skeleton, AnimationLoader::LoadSkeleton>;

/// Animation clips by AssetID (`.noxanim`).
using AnimationClipRegistry = CpuAssetRegistry<AnimationClipAsset, AssetType::AnimationClip, AnimationLoader::LoadClip>;