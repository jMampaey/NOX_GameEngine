#pragma once

#include "i_renderer.hpp"
#include "lighting.hpp"
#include "log.hpp"
#include "nox_env.hpp"
#include "resource_registry.hpp"

#include <cstdio>
#include <vector>

/// @file
/// EnvironmentRegistry: AssetID to GPU environment map (HDR environment maps, step 3).

/// Maximum number of environment maps in an EnvironmentRegistry. A scene uses
/// one; the rest are the ones loaded since (nothing is unloaded yet).
constexpr uint32_t ENVIRONMENT_REGISTRY_CAPACITY = 16;

/// Loads `.noxenv` files (nox_env.hpp) and hands them to the renderer.
namespace EnvironmentLoader {

    /// Reads and checks a cooked environment and uploads it.
    ///
    /// Rejected, with a warning, when the file is missing, its header is
    /// wrong (magic, version, face size, mip count, format), its size
    /// doesn't match the header, or it was cooked for another asset.
    /// @param path     The `.noxenv` file.
    /// @param renderer Renderer to upload to; null fails.
    /// @param expected The asset it must belong to; INVALID_ASSET skips the check (tests, tools).
    /// @return The environment, or INVALID_ENVIRONMENT on failure.
    inline EnvironmentHandle Load(const char* path, IRenderer* renderer, const AssetID expected = INVALID_ASSET) {
        if (!path || !renderer) return INVALID_ENVIRONMENT;

        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) {
            Log::Warning("[EnvironmentLoader] cannot open '{}'", path);
            return INVALID_ENVIRONMENT;
        }

        NoxEnvHeader          header{};
        std::vector<uint32_t> texels;
        bool ok = _fseeki64(f, 0, SEEK_END) == 0;
        const int64_t size = ok ? _ftelli64(f) : -1;
        ok = ok && size >= static_cast<int64_t>(sizeof(NoxEnvHeader)) && _fseeki64(f, 0, SEEK_SET) == 0;
        ok = ok && fread(&header, sizeof(header), 1, f) == 1;

        const bool valid   = ok && NoxEnvIsValidHeader(header, static_cast<uint64_t>(size));
        const bool ownedBy = valid && (!expected.IsValid() || header.id == expected);
        if (ownedBy) {
            texels.resize(NoxEnvDataBytes(header.faceSize, header.mipCount) / 4);
            ok = fread(texels.data(), 4, texels.size(), f) == texels.size();
        }
        fclose(f);

        if (!valid) {
            Log::Warning("[EnvironmentLoader] '{}' is not a valid .noxenv (version {} expected) - re-cook it", path,
                         NOX_ENV_VERSION);
            return INVALID_ENVIRONMENT;
        }
        if (!ownedBy) {
            Log::Warning("[EnvironmentLoader] '{}' was cooked for another asset - ignored", path);
            return INVALID_ENVIRONMENT;
        }
        if (!ok) {
            Log::Warning("[EnvironmentLoader] '{}': read failed", path);
            return INVALID_ENVIRONMENT;
        }

        EnvironmentData data;
        data.faceSize = header.faceSize;
        data.mipCount = header.mipCount;
        data.texels   = texels.data();
        for (uint32_t i = 0; i < NOX_ENV_SH_FLOATS; ++i) data.irradianceSh[i] = header.irradianceSh[i];
        return renderer->UploadEnvironment(data);
    }

} // namespace EnvironmentLoader

/// ResourceRegistry traits for environment maps.
struct EnvironmentTraits {
    using Handle  = EnvironmentHandle; ///< GPU environment handle.
    using Context = IRenderer;         ///< Uploads and destroys environments.

    static constexpr Handle      kInvalid  = INVALID_ENVIRONMENT;           ///< The invalid handle.
    static constexpr uint32_t    kCapacity = ENVIRONMENT_REGISTRY_CAPACITY; ///< Maximum number of environments.
    static constexpr const char* kName     = "EnvironmentRegistry";         ///< Log prefix.

    /// Builds the cooked path (`<root>/<uuid>.noxenv`) and loads it, checking the header's AssetID.
    /// @param id         The environment asset.
    /// @param cookedRoot Folder holding the cooked assets.
    /// @param renderer   Renderer to upload to.
    /// @return The environment, or INVALID_ENVIRONMENT on failure.
    static Handle Load(const AssetID& id, const char* cookedRoot, IRenderer* renderer) {
        char path[1024];
        if (!MakeCookedPath(path, sizeof(path), cookedRoot, id, AssetType::Environment)) return INVALID_ENVIRONMENT;
        return EnvironmentLoader::Load(path, renderer, id);
    }

    /// Destroys an environment through the renderer.
    /// @param handle   Environment to destroy.
    /// @param renderer Renderer that owns it.
    static void Destroy(const Handle handle, IRenderer* renderer) { renderer->DestroyEnvironment(handle); }
};

/// Maps AssetIDs to GPU environment maps.
///
/// Same contract as TextureRegistry: Request() now, load at FlushPending(),
/// MarkStale() to hot-reload (a re-cook issues a new handle; RenderSystem
/// looks it up every frame), a failed load stays registered and is retried
/// when marked stale. Main thread only.
///
/// EngineHost owns one and requests the scene's environment map every frame
/// (FlushAssets), so a map picked in the Inspector loads without anything else.
///
/// @code
/// environments.Init(cookedDir);
/// environments.Request(id);
/// environments.FlushPending(renderer);              // before BeginFrame
/// lighting.environment = environments.Get(id);      // INVALID_ENVIRONMENT until loaded
/// @endcode
using EnvironmentRegistry = ResourceRegistry<AssetID, EnvironmentTraits>;