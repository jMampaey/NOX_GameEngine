#include "physics_sync.hpp"
#include "physics_events.hpp"
#include "log.hpp"

// ── CharacterMotion ────────────────────────────────────────────────────────

namespace CharacterMotion {

bool IsGrounded(const CharacterState& state) {
    // Right after a jump the capsule can still touch the floor for a step:
    // moving up means it is leaving it
    return state.ground == GroundState::OnGround && state.velocity.y <= kRisingSpeed;
}

vec3 StepVelocity(CharacterControllerDesc& controller, const CharacterState& state, const vec3& gravity,
                  const float deltaTime) {
    const bool grounded = IsGrounded(state);
    float      vertical = grounded ? 0.f : state.velocity.y;

    const bool jump = controller.jumpSpeed > 0.f && grounded;
    if (jump) vertical = controller.jumpSpeed;
    controller.jumpSpeed = 0.f; // used up either way: no jump buffering in the engine

    if (!grounded && !jump) vertical += gravity.y * controller.gravityScale * deltaTime;

    return {controller.moveVelocity.x, vertical, controller.moveVelocity.z};
}

} // namespace CharacterMotion

// ── PhysicsSync ────────────────────────────────────────────────────────────

namespace {

void WarnEntity(IScene* scene, const EntityID entity, const char* what) {
    char name[64];
    scene->GetEntityName(entity, name, sizeof(name));
    Log::Warning("[PhysicsSync] '{}' {}", name, what);
}

// The layer the physics module puts a rigidbody on (PhysicsModule::CreateBody)
CollisionLayer BodyLayer(const RigidBodyDesc& rb) {
    CollisionLayer layer = ResolveLayer(rb.layer, rb.motion);
    if (static_cast<uint32_t>(layer) >= COLLISION_LAYER_COUNT) layer = ResolveLayer(CollisionLayer::Auto, rb.motion);
    if (layer == CollisionLayer::World && rb.motion != MotionType::Static) layer = CollisionLayer::Dynamic;
    return layer;
}

bool Reports(const TriggerDesc& trigger, const CollisionLayer layer) {
    switch (layer) {
        case CollisionLayer::Dynamic:   return trigger.reportDynamic;
        case CollisionLayer::Character: return trigger.reportCharacters;
        case CollisionLayer::Enemy:     return trigger.reportEnemies;
        default:                        return false; // World and Trigger never enter a trigger
    }
}

} // namespace

uint32_t PhysicsSync::Begin(IScene* scene, IPhysics* physics) {
    End();
    if (!scene || !physics) return 0;

    m_scene   = scene;
    m_physics = physics;
    DiscardContacts(); // left over from before this session

    const uint32_t total = scene->GetAllEntities(nullptr, 0);
    std::vector<EntityID> entities(total);
    const uint32_t count = total > 0 ? scene->GetAllEntities(entities.data(), total) : 0;

    // Only root entities are simulated (Decision 9): a parented body would need
    // its world transform decomposed and written back as a local one
    std::vector<EntityID> roots(count);
    roots.resize(count > 0 ? scene->GetRootEntities(roots.data(), count) : 0);
    auto isRoot = [&roots](const EntityID e) {
        for (const EntityID root : roots)
            if (root == e) return true;
        return false;
    };

    for (uint32_t i = 0; i < count; ++i) {
        const EntityID entity = entities[i];

        const CharacterControllerDesc* controller = scene->Get<CharacterControllerDesc>(entity);
        const TriggerDesc*             trigger    = scene->Get<TriggerDesc>(entity);
        RigidBodyDesc rb;
        const bool hasBody = scene->GetRigidBody(entity, &rb);
        if (!controller && !hasBody && !trigger) continue;

        if (!isRoot(entity)) {
            WarnEntity(scene, entity,
                       controller ? "has a character controller but a parent - only root entities are simulated"
                       : hasBody  ? "has a rigidbody but a parent - only root entities are simulated"
                                  : "has a trigger but a parent - only root entities are simulated");
            continue;
        }

        vec3 position, rotation, scale;
        scene->GetLocalTransform(entity, &position, &rotation, &scale);

        // ── Trigger (Physics triggers and a first attack, D2) ──────────────
        if (trigger && (controller || hasBody))
            WarnEntity(scene, entity,
                       "has a trigger and a rigidbody or character controller - the trigger is skipped");
        if (trigger && !controller && !hasBody) {
            BodyDesc desc;
            desc.shape        = trigger->shape;
            desc.position     = position;
            desc.rotation     = rotation;
            desc.half_extents = trigger->halfExtents;
            desc.radius       = trigger->radius;
            desc.half_height  = trigger->halfHeight;
            desc.offset       = trigger->offset;
            desc.is_sensor    = true;
            desc.user_data    = entity;

            const BodyID body = physics->CreateBody(desc);
            if (body == INVALID_BODY) {
                WarnEntity(scene, entity, "- trigger creation failed");
                continue;
            }
            m_bodies.push_back({entity, body, MotionType::Static, CollisionLayer::Trigger, true});
            continue;
        }

        // ── Character (Phase 29) ───────────────────────────────────────────
        if (controller) {
            if (hasBody)
                WarnEntity(scene, entity, "has both a rigidbody and a character controller - the controller wins");

            CharacterDesc desc;
            desc.position     = position;
            desc.radius       = controller->radius;
            desc.height       = controller->height;
            desc.maxSlope     = controller->maxSlope;
            desc.stepHeight   = controller->stepHeight;
            desc.snapDistance = controller->snapDistance;
            desc.userData     = entity; // sweeps hand it back (ShapeHit::userData)

            const CharacterID character = physics->CreateCharacter(desc);
            if (character == INVALID_CHARACTER) {
                WarnEntity(scene, entity, "- character creation failed");
                continue;
            }
            m_characters.push_back({entity, character});
            continue;
        }

        // ── Rigidbody ──────────────────────────────────────────────────────
        BodyDesc desc;
        desc.shape        = rb.shape;
        desc.position     = position;
        desc.rotation     = rotation;
        desc.half_extents = rb.halfExtents;
        desc.radius       = rb.radius;
        desc.half_height  = rb.halfHeight;
        desc.offset       = rb.offset;
        desc.mass         = rb.mass;
        desc.is_static    = rb.motion == MotionType::Static;
        desc.is_kinematic = rb.motion == MotionType::Kinematic;
        desc.layer        = rb.layer; // Auto is resolved by the physics module (Phase 29)
        desc.user_data    = entity;   // sweeps hand it back (ShapeHit::userData)

        const BodyID body = physics->CreateBody(desc);
        if (body == INVALID_BODY) {
            Log::Warning("[PhysicsSync] body creation failed for entity {}", entity);
            continue;
        }
        m_bodies.push_back({entity, body, rb.motion, BodyLayer(rb), false});
    }

    return static_cast<uint32_t>(m_bodies.size());
}

void PhysicsSync::Step(const float deltaTime) {
    if (!m_physics) return;

    StepCharacters(deltaTime);
    m_physics->Step(deltaTime);

    // Physics drives dynamic bodies; static and kinematic entities stay as authored
    for (const Binding& binding : m_bodies) {
        if (binding.motion != MotionType::Dynamic) continue;
        vec3 position, rotation;
        m_physics->GetTransform(binding.body, &position, &rotation);
        m_scene->SetLocalPosition(binding.entity, position);
        m_scene->SetLocalRotation(binding.entity, rotation);
    }

    ReadBackCharacters();
    PublishContacts();
}

EntityID PhysicsSync::EntityOf(const BodyID body, const CharacterID character) const {
    if (body != INVALID_BODY) {
        for (const Binding& binding : m_bodies)
            if (binding.body == body) return binding.entity;
        return INVALID_ENTITY;
    }
    for (const CharacterBinding& binding : m_characters)
        if (binding.character == character) return binding.entity;
    return INVALID_ENTITY;
}

CollisionLayer PhysicsSync::LayerOf(const BodyID body) const {
    if (body == INVALID_BODY) return CollisionLayer::Character; // PhysicsSync creates every character on it
    for (const Binding& binding : m_bodies)
        if (binding.body == body) return binding.layer;
    return CollisionLayer::Auto;
}

void PhysicsSync::PublishTrigger(const ContactEvent& contact) {
    if (contact.sensorA && contact.sensorB) return; // two triggers: nothing entered anything

    TriggerEvent event;
    BodyID       otherBody;
    if (contact.sensorA) {
        event.trigger = EntityOf(contact.bodyA, contact.characterA);
        event.other   = EntityOf(contact.bodyB, contact.characterB);
        otherBody     = contact.bodyB;
    } else {
        event.trigger = EntityOf(contact.bodyB, contact.characterB);
        event.other   = EntityOf(contact.bodyA, contact.characterA);
        otherBody     = contact.bodyA;
    }
    if (event.trigger == INVALID_ENTITY || event.other == INVALID_ENTITY) return;

    // The component as it is now: report flags edited while playing count
    const TriggerDesc* trigger = m_scene->Get<TriggerDesc>(event.trigger);
    if (!trigger || !Reports(*trigger, LayerOf(otherBody))) return;

    m_events->Publish(contact.kind == ContactKind::Begin ? EVENT_TRIGGER_ENTER : EVENT_TRIGGER_EXIT, &event);
}

void PhysicsSync::PublishContacts() {
    if (!m_events) {
        DiscardContacts();
        return;
    }

    ContactEvent contacts[64];
    uint32_t     count;
    do {
        count = m_physics->DrainContacts(contacts, 64);
        for (uint32_t i = 0; i < count; ++i) {
            const ContactEvent& contact = contacts[i];
            if (contact.sensorA || contact.sensorB) {
                PublishTrigger(contact);
                if (!m_physics) return; // a subscriber ended the session
                continue;
            }
            CollisionEvent      event;
            event.entityA = EntityOf(contact.bodyA, contact.characterA);
            event.entityB = EntityOf(contact.bodyB, contact.characterB);
            if (event.entityA == INVALID_ENTITY || event.entityB == INVALID_ENTITY) continue;
            event.point  = contact.point;
            event.normal = contact.normal;
            // A subscriber may stop the session (End): m_physics is null after that
            m_events->Publish(contact.kind == ContactKind::Begin ? EVENT_COLLISION_BEGIN : EVENT_COLLISION_END,
                              &event);
            if (!m_physics) return;
        }
    } while (count == 64);
}

void PhysicsSync::DiscardContacts() {
    if (!m_physics) return;
    ContactEvent contacts[64];
    while (m_physics->DrainContacts(contacts, 64) == 64) {}
}

void PhysicsSync::StepCharacters(const float deltaTime) {
    for (const CharacterBinding& binding : m_characters) {
        // The component can be removed while playing: the character then stands still
        CharacterControllerDesc* controller = m_scene->Get<CharacterControllerDesc>(binding.entity);
        if (!controller) continue;

        CharacterState state;
        m_physics->GetCharacterState(binding.character, &state);
        const vec3 velocity = CharacterMotion::StepVelocity(*controller, state, m_gravity, deltaTime);
        m_physics->MoveCharacter(binding.character, velocity, deltaTime);
    }
}

void PhysicsSync::ReadBackCharacters() {
    for (const CharacterBinding& binding : m_characters) {
        CharacterState state;
        m_physics->GetCharacterState(binding.character, &state);
        m_scene->SetLocalPosition(binding.entity, state.position);

        if (CharacterControllerDesc* controller = m_scene->Get<CharacterControllerDesc>(binding.entity)) {
            controller->velocity = state.velocity;
            controller->grounded = CharacterMotion::IsGrounded(state);
        }
    }
}

void PhysicsSync::OnTransformEdited(const EntityID entity) {
    if (!m_physics) return;

    vec3 position, rotation, scale;
    m_scene->GetLocalTransform(entity, &position, &rotation, &scale);

    if (const CharacterID character = CharacterOf(entity); character != INVALID_CHARACTER) {
        m_physics->SetCharacterPosition(character, position);
        if (CharacterControllerDesc* controller = m_scene->Get<CharacterControllerDesc>(entity)) {
            controller->velocity = {};
            controller->grounded = false; // known again after the next step
        }
        return;
    }

    if (const BodyID body = BodyOf(entity); body != INVALID_BODY) m_physics->SetTransform(body, position, rotation);
}

void PhysicsSync::End() {
    if (m_physics) {
        for (const Binding& binding : m_bodies) m_physics->DestroyBody(binding.body);
        for (const CharacterBinding& binding : m_characters) m_physics->DestroyCharacter(binding.character);
        DiscardContacts(); // contacts with what wasn't ours (bodies game code made) stay out of the next session
    }
    m_bodies.clear();
    m_characters.clear();
    m_scene   = nullptr;
    m_physics = nullptr;
}

BodyID PhysicsSync::BodyOf(const EntityID entity) const {
    for (const Binding& binding : m_bodies)
        if (binding.entity == entity) return binding.body;
    return INVALID_BODY;
}

CharacterID PhysicsSync::CharacterOf(const EntityID entity) const {
    for (const CharacterBinding& binding : m_characters)
        if (binding.entity == entity) return binding.character;
    return INVALID_CHARACTER;
}