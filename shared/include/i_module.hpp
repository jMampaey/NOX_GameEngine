#pragma once

struct IModule {
    virtual void Shutdown() = 0;
    virtual ~IModule() = default;
};