#pragma once

// ── module_loader.hpp ──────────────────────────────────────────────────────
//
// RAII wrapper for runtime DLL loading via LoadLibraryA / GetProcAddress.
//
// Usage:
//
//   ScopedModule<IRenderer> m;
//   m.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer");
//
//   if (!m.Valid()) { /* DLL or symbols not found */ }
//
//   IRenderer* r = m.Create();
//   // ... use r ...
//   m.Destroy(r);
//
// The DLL is freed and the instance destroyed automatically when ScopedModule
// goes out of scope. Destroy() must still be called explicitly for any
// instances created via Create() — ScopedModule only owns the library handle,
// not the objects it produces.
//
// DLL boundary rules:
//   - No STL types cross the boundary
//   - Factory symbols are resolved as plain extern "C" function pointers
//   - No exceptions thrown; check Valid() after Load()

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdio>

template<typename T>
struct ScopedModule {
    using FnCreate = T*(*)();
    using FnDestroy = void(*)(T*);

    HMODULE lib = nullptr;
    FnCreate create = nullptr;
    FnDestroy destroy = nullptr;

    ScopedModule() = default;

    // Non-copyable - owns the HMODULE handle
    ScopedModule(const ScopedModule&) = delete;
    ScopedModule& operator=(const ScopedModule&) = delete;

    ~ScopedModule() {
        if (lib) {
            FreeLibrary(lib);
            lib = nullptr;
        }
    }

    // Load the DLL and resolve the two factory symbols
    // Returns true on success, false if the DLL or either symbol is missing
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

    // Returns true if the DLL is loaded and both symbols are resolved
    [[nodiscard]] bool Valid() const { return lib && create && destroy; }

    // Create a new instance via the factory function
    // Returns nullptr if not valid
    T* Create() const {
        if (!create) return nullptr;
        return create();
    }

    // Destroy an instance vai the factory function
    // Safe to call with nullptr
    void Destroy(T* instance) const { if (destroy && instance) destroy(instance); }
};
