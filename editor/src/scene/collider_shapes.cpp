#include "collider_shapes.hpp"
#include "i_scene.hpp"
#include "math.hpp"

#include <algorithm>

namespace nox::editor::Colliders {

    bool OtherFilter::Shows(const MotionType motion) const {
        switch (motion) {
            case MotionType::Dynamic:   return dynamic;
            case MotionType::Static:    return statics;
            case MotionType::Kinematic: return kinematic;
        }
        return true;
    }

    namespace {
        // A shape's size in the DebugBodyInfo format: box half-extents,
        // sphere (r, r, r), capsule (r, half cylinder + r, r)
        vec3 ShapeExtents(const ShapeType shape, const vec3& halfExtents, const float radius,
                          const float halfHeight) {
            switch (shape) {
                case ShapeType::Sphere:  return {radius, radius, radius};
                case ShapeType::Capsule: return {radius, halfHeight + radius, radius};
                case ShapeType::Box:
                default:                 return halfExtents;
            }
        }

        // An offset collider's centre: the offset turned with the entity
        // (Demo scene, step 0b), as the physics module places it
        vec3 OffsetCentre(const vec3& position, const vec3& rotation, const vec3& offset) {
            const mat4 m = Math::TRS(position, rotation, {1.f, 1.f, 1.f});
            return {offset.x * m.m[0][0] + offset.y * m.m[1][0] + offset.z * m.m[2][0] + m.m[3][0],
                    offset.x * m.m[0][1] + offset.y * m.m[1][1] + offset.z * m.m[2][1] + m.m[3][1],
                    offset.x * m.m[0][2] + offset.y * m.m[1][2] + offset.z * m.m[2][2] + m.m[3][2]};
        }
    } // namespace

    bool BodyFor(IScene* scene, const EntityID entity, DebugBodyInfo& out) {
        if (!scene || entity == INVALID_ENTITY) return false;
        if (scene->GetParent(entity) != INVALID_ENTITY) return false; // Play only simulates root entities

        const CharacterControllerDesc* controller = scene->Get<CharacterControllerDesc>(entity);
        const TriggerDesc*             trigger    = scene->Get<TriggerDesc>(entity);
        RigidBodyDesc                  rb;
        const bool                     hasBody = scene->GetRigidBody(entity, &rb);
        if (!controller && !hasBody && !trigger) return false;

        vec3 position, rotation, scale;
        scene->GetLocalTransform(entity, &position, &rotation, &scale);

        DebugBodyInfo info;
        info.position     = position;
        info.eulerDegrees = rotation;

        if (controller) {
            // As the physics module reports a character: a kinematic capsule,
            // its centre half the height above the feet, never rotated. One
            // it can't create (PhysicsModule::CreateCharacter) isn't drawn
            if (!(controller->radius > 0.f) || !(controller->height >= 2.f * controller->radius)) return false;
            const float half  = controller->height * 0.5f;
            info.position.y  += half;
            info.eulerDegrees = {};
            info.shape        = ShapeType::Capsule;
            info.halfExtents  = {controller->radius, half, controller->radius};
            info.motionType   = MotionType::Kinematic;
            info.sensor       = false;
        } else if (hasBody) {
            info.position    = OffsetCentre(position, rotation, rb.offset);
            info.shape       = rb.shape;
            info.halfExtents = ShapeExtents(rb.shape, rb.halfExtents, rb.radius, rb.halfHeight);
            info.motionType  = rb.motion;
            info.sensor      = false;
        } else {
            // A trigger is a static sensor (PhysicsSync::Begin)
            info.position    = OffsetCentre(position, rotation, trigger->offset);
            info.shape       = trigger->shape;
            info.halfExtents = ShapeExtents(trigger->shape, trigger->halfExtents, trigger->radius, trigger->halfHeight);
            info.motionType  = MotionType::Static;
            info.sensor      = true;
        }

        out = info;
        return true;
    }

    void Collect(IScene* scene, const std::vector<EntityID>& selection, const OtherFilter* others,
                 std::vector<DebugBodyInfo>& out, std::vector<EntityID>& scratch) {
        out.clear();
        if (!scene) return;

        DebugBodyInfo body;
        for (const EntityID entity : selection)
            if (BodyFor(scene, entity, body)) out.push_back(body);

        if (!others) return;
        scratch.resize(scene->GetAllEntities(nullptr, 0));
        scratch.resize(scratch.empty() ? 0
                                       : scene->GetAllEntities(scratch.data(), static_cast<uint32_t>(scratch.size())));
        for (const EntityID entity : scratch) {
            if (std::find(selection.begin(), selection.end(), entity) != selection.end()) continue;
            if (BodyFor(scene, entity, body) && others->Shows(body.motionType)) out.push_back(body);
        }
    }

    void CollectForView(IScene* scene, const std::vector<EntityID>& selection, const bool overlay,
                    const bool playing, const OtherFilter& filter, std::vector<DebugBodyInfo>& out,
                    std::vector<EntityID>& scratch) {
        if (!(playing && overlay)) {
            Collect(scene, selection, overlay ? &filter : nullptr, out, scratch);
            return;
        }

        // Playing with the overlay on: the selected bodies its filter hides
        out.clear();
        if (!scene) return;
        DebugBodyInfo body;
        for (const EntityID entity : selection)
            if (BodyFor(scene, entity, body) && !filter.Shows(body.motionType)) out.push_back(body);
    }

} // namespace nox::editor::Colliders