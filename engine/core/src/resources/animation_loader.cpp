#include "animation_assets.hpp"
#include "log.hpp"

#include <cmath>
#include <cstdio>

// The .noxskel / .noxanim readers (nox_skel.hpp, nox_anim.hpp). Like
// MeshLoader: the header first, then the counts must match the file's size
// exactly before anything is allocated, then the contents are checked.

namespace AnimationLoader {
    namespace {
        struct File {
            FILE* f = nullptr;
            ~File() {
                if (f) fclose(f);
            }
        };

        bool Open(const char* path, File* file) { return path && fopen_s(&file->f, path, "rb") == 0 && file->f; }

        // The file's size is `expected`, and the read position is back after the header
        bool SizeIs(FILE* f, const uint64_t expected, const uint64_t headerSize) {
            return _fseeki64(f, 0, SEEK_END) == 0 && static_cast<uint64_t>(_ftelli64(f)) == expected &&
                   _fseeki64(f, static_cast<int64_t>(headerSize), SEEK_SET) == 0;
        }

        bool IdMatches(const char* path, const AssetID expected, const AssetID found, const char* who) {
            if (!expected.IsValid() || found == expected) return true;
            char want[AssetID::kStringSize], got[AssetID::kStringSize];
            expected.ToString(want, sizeof(want));
            found.ToString(got, sizeof(got));
            Log::Warning("[{}] '{}' contains asset {} but {} was requested - rejected", who, path, got, want);
            return false;
        }

        bool Finite(const float* values, const size_t count) {
            for (size_t i = 0; i < count; ++i)
                if (!std::isfinite(values[i])) return false;
            return true;
        }

        bool Terminated(const char* text, const size_t size) {
            for (size_t i = 0; i < size; ++i)
                if (text[i] == '\0') return true;
            return false;
        }
    }

    bool LoadSkeleton(const char* path, const AssetID expected, SkeletonAsset* out) {
        if (!out) return false;
        File file;
        if (!Open(path, &file)) return false;

        NoxSkelHeader header{};
        if (fread(&header, sizeof(header), 1, file.f) != 1) return false;
        if (header.magic != NOX_SKEL_MAGIC || header.version != NOX_SKEL_VERSION) return false;
        if (!IdMatches(path, expected, header.id, "SkeletonLoader")) return false;
        if (header.jointCount == 0 || header.jointCount > NOX_SKEL_MAX_JOINTS) return false;
        if (!SizeIs(file.f, sizeof(header) + uint64_t{header.jointCount} * sizeof(NoxJoint), sizeof(header)))
            return false;

        SkeletonAsset skeleton;
        skeleton.id = header.id;
        skeleton.joints.resize(header.jointCount);
        if (fread(skeleton.joints.data(), sizeof(NoxJoint), header.jointCount, file.f) != header.jointCount) return false;
        if (!IsValidJointTable(skeleton.joints.data(), header.jointCount)) {
            Log::Warning("[SkeletonLoader] '{}': invalid joint table - rejected", path);
            return false;
        }
        for (const NoxJoint& joint : skeleton.joints)
            if (!Finite(joint.translation, 3) || !Finite(joint.rotation, 4) || !Finite(joint.scale, 3) ||
                !Finite(joint.inverseBind, 16)) {
                Log::Warning("[SkeletonLoader] '{}': a joint isn't finite - rejected", path);
                return false;
            }

        *out = std::move(skeleton);
        return true;
    }

    bool LoadClip(const char* path, const AssetID expected, AnimationClipAsset* out) {
        if (!out) return false;
        File file;
        if (!Open(path, &file)) return false;

        NoxAnimHeader header{};
        if (fread(&header, sizeof(header), 1, file.f) != 1) return false;
        if (header.magic != NOX_ANIM_MAGIC || header.version != NOX_ANIM_VERSION) return false;
        if (!IdMatches(path, expected, header.id, "ClipLoader")) return false;
        if (!header.skeleton.IsValid() || header.jointCount == 0 || header.jointCount > NOX_SKEL_MAX_JOINTS ||
            header.frameCount == 0 || header.frameCount > NOX_ANIM_MAX_FRAMES ||
            header.notifyCount > NOX_ANIM_MAX_NOTIFIES)
            return false;
        if (!std::isfinite(header.duration) || header.duration < 0.f ||
            (header.frameCount == 1) != (header.duration == 0.f) || !Finite(header.boundsMin, 3) ||
            !Finite(header.boundsMax, 3)) {
            Log::Warning("[ClipLoader] '{}': bad duration or bounds - rejected", path);
            return false;
        }

        const uint64_t poseCount = uint64_t{header.frameCount} * header.jointCount;
        if (!SizeIs(file.f,
                    sizeof(header) + uint64_t{header.notifyCount} * sizeof(NoxAnimNotify) +
                        poseCount * sizeof(NoxJointPose),
                    sizeof(header)))
            return false;

        AnimationClipAsset clip;
        clip.id         = header.id;
        clip.skeleton   = header.skeleton;
        clip.jointCount = header.jointCount;
        clip.frameCount = header.frameCount;
        clip.duration   = header.duration;
        for (int c = 0; c < 3; ++c) {
            clip.boundsMin[c] = header.boundsMin[c];
            clip.boundsMax[c] = header.boundsMax[c];
        }
        clip.notifies.resize(header.notifyCount);
        clip.poses.resize(static_cast<size_t>(poseCount));
        if (header.notifyCount > 0 &&
            fread(clip.notifies.data(), sizeof(NoxAnimNotify), header.notifyCount, file.f) != header.notifyCount)
            return false;
        if (fread(clip.poses.data(), sizeof(NoxJointPose), clip.poses.size(), file.f) != clip.poses.size())
            return false;

        for (size_t i = 0; i < clip.notifies.size(); ++i) {
            const NoxAnimNotify& n = clip.notifies[i];
            if (!(n.time >= 0.f && n.time <= clip.duration) || (i > 0 && n.time < clip.notifies[i - 1].time) ||
                !Terminated(n.name, sizeof(n.name))) {
                Log::Warning("[ClipLoader] '{}': notifies out of order or outside the clip - rejected", path);
                return false;
            }
        }
        for (const NoxJointPose& pose : clip.poses)
            if (!Finite(pose.translation, 3) || !Finite(pose.rotation, 4) || !Finite(pose.scale, 3)) {
                Log::Warning("[ClipLoader] '{}': a pose isn't finite - rejected", path);
                return false;
            }

        *out = std::move(clip);
        return true;
    }
} // namespace AnimationLoader