#include "movement_lab.hpp"
#include "components/lab_components.hpp"
#include "math.hpp"
#include "log.hpp"

#include <cmath>
#include <cstdio>

namespace {

// Colours
const vec3 kWhite  = {1.f, 1.f, 1.f};
const vec3 kGrey   = {0.6f, 0.6f, 0.6f};
const vec3 kCyan   = {0.3f, 0.9f, 1.f};
const vec3 kGreen  = {0.3f, 1.f, 0.4f};
const vec3 kOrange = {1.f, 0.6f, 0.2f};
const vec3 kRed    = {1.f, 0.3f, 0.3f};
const vec3 kYellow = {1.f, 0.9f, 0.3f};

constexpr size_t kTrailPoints   = 240;   // at kTrailInterval: 4 s of trail
constexpr float  kTrailInterval = 1.f / 60.f;
constexpr float  kJumpMarkerTime = 5.f;  // s the take-off / apex / landing markers stay
constexpr float  kGroundProbe    = 3.f;  // m the ground ray reaches below the feet

// Labels that belong to a place in the level (signs, gates, jump markers) are
// hidden behind walls like the level itself. The player's read-outs are not:
// they follow the player and must always be readable (and the ground read-out
// sits just under the floor, where a depth test would always hide it).
constexpr DebugDrawOptions kWorldLabel = {.depthTest = true};
constexpr DebugDrawOptions kMarkerLabel = {.duration = kJumpMarkerTime, .depthTest = true};

float HorizontalLength(const vec3& v) { return std::sqrt(v.x * v.x + v.z * v.z); }

vec3 Position(const mat4& world) { return {world.m[3][0], world.m[3][1], world.m[3][2]}; }

// Every entity with component T
template <typename T>
std::vector<EntityID> EntitiesWith(IScene& scene) {
    const ComponentTypeID type  = ComponentID<T>();
    std::vector<EntityID> found(scene.GetEntitiesWith(type, nullptr, 0));
    if (!found.empty()) found.resize(scene.GetEntitiesWith(type, found.data(), static_cast<uint32_t>(found.size())));
    return found;
}

} // namespace

void MovementLab::Reset() {
    const bool announced = m_announced;
    *this                = MovementLab{};
    m_announced          = announced;
}

void MovementLab::Update(const GameContext& ctx, const float deltaTime) {
    if (!ctx.scene) return;
    if (!ctx.debugDraw) {
        if (!m_announced) Log::Warning("MovementLab: no debug draw module - nothing to show");
        m_announced = true;
        return;
    }
    m_time += deltaTime;

    // Once per session: say that the lab runs, and switch debug drawing on in
    // a scene built for it (signs or gates) - it is off by default
    if (!m_announced) {
        m_announced         = true;
        const size_t signs  = EntitiesWith<LabLabel>(*ctx.scene).size();
        const size_t gates  = EntitiesWith<LabGate>(*ctx.scene).size();
        DebugDrawSettings* settings = ctx.debugDraw->GetSettings();
        if ((signs > 0 || gates > 0) && settings && !settings->enabled) {
            settings->enabled = true;
            Log::Info("MovementLab: turned Debug > Show Debug Drawing on for this test level");
        }
        if (settings && (!settings->customShapes || !settings->labels))
            Log::Warning("MovementLab: Debug > Custom Shapes or Labels is off - the measurements won't show");
        Log::Info("MovementLab: running ({} signs, {} gates). Tick 'Debug' in the Game view to see it there.", signs,
                  gates);
    }

    DrawSigns(ctx);

    const EntityID player = ctx.scene->FindEntityByName("Player");
    if (player == INVALID_ENTITY || !ctx.scene->Get<CharacterControllerComponent>(player)) return;
    UpdatePlayer(ctx, player, deltaTime);
}

// ── The player ─────────────────────────────────────────────────────────────

void MovementLab::UpdatePlayer(const GameContext& ctx, const EntityID player, const float deltaTime) {
    IDebugDraw&                         draw       = *ctx.debugDraw;
    const CharacterControllerComponent& controller = *ctx.scene->Get<CharacterControllerComponent>(player);

    mat4 world;
    ctx.scene->GetWorldTransform(player, &world);
    const vec3  feet     = Position(world);
    const vec3  head     = feet + vec3{0.f, controller.height, 0.f};
    const vec3  chest    = feet + vec3{0.f, controller.height * 0.6f, 0.f};
    const bool  grounded = controller.grounded;
    const float speed    = HorizontalLength(controller.velocity);

    // A jump of several metres in one frame is a teleport, or a new Play
    // session (the scene was restored): start measuring afresh
    if (m_hasPrevious) {
        const vec3 moved = feet - m_lastFeet;
        if (Math::Length(moved) > 3.f) {
            const float time = m_time;
            Reset();
            m_time = time;
        }
    }
    m_lastFeet = feet;
    if (speed > m_topSpeed) m_topSpeed = speed;

    // ── Jumps: take-off, apex, landing ──
    if (!m_hasPrevious) {
        m_hasPrevious = true;
        m_wasGrounded = grounded;
    }
    if (m_wasGrounded && !grounded) { // left the ground (a jump or a ledge)
        m_takeOff     = feet;
        m_takeOffTime = m_time;
        m_apexY       = feet.y;
        m_apex        = feet;
        if (controller.velocity.y > 0.1f) ++m_jumps;
        draw.DrawPoint(feet, 0.25f, kGreen, {.duration = kJumpMarkerTime});
    }
    if (!grounded) {
        m_airTime = m_time - m_takeOffTime;
        if (feet.y > m_apexY) {
            m_apexY = feet.y;
            m_apex  = feet;
        }
    }
    if (!m_wasGrounded && grounded) { // landed
        const float distance = HorizontalLength(feet - m_takeOff);
        const float height   = m_apexY - m_takeOff.y;
        const float air      = m_time - m_takeOffTime;
        char text[DebugLabel::MAX_TEXT];

        draw.DrawPoint(m_apex, 0.2f, kYellow, {.duration = kJumpMarkerTime});
        std::snprintf(text, sizeof(text), "apex +%.2f m", height);
        draw.DrawLabel(m_apex + vec3{0.f, 0.3f, 0.f}, text, kYellow, kMarkerLabel);

        draw.DrawPoint(feet, 0.25f, kRed, {.duration = kJumpMarkerTime});
        draw.DrawLine(m_takeOff, feet, kGrey, {.duration = kJumpMarkerTime});
        std::snprintf(text, sizeof(text), "%.2f m in %.2f s (drop %+.2f m)", distance, air, feet.y - m_takeOff.y);
        draw.DrawLabel(feet + vec3{0.f, 0.3f, 0.f}, text, kRed, kMarkerLabel);
    }
    if (grounded) m_airTime = 0.f;
    m_wasGrounded = grounded;

    // ── Trail ──
    m_trailTimer += deltaTime;
    if (m_trailTimer >= kTrailInterval) {
        m_trailTimer = 0.f;
        if (m_trail.size() < kTrailPoints) m_trail.push_back({feet, grounded});
        else m_trail[m_trailNext] = {feet, grounded};
        m_trailNext = (m_trailNext + 1) % kTrailPoints;
    }
    const size_t count = m_trail.size();
    const size_t first = count < kTrailPoints ? 0 : m_trailNext; // oldest
    for (size_t i = 1; i < count; ++i) {
        const TrailPoint& a = m_trail[(first + i - 1) % count];
        const TrailPoint& b = m_trail[(first + i) % count];
        draw.DrawLine(a.position + vec3{0.f, 0.05f, 0.f}, b.position + vec3{0.f, 0.05f, 0.f},
                      b.grounded ? kGreen : kOrange);
    }

    // ── Velocity: actual (white) and requested (cyan) ──
    if (speed > 0.05f || std::fabs(controller.velocity.y) > 0.05f)
        draw.DrawArrow(chest, chest + controller.velocity * 0.25f, kWhite);
    if (HorizontalLength(controller.moveVelocity) > 0.05f)
        draw.DrawArrow(chest + vec3{0.f, 0.15f, 0.f},
                       chest + vec3{0.f, 0.15f, 0.f} + vec3{controller.moveVelocity.x, 0.f, controller.moveVelocity.z} * 0.25f,
                       kCyan);

    // ── The ground under the feet ──
    char text[DebugLabel::MAX_TEXT];
    RayHit hit;
    const LayerMask ground = LayerBit(CollisionLayer::World) | LayerBit(CollisionLayer::Dynamic);
    const vec3      from   = feet + vec3{0.f, 0.2f, 0.f};
    if (ctx.physics && ctx.physics->RayCast(from, {0.f, -1.f, 0.f}, kGroundProbe, ground, &hit)) {
        const float slope    = std::acos(Math::Clamp(hit.normal.y, -1.f, 1.f)) * Math::TO_DEG;
        const bool  walkable = slope <= controller.maxSlope;
        draw.DrawLine(from, hit.point, kGrey);
        draw.DrawArrow(hit.point, hit.point + hit.normal * 0.6f, walkable ? kGreen : kRed);
        draw.DrawCircle(hit.point + vec3{0.f, 0.02f, 0.f}, hit.normal, controller.radius, walkable ? kGreen : kRed);
        std::snprintf(text, sizeof(text), "slope %.1f deg%s  %.2f m below", slope, walkable ? "" : " (too steep)",
                      hit.distance - 0.2f);
        draw.DrawLabel(hit.point + vec3{0.f, -0.25f, 0.f}, text, walkable ? kGreen : kRed); // under the floor: no depth test
    } else {
        draw.DrawLine(from, from + vec3{0.f, -kGroundProbe, 0.f}, kRed);
    }

    // ── Read-out above the head (always visible) ──
    const char* state = grounded ? "GROUNDED" : (controller.velocity.y > 0.f ? "RISING" : "FALLING");
    std::snprintf(text, sizeof(text), "%.2f m/s  (top %.2f)", speed, m_topSpeed);
    draw.DrawLabel(head + vec3{0.f, 0.75f, 0.f}, text, kWhite);
    std::snprintf(text, sizeof(text), "vy %+.2f m/s  %s", controller.velocity.y, state);
    draw.DrawLabel(head + vec3{0.f, 0.5f, 0.f}, text, grounded ? kGreen : kOrange);
    std::snprintf(text, sizeof(text), "air %.2f s  jumps %u  y %.2f", m_airTime, m_jumps, feet.y);
    draw.DrawLabel(head + vec3{0.f, 0.25f, 0.f}, text, kGrey);

    UpdateGates(ctx, feet);
}

// ── Signs ──────────────────────────────────────────────────────────────────

void MovementLab::DrawSigns(const GameContext& ctx) const {
    for (const EntityID entity : EntitiesWith<LabLabel>(*ctx.scene)) {
        const LabLabel* label = ctx.scene->Get<LabLabel>(entity);
        if (!label) continue;
        mat4 world;
        ctx.scene->GetWorldTransform(entity, &world);
        const vec3 at = Position(world);
        const vec3 color{label->color.x, label->color.y, label->color.z};
        ctx.debugDraw->DrawLabel(at + label->offset, label->text, color, kWorldLabel);
        if (label->offset.y > 0.3f) ctx.debugDraw->DrawLine(at, at + label->offset * 0.9f, color * 0.5f);
    }
}

// ── Timing gates ───────────────────────────────────────────────────────────

void MovementLab::UpdateGates(const GameContext& ctx, const vec3& feet) {
    IDebugDraw& draw = *ctx.debugDraw;
    char        text[DebugLabel::MAX_TEXT];

    // Where each lane's start gate is, to measure the run's length
    std::unordered_map<int32_t, vec3> starts;
    const std::vector<EntityID> gates = EntitiesWith<LabGate>(*ctx.scene);
    for (const EntityID entity : gates)
        if (const LabGate* gate = ctx.scene->Get<LabGate>(entity); gate && gate->role == LabGateRole::Start) {
            mat4 world;
            ctx.scene->GetWorldTransform(entity, &world);
            starts[gate->lane] = Position(world);
        }

    for (const EntityID entity : gates) {
        const LabGate* gate = ctx.scene->Get<LabGate>(entity);
        if (!gate) continue;

        mat4 world;
        ctx.scene->GetWorldTransform(entity, &world);
        const vec3 at      = Position(world);
        const vec3 right   = Math::Normalize(vec3{world.m[0][0], 0.f, world.m[0][2]});  // local +X, flat
        const vec3 forward = Math::Normalize(vec3{-world.m[2][0], 0.f, -world.m[2][2]}); // local -Z, flat
        const vec3 left    = at - right * gate->halfWidth;
        const vec3 rightEnd = at + right * gate->halfWidth;

        // The gate: two posts and a bar
        const bool start = gate->role == LabGateRole::Start;
        const vec3 color = start ? kGreen : kRed;
        draw.DrawLine(left, left + vec3{0.f, 2.5f, 0.f}, color);
        draw.DrawLine(rightEnd, rightEnd + vec3{0.f, 2.5f, 0.f}, color);
        draw.DrawLine(left + vec3{0.f, 2.5f, 0.f}, rightEnd + vec3{0.f, 2.5f, 0.f}, color);
        draw.DrawLine(left + vec3{0.f, 0.02f, 0.f}, rightEnd + vec3{0.f, 0.02f, 0.f}, color);

        // Crossed this frame: in front of the gate now, behind it last frame, between the posts
        const vec3  toFeet  = feet - at;
        const float side    = Math::Dot(toFeet, forward);
        const bool  between = std::fabs(Math::Dot(toFeet, right)) <= gate->halfWidth;
        GatePass&   pass    = m_gates[entity];
        const bool  crossed = pass.known && pass.side < 0.f && side >= 0.f && between;
        pass.side           = side;
        pass.known          = true;

        LaneState& lane = m_lanes[gate->lane];
        if (crossed && start) {
            lane.running   = true;
            lane.startTime = m_time;
        } else if (crossed && lane.running) {
            lane.running   = false;
            lane.hasResult = true;
            lane.time      = m_time - lane.startTime;
            const auto s   = starts.find(gate->lane);
            lane.distance  = s != starts.end() ? HorizontalLength(at - s->second) : 0.f;
        }

        // Read-out on the gate
        if (start) {
            if (lane.running) std::snprintf(text, sizeof(text), "Lane %d: %.2f s ...", gate->lane, m_time - lane.startTime);
            else std::snprintf(text, sizeof(text), "Lane %d start", gate->lane);
        } else if (lane.hasResult && lane.time > 0.f) {
            std::snprintf(text, sizeof(text), "Lane %d: %.2f s, %.1f m, %.2f m/s", gate->lane, lane.time, lane.distance,
                          lane.distance / lane.time);
        } else {
            std::snprintf(text, sizeof(text), "Lane %d finish", gate->lane);
        }
        draw.DrawLabel(at + vec3{0.f, 2.8f, 0.f}, text, color, kWorldLabel);
    }
}