#include "marker_check.hpp"

#include "component_registry.hpp"
#include "marker.hpp"

bool HasMarker(IScene& scene, const int32_t value) {
    EntityID entity = INVALID_ENTITY;
    if (scene.GetEntitiesWith(ComponentID<Marker>(), &entity, 1) != 1) return false;
    const Marker* marker = scene.Get<Marker>(entity);
    return marker && marker->value == value;
}