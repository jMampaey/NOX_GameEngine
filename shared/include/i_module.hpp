#pragma once

struct IModule {
    virtual bool Init() = 0;
    virtual void Shutdown() = 0;
    virtual ~IModule() = default;
};