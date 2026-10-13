#pragma once

/// @file
/// Base interface shared by every engine module.

/// Common base of every engine module interface (IAudio, IPhysics, IRenderer, ...).
///
/// Each module is a separate DLL loaded at runtime. Initialisation is not part
/// of this base: every interface declares its own typed Init() with the
/// parameters that module needs. Shutdown() is the shared teardown.
struct IModule {
    /// Releases everything the module owns.
    ///
    /// Called once by the owner before the module is destroyed and its DLL is
    /// unloaded. The module must not be used afterwards.
    virtual void Shutdown() = 0;

    /// Virtual so a module is destroyed correctly through its interface pointer.
    virtual ~IModule() = default;
};