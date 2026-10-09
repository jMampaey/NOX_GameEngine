#include "component_edit.hpp"

#include <cstring>

namespace ComponentEdit {

    std::vector<const ComponentInfo*> Addable(IScene& scene, const EntityID entity) {
        std::vector<const ComponentInfo*> result;
        const ComponentRegistry* registry = scene.GetComponentRegistry();
        if (!registry) return result;

        for (uint32_t i = 0; i < registry->Count(); ++i) {
            const ComponentInfo* info = registry->At(i);
            if (!scene.HasComponent(entity, info->id)) result.push_back(info);
        }
        return result;
    }

    bool Commit(IScene& scene, const EntityID entity, const ComponentInfo& info, const void* edited,
                ValidationError& error) {
        error = {};
        void* live = scene.GetComponentData(entity, info.id, info.size);
        if (!live) {
            error.Set("the entity no longer has this component");
            return false;
        }
        if (!ValidateComponent(info, edited, error)) return false;

        std::memcpy(live, edited, info.size);
        return true;
    }

} // namespace ComponentEdit