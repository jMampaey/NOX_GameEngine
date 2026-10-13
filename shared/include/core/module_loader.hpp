#pragma once

/// @file
/// RAII loading of module DLLs (LoadLibraryA / GetProcAddress).

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>

/// RAII wrapper for loading a module DLL at runtime.
///
/// @code
/// ScopedModule<IRenderer> m;
/// m.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer");
///
/// if (!m.Valid()) { /* DLL or symbols not found */ }
///
/// IRenderer* r = m.Create();
/// // ... use r ...
/// m.Destroy(r);
/// @endcode
///
/// The DLL is freed automatically when the ScopedModule goes out of scope.
/// It only owns the library handle, not the objects it produces: call
/// Destroy() for every instance from Create() before that happens.
///
/// ## DLL boundary rules
/// - No STL types cross the boundary.
/// - Factory symbols are resolved as plain `extern "C"` function pointers.
/// - No exceptions are thrown; check Valid() after Load().
///
/// @tparam T The module interface, e.g. IRenderer.
template<typename T>
struct ScopedModule {
    using FnCreate = T*(*)();      ///< Signature of the DLL's create function.
    using FnDestroy = void(*)(T*); ///< Signature of the DLL's destroy function.

    HMODULE lib = nullptr;         ///< The loaded library, or null.
    FnCreate create = nullptr;     ///< Resolved create function, or null.
    FnDestroy destroy = nullptr;   ///< Resolved destroy function, or null.

    ScopedModule() = default;

    // Non-copyable - owns the HMODULE handle
    ScopedModule(const ScopedModule&) = delete;
    ScopedModule& operator=(const ScopedModule&) = delete;

    /// Frees the library. Instances from Create() are not destroyed.
    ~ScopedModule() {
        if (lib) {
            FreeLibrary(lib);
            lib = nullptr;
        }
    }

    /// Loads the DLL and resolves its two factory symbols.
    ///
    /// Prints the Windows error code on failure.
    /// @param dllPath    Path to the DLL.
    /// @param createSym  Name of the create function, e.g. "CreateRenderer".
    /// @param destroySym Name of the destroy function, e.g. "DestroyRenderer".
    /// @return False if the DLL or either symbol is missing; nothing stays loaded then.
    bool Load(const char* dllPath, const char* createSym, const char* destroySym) {
        lib = LoadLibraryA(dllPath);
        if (!lib) {
            printf("ScopedModule: LoadLibraryA(\"%s\") failed (error %lu)\n", dllPath, GetLastError());
            return false;
        }

        create = reinterpret_cast<FnCreate>(GetProcAddress(lib, createSym));
        destroy = reinterpret_cast<FnDestroy>(GetProcAddress(lib, destroySym));

        if (!create || !destroy) {
            printf("ScopedModule: failed to resolve \"%s\" / \"%s\" in \"%s\" (error %lu)\n", createSym, destroySym,
                   dllPath, GetLastError());
            FreeLibrary(lib);
            lib = nullptr;
            create = nullptr;
            destroy = nullptr;
            return false;
        }

        return true;
    }

    /// Returns whether the DLL is loaded and both symbols are resolved.
    /// @return True after a successful Load().
    [[nodiscard]] bool Valid() const { return lib && create && destroy; }

    /// Creates a new instance through the DLL's create function.
    /// @return The new instance, or nullptr if not valid.
    T* Create() const {
        if (!create) return nullptr;
        return create();
    }

    /// Destroys an instance through the DLL's destroy function.
    /// @param instance Instance from Create(); nullptr is ignored.
    void Destroy(T* instance) const { if (destroy && instance) destroy(instance); }
};