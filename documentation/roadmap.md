# Nox Engine — Roadmap

Everything that is still planned, in the order it will be built. Finished work and the design of existing features live in [`engine_design.md`](engine_design.md).

**How this file is used.** Each phase below is a *sketch*: the goal, why it sits where it does, what it depends on, the decisions that have to be made, rough steps and a milestone. Before a phase starts, its full design (decisions with options, step checklists, tests) is written out here and agreed. When the phase is finished, its section moves to *Completed Phases* in `engine_design.md` and is removed from this file.

Rules that apply to every phase:
- Every new system gets tests before the next phase starts (see [Testing](engine_design.md#testing)).
- Every delivery leaves a working editor.
- New editor features follow the [notification checklist](engine_design.md#checklist-for-new-features).
- Persistent settings are one struct + `NOX_SETTINGS` ([Phase 21](engine_design.md#phase-21--settings--editor-state-)); never hard-code a value a user or the project may want to change.
- New components are one header + one macro ([Phase 17](engine_design.md#phase-17--component-system--reflection-)); anything the editor edits goes through the undo system ([Phase 20](engine_design.md#phase-20--undo--redo-): `EditorCommands`).
- From Phase 22 on: **`game.exe` keeps working.** Every phase that touches runtime code keeps CI's package check and runtime smoke test (`nox_game.exe --frames 120`) green.

---

## Overview

| # | Phase | Track | Depends on |
|---|---|---|---|
| — | [Open items carried from reviews](#open-items-carried-from-reviews) | Housekeeping | — |
| 23 | [Editor icons](#phase-23--editor-icons) | Editor | 21 ✅ (user settings) |
| 24 | [Lighting: directional & point](#phase-24--lighting-directional--point) | Rendering | — |
| 25 | [Editor billboards & light gizmos](#phase-25--editor-billboards--light-gizmos) | Editor | 23, 24 |
| 26 | [PBR materials](#phase-26--pbr-materials) | Rendering | 19, 24 |
| 27 | [Material editor (Unreal-style)](#phase-27--material-editor-unreal-style) | Editor | 20, 26 |
| 29 | [Character controller & third-person camera](#phase-29--character-controller--third-person-camera) — **next, design agreed** | Gameplay | 28 ✅ |
| 30 | [glTF import](#phase-30--gltf-import) *(suggested)* | Assets | 26 |
| 31 | [Skeletal animation](#phase-31--skeletal-animation) | Animation | 29, 30 |
| 32 | [Prefabs](#phase-32--prefabs) *(suggested)* | Editor / Scene | 20 (entity UUIDs) |
| 33 | [Shadows](#phase-33--shadows) *(suggested)* | Rendering | 24 |
| — | [Backlog](#backlog) | — | — |

### Why this order

1. **Undo/Redo first** ✅ *(done: [Phase 20](engine_design.md#phase-20--undo--redo-), with entity UUIDs pulled forward from Phase 32)*. It is the one feature that gets more expensive with every editor feature built before it: each edit path (Inspector, gizmo, Scene Tree, Materials panel, Content Browser drops) must become a command. Today there are a handful of choke points — `ComponentEdit::Commit`, `SceneEdit`, `MaterialEditor` — so it is the cheapest it will ever be. Everything after it (light placement, the material editor) is born undoable.
2. **Settings and editor state next** ✅ *(done: [Phase 21](engine_design.md#phase-21--settings--editor-state-))*, because several later phases need somewhere to store things: input actions and the startup scene are *project* settings, the outline colour and camera speed are *user* settings, and the open panels and camera pose are *editor state*. Built once on reflection, so a settings struct is drawn by the same generic code as a component.
3. **`game.exe` before any new feature** ✅ *(done: [Phase 22](engine_design.md#phase-22--standalone-runtime-gameexe-); moved forward from Phase 29)*. Phases 13–21 built scene files, UUID assets, material assets, reflection and project settings, and every one of them claims to be editor-independent. Phase 22 proved it. Each new phase adds editor code, so finding the hidden editor dependencies gets more expensive over time, exactly like undo did. Doing it now also gives the gameplay phases a runtime to be verified in, and gives every later phase a CI check (package + runtime smoke test) that keeps the editor and runtime apart.
4. **Icons before billboards** — billboards *are* icons drawn in the scene, and the toolbar / Content Browser / Scene Tree icons use the same atlas.
5. **Lighting before billboards and PBR.** Lights are the main thing billboards exist for, and PBR is a lighting model — it needs light data to shade with. Lighting also forces the renderer groundwork (constant buffers instead of root constants, HDR target, tonemap, sRGB) that PBR then relies on.
6. **The material editor after PBR**, so it is designed around the real parameter set instead of texture + tint.
7. **Gameplay foundation: input → character → camera** is the minimum for something playable, built and checked in both editor Play mode and `game.exe`.
8. **Skeletal animation last of the requested features.** It is the largest, needs a file format that has skins (OBJ doesn't — hence glTF import first), and is most useful once there is a character to animate.

The rendering track (24 → 26 → 27) and the gameplay track (28 ✅ → 29) don't depend on each other. Phase 28 was done right after 22 to get a character moving sooner ([Phase 28](engine_design.md#phase-28--input-system-with-actions-)); Phase 29 only needs it.

---

## Open items carried from reviews

Still open from [Reviews & Fixes](engine_design.md#reviews--fixes) and earlier phases. Each is small; pick them up between phases or fold them into the phase noted.

- [ ] Debug-draw render regression test (`DrawDebugLines` clamping at `MAX_DEBUG_LINE_VERTS`, depth vs. no-depth PSO) — with `RecordingRenderer`.
- [ ] Per-pass GPU timing → **Phase 24** (the frame gets several passes there).
- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene (Phase 17). Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Scene Tree: expand to reveal a picked child (Phase 15).
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; ID buffer also picks billboards for free (see Phase 25).
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Phase 23 — Editor Icons

**Goal:** real icons everywhere the editor currently draws ImGui shapes or text: Content Browser tiles (folder, mesh, texture, material, scene), Scene Tree entity rows (by main component), component headers in the Inspector, toolbar buttons (Play/Pause/Stop, Move/Rotate/Scale, World/Local), menu items.

**Design questions to settle:**
- **Icon source.** Options: an icon font (e.g. a permissively licensed one merged into the ImGui font atlas — crisp at any DPI, single colour), or SVG/PNG icons rasterised into an atlas texture (multi-colour, needs a rasteriser for DPI scaling). An icon font is the quickest, sharpest start; Phase 25 billboards need textures in the 3D view, which argues for an atlas.
- **Editor assets vs. game assets.** Icons are editor content, not game content: they live in `editor/resources/` (not `game/assets/`), aren't UUID assets, and `game.exe` never ships them.
- **Icon per component type** comes from reflection metadata (`.Icon("light")`) with a fallback, so game components can have icons too. The metadata must stay inert in `game.exe` (Phase 22 rule).
- DPI: icons scale with `GetDpiScale()`; rebuild the atlas on DPI change.

**Rough steps:** icon atlas / font loading in `editor_theme` → `EditorIcons::Get(id)` + component icon metadata → replace the ImGui-drawn shapes in the Content Browser → toolbar, Scene Tree, Inspector headers.

**Milestone:** no hand-drawn placeholder icons left; a game component with `.Icon(...)` shows its icon in the Scene Tree and Inspector without editor changes.

---

## Phase 24 — Lighting: Directional & Point

**Goal:** scenes are lit by real lights. `nox.DirectionalLight` (colour, intensity, direction from the entity's rotation) and `nox.PointLight` (colour, intensity, range), reflected components like any other.

**Renderer groundwork (Step 1, before lights):** the current mesh path uses 60 root constants and a texture × tint pixel shader. Lighting needs:
- **Per-frame constant buffer** (camera, light data) and a **per-draw** buffer, replacing root constants; per-frame ring-buffered upload heaps sized for frames in flight.
- **HDR render target** (`R16G16B16A16_FLOAT`) + a **tonemap pass** (ACES or similar) into the back buffer / view target, with exposure. Lights with physical-ish intensities blow out an 8-bit target. The runtime's back-buffer path from Phase 22 gets the same tonemap.
- **Correct colour spaces:** colour textures sampled as sRGB, data textures (normal/roughness, Phase 26) as linear. Needs an sRGB flag in texture `.meta` import settings and cooked format.
- Per-pass GPU timing (carried item) — the frame now has several passes.

**Design questions to settle:**
- **Forward vs. deferred.** For directional + a modest number of point lights, plain **forward** shading with a light list in a structured buffer is simplest and handles transparency later. Clustered/tiled forward is the upgrade path if light counts grow. Recommendation to evaluate: forward, max N point lights per frame (e.g. 64), light culling by distance on the CPU.
- **Shading model for this phase.** Write the light loop so the BRDF is one function — Lambert + Blinn-Phong now, GGX in Phase 26 — so Phase 26 doesn't touch the light code.
- **Ambient.** A scene-level ambient colour (or hemisphere sky/ground colours) so unlit sides aren't black; IBL comes with PBR.
- **Where scene-wide settings live** (ambient, exposure): a `nox.Environment` component on one entity, or scene-level data in `.noxscene` next to `entities`.
- Debug views: unlit, lighting only, normals.

**Rough steps:** CB groundwork + `RecordingRenderer` updates → HDR + tonemap → sRGB import setting → light components + `RenderSystem` collects lights → shader light loop → ambient / environment → debug view modes.

**Milestone:** the default scene is lit by a directional light and a few coloured point lights, editable in the Inspector, saved with the scene, identical in the Scene view, the Game view and `game.exe`.

---

## Phase 25 — Editor Billboards & Light Gizmos

**Goal:** entities without a visible mesh (lights, cameras, empties with gameplay components) show a camera-facing icon in the Scene view that can be clicked to select them, plus shape gizmos for lights.

**Design questions to settle:**
- **Rendering:** screen-aligned quads using the Phase 23 atlas, constant pixel size (like the outline width), depth-tested with a faded "behind geometry" mode, Scene view only, never in `game.exe`.
- **Which icon:** from component metadata (Phase 23's `.Icon`), with a priority when an entity has several (light > camera > other).
- **Picking:** test billboard screen rects before mesh bounds (planned), or switch picking to a GPU ID buffer, which handles billboards, meshes and the hollow-mesh case in one go (carried item).
- **Light gizmos through debug draw:** directional = arrow along its direction; point = range sphere (wireframe, only when selected or always faint). Camera = frustum.
- User settings: billboard size, show/hide per category (Show menu in the Scene view toolbar, like Unreal's).

**Milestone:** every light and camera is visible and clickable in the Scene view; selecting a point light shows its range; nothing of this appears in the Game view or `game.exe`.

---

## Phase 26 — PBR Materials

**Goal:** physically based, metallic-roughness materials (the glTF model, also used by Unreal and Unity's standard shaders) lit by the Phase 24 lights.

**Material parameters (`.noxmat` v2):** base colour (texture + factor), metallic & roughness (packed texture + factors), normal map (+ strength), ambient occlusion, emissive (texture + colour + intensity), plus alpha mode (opaque / masked with cutoff; blended later). v1 files load as base colour + defaults.

**Design questions to settle:**
- **BRDF:** Cook-Torrance with GGX distribution, Smith-GGX geometry, Schlick Fresnel; Lambert diffuse. Energy conservation between diffuse and specular.
- **Tangents for normal mapping:** vertex tangents in `.noxmesh` (format bump) generated in the cooker (MikkTSpace-compatible, so normal maps baked elsewhere look right), or derivatives in the shader as a stopgap.
- **Texture pipeline:** mipmap generation in the cooker (needed — roughness and normal maps alias badly without mips), per-texture import settings in `.meta` (sRGB, normal-map flag, mips, later compression), `.noxtex` version bump. BC compression (BC7 / BC5 for normals) can be a later step.
- **Image-based lighting:** without it, metals look black. Options in increasing cost: constant ambient → hemisphere ambient → environment cubemap with prefiltered specular + irradiance (split-sum with a BRDF LUT). Recommendation to evaluate: at least a prefiltered environment map from one HDR sky, computed at cook/load time.
- **Shader variants:** a material without a normal map shouldn't pay for one — feature flags in the material, a small fixed set of PSOs, or one uber-shader with branches. Decide before the material editor adds more parameters.

**Rough steps:** `.noxmat` v2 + migration → texture mips + import settings → mesh tangents → GGX shading + material constant buffer → IBL → PSO/variant handling → validation scene (a grid of spheres from rough to smooth, dielectric to metal).

**Milestone:** the classic roughness × metallic sphere grid renders plausibly under a directional light and an environment; existing scenes still load with materials converted.

---

## Phase 27 — Material Editor (Unreal-style)

**Goal:** the Materials panel becomes a material editor in the spirit of Unreal's Material Instance editor (without the node graph): a live preview viewport on one side, grouped parameter details on the other, a toolbar with Save / Revert / Browse.

**Features to design:**
- **Preview viewport** — its own render view (the Phase 15 multi-view path), preview mesh selector (sphere, cube, plane, cylinder, or any mesh asset), orbit camera, preview light / environment toggle, background options.
- **Details panel** — parameter groups (Base Colour, Surface, Normal, Emissive, Advanced) with collapsible headers, texture slots with **thumbnails**, drag-and-drop textures onto slots (already exists for one slot), a reset-to-default arrow per parameter that differs from default (Unreal's yellow arrow).
- **Material instances (consider):** a `.noxmat` can name a *parent* material and override only some parameters — Unreal's Material / Material Instance split, which the engine's original design already pointed toward. Changing the parent updates every child. Decide whether this belongs here or later.
- **Rendered thumbnails** for materials (and meshes, textures) in the Content Browser — the preview renderer from this phase, rendered into a small atlas and cached in `.nox/thumbnails/` (planned since Phase 18).
- Several material editor windows open at once (one per material, as in Unreal), each with its own dirty `*`.
- All edits through Phase 20 commands; Phase 19 dirty tracking and save rules unchanged.

**Milestone:** opening a material shows a lit, rotatable preview that updates live while dragging any parameter; Content Browser tiles show rendered thumbnails.

---

## Phase 29 — Character Controller & Third-Person Camera

**Goal:** a playable third-person character: walk, run, jump, collide with the level, and a camera that follows behind it without clipping into walls.

**Status:** design agreed (A1 — kinematic `CharacterVirtual`). Steps below.

### Decisions

| # | Question | Decision | Why |
|---|---|---|---|
| 1 | Kinematic or dynamic | **A1: Jolt `CharacterVirtual`** behind `IPhysics`. *(A2, a dynamic capsule with locked rotation, was rejected: friction on walls, bouncing on steps, slides on slopes, tuning fights the solver.)* | Precise, no jitter, built-in step climbing, slope limit and floor sticking — the standard for action games. |
| 2 | Who owns gravity and jumping | **Engine side, in `CharacterSync`** (not in the physics DLL). The physics module only *moves* the capsule with a given velocity and reports ground state. | Testable with `RecordingPhysics`, no Jolt needed; the physics module stays a thin wrapper. |
| 3 | How game code drives a character | Through the **component**, not a handle: game code writes `nox.CharacterController::moveVelocity` / `jumpSpeed` in `Update`, and reads `grounded` / `velocity` back. | The scene never stores physics IDs ([Decision 1](engine_design.md)); works the same in Play mode, `game.exe` and hot reload. Keeps the Phase 28 rule: input is read in `Update`, never in a fixed step. |
| 4 | Fixed step vs. frame | The character is moved **in the fixed physics step** (with everything else). The velocity set in `Update` of frame N is used by the steps of frame N+1. | One frame of latency is invisible; mixing variable and fixed steps causes tunnelling and frame-rate-dependent jumps. Render interpolation is a later item if 60 Hz steps look stuttery at high frame rates. |
| 5 | Physics queries | `RayCast` and `SphereCast` on `IPhysics` (closest hit only for now), with a **layer mask**. | The camera needs a sphere cast now; combat hit detection reuses both later. |
| 6 | Collision layers | Fixed set in `types.hpp`: `World` (static), `Dynamic`, `Character`, `Enemy` (reserved), `Trigger` (reserved). A fixed collision matrix in the physics module. `RigidBodyComponent` gets a `layer` field (default by motion type, so existing scenes don't change). | Enough for player vs. world vs. enemies; an editable matrix in project settings can come with triggers (backlog). |
| 7 | Camera: engine or game code | **Engine component `nox.ThirdPersonCamera`** on the camera entity + a `CameraRig` system run by `PlaySession`. | Reusable for every character, editable in the Inspector, identical in Play mode and `game.exe`. |
| 8 | Camera collision | Sphere cast from the pivot (target + offset) to the wanted position, ignoring the `Character` layer; **pull in at once, ease back out** (`returnSpeed`). | Standard behaviour; never clips, never pops outward. |
| 9 | Lock-on | Not built now. The rig has one `lookOverride` hook (a target `EntityUUID`, empty = orbit). | Designed in, built in the combat phase. |
| 10 | Root-entity limit | **Kept**: characters and camera rigs must be root entities, like rigidbodies (warning otherwise). | Lifting it means world ↔ local decomposition everywhere; nothing needs it yet. |
| 11 | Camera-relative movement | The rig publishes its **yaw** in the component's runtime fields; game code turns `Move` into world space with it. | Game decides feel; the engine only exposes the frame of reference. |

### API sketch

```cpp
// types.hpp
enum class CollisionLayer : uint8_t { World, Dynamic, Character, Enemy, Trigger, Count };
using LayerMask = uint32_t;                      // bit per CollisionLayer
constexpr LayerMask LayerBit(CollisionLayer l) { return 1u << uint32_t(l); }

// i_physics.hpp
struct RayHit { BodyID body; vec3 point; vec3 normal; float distance; };

using CharacterID = uint32_t;
constexpr CharacterID INVALID_CHARACTER = UINT32_MAX;

struct CharacterDesc {
    vec3  position;          // capsule bottom (feet), world space
    float radius      = 0.35f;
    float height      = 1.8f;  // total, feet to top
    float maxSlope    = 50.f;  // degrees
    float stepHeight  = 0.35f;
    float snapDistance= 0.3f;  // stick to the floor walking down slopes/steps
    CollisionLayer layer = CollisionLayer::Character;
};

enum class GroundState : uint8_t { InAir, OnGround, OnSteepGround };
struct CharacterState { vec3 position; vec3 velocity; GroundState ground; vec3 groundNormal; };

// New IPhysics methods
virtual bool        RayCast(const vec3& from, const vec3& dir, float maxDistance, LayerMask mask, RayHit* hit) = 0;
virtual bool        SphereCast(const vec3& from, const vec3& dir, float maxDistance, float radius, LayerMask mask, RayHit* hit) = 0;
virtual CharacterID CreateCharacter(const CharacterDesc& desc) = 0;
virtual void        DestroyCharacter(CharacterID id) = 0;
virtual void        MoveCharacter(CharacterID id, const vec3& velocity, float deltaTime) = 0; // collide-and-slide, steps, snap
virtual void        GetCharacterState(CharacterID id, CharacterState* out) = 0;
virtual void        SetCharacterPosition(CharacterID id, const vec3& position) = 0; // teleport, zero velocity
```

`BodyDesc` gets `CollisionLayer layer`. `GetDebugBodies` also reports characters (capsule, `MotionType::Kinematic`), so the editor's collider overlay shows them without changes.

```cpp
// nox.CharacterController (engine component)
struct CharacterControllerComponent {
    // Authored
    float radius = 0.35f, height = 1.8f, maxSlope = 50.f, stepHeight = 0.35f;
    float snapDistance = 0.3f, gravityScale = 1.f;
    // Runtime (hidden, not saved): game → engine
    vec3  moveVelocity;   // horizontal, m/s
    float jumpSpeed;      // > 0: jump this frame if grounded, consumed by the step
    // Runtime (hidden, not saved): engine → game
    vec3  velocity; bool grounded;
};

// nox.ThirdPersonCamera (engine component, on the camera entity)
struct ThirdPersonCameraComponent {
    EntityUUID target;  vec3 pivotOffset = {0, 1.5f, 0};
    float distance = 4.f, minPitch = -60.f, maxPitch = 70.f;
    float yawSpeed = 0.15f, pitchSpeed = 0.1f;          // degrees per Look unit
    float followLag = 0.08f, returnSpeed = 4.f, collisionRadius = 0.25f;
    char  lookAction[32] = "Look";
    EntityUUID lookOverride;                            // lock-on hook, unused for now
    // Runtime (hidden, not saved)
    float yaw, pitch, currentDistance;
};
```

Runtime fields need a reflection flag that hides them in the Inspector **and** keeps them out of `.noxscene` — add `FieldFlags::Transient` (Hidden + not serialized) if `Hidden` alone still saves them.

### Frame order (PlaySession)

```
PollEvents → UpdateInput
PlaySession::Tick:
   fixed steps ×N:  CharacterSync::Step  (gravity, jump, MoveCharacter, write transforms)
                    physics Step         (rigidbodies)
   game->Update(dt)                      (reads input, writes moveVelocity / jumpSpeed)
   CameraRig::Update(dt)                 (reads Look, follows target, collides, writes camera transform)
Render
```

The camera runs **after** the game update and every frame (not in the fixed step), so it is smooth at any frame rate. `PlaySession` gets `SetInput(IInput*)`; with no input the rig just follows.

### Steps

**Step 1 — Layers and queries**
- [ ] `CollisionLayer`, `LayerMask` in `types.hpp`; `layer` in `BodyDesc` and `RigidBodyComponent` (defaulted from the motion type, scene load unchanged for old files).
- [ ] Jolt object layers / broad-phase layers and the collision matrix from the enum.
- [ ] `RayCast`, `SphereCast` in the physics module.
- [ ] Tests: ray hits the floor at the right point/normal/distance; misses return false; a mask without `World` ignores the floor; sphere cast stops a radius short of a wall; a box on the `Dynamic` layer is hit only when the mask includes it. Existing physics tests unchanged.

**Step 2 — Character in the physics module**
- [ ] `CreateCharacter` / `DestroyCharacter` / `MoveCharacter` / `GetCharacterState` / `SetCharacterPosition` with `CharacterVirtual::ExtendedUpdate` (stair walking, floor sticking); characters listed in `GetDebugBodies`.
- [ ] Tests (real Jolt): stands on a floor (`OnGround`); stopped by a wall and slides along it; climbs a 0.3 m step, not a 0.5 m one; walks up a 30° slope, not a 60° slope (`OnSteepGround`); walking down a slope stays `OnGround`; teleport works; create/destroy 1000× doesn't leak.

**Step 3 — `nox.CharacterController` + `CharacterSync`**
- [ ] Component (one header + macro), `FieldFlags::Transient` if needed.
- [ ] `CharacterSync` inside `PhysicsSync`: `Begin` creates a character per root entity with the component (an entity with both a rigidbody and a controller: controller wins, warning); `Step` applies gravity × scale, consumes `jumpSpeed` when grounded, calls `MoveCharacter`, writes position + runtime state back; `OnTransformEdited` teleports; `End` destroys.
- [ ] Editor: collider overlay shows the capsule; Inspector edits in Play mode teleport it.
- [ ] Tests (`RecordingPhysics`): created/destroyed counts; gravity accumulates while in air and resets on ground; jump only when grounded, consumed once; parented controller skipped with warning; transient fields not saved in `.noxscene`; snapshot restore after Stop.

**Step 4 — Player in `game.dll`**
- [ ] The `Player` entity gets `nox.CharacterController`; `GameModule` sets `moveVelocity` from `Move` (walk / run speed, `Run` action added to the default bindings: Left Shift / left stick click) and `jumpSpeed` from `Jump`. The hand-written `velocityY` / `groundY` code is removed (keep `score` as the first `GameState` field).
- [ ] Default scene: floor, a ramp (30°), a steep ramp (60°), a staircase (0.25 m steps), a few walls and boxes.
- [ ] Tests: scripting/game tests still pass; `nox package` + `nox_game.exe --frames 120` green.

**Step 5 — `nox.ThirdPersonCamera` + `CameraRig`**
- [ ] Component; `CameraRig` system in `engine.systems` (editor, tests and `game.exe`), driven by `PlaySession`.
- [ ] Orbit from `Look` (mouse delta / right stick), pitch clamp, follow lag, sphere-cast collision ignoring `Character`, pull in at once / ease out. Writes the camera entity's local transform (root only).
- [ ] Game code moves the player relative to the rig's yaw and turns the capsule to face the move direction.
- [ ] Tests: orbit maths (yaw/pitch from Look, clamping); target missing → no crash, no move; a wall between pivot and camera pulls it in to `hit − radius`; after the wall is gone the distance eases back, never jumps; lag converges; works with a null `IInput`.

**Step 6 — Soak, docs**
- [ ] Soak: 10 000 random frames of move/jump input over the test level — character never ends inside geometry (ray down always finds floor), never NaN; Play/Stop 200× with a character and camera: bodies, characters and handles back to baseline.
- [ ] `engine_design.md` *Phase 29* section, this section removed, overview updated.

**Milestone:** in Play mode and in the packaged `game.exe` you control a capsule with keyboard or gamepad around the default scene — slopes, steps, jumping — with a smooth follow camera that never goes through walls.

---

## Phase 30 — glTF Import *(suggested)*

**Goal:** import `.gltf` / `.glb` alongside `.obj`. OBJ has no skeletons, skins, animations, tangents or PBR materials, so skeletal animation needs a richer source format; glTF is the open standard, exported by Blender and most DCC tools, and its material model *is* Phase 26's.

**Design questions to settle:**
- Parser: a small, permissively licensed glTF loader from vcpkg (e.g. cgltf) inside `engine.cooker.objects`, like stb.
- **One source file, several assets.** A `.glb` can hold meshes, materials, textures, a skeleton and animation clips. The current model is one source → one UUID. Options: sub-asset UUIDs stored in the source's `.meta` (Unity's approach), or import into separate source files. Decide early — it affects the scanner, database, Content Browser (expandable tiles), `.meta` format and `--package`.
- Import settings in `.meta`: scale, up-axis, which parts to import, material generation (create `.noxmat` files or not).
- Static meshes first (multiple primitives → submeshes), then materials, then (in Phase 31) skins and clips.

**Milestone:** a `.glb` dropped into the Content Browser produces a mesh with correct tangents and, optionally, PBR materials that look like they do in Blender.

---

## Phase 31 — Skeletal Animation

**Goal:** animated characters: skinned meshes, animation clips, playback and blending, driven by gameplay.

**Design questions to settle:**
- **Asset types:** `Skeleton` (joint hierarchy, inverse bind poses), skinned `Mesh` (joint indices + weights per vertex, format bump), `AnimationClip` (per-joint T/R/S keys, sampled or keyframed). Cooked binary formats like `.noxmesh`.
- **Runtime:** sampling (lerp positions/scales, slerp/nlerp rotations), local → model-space pose, skinning matrices; **GPU skinning** in the vertex shader from a per-draw joint-matrix structured buffer (a compute pre-skin pass is the alternative when several passes reuse the result — shadows, outline).
- **Components:** `nox.SkinnedMesh` (mesh, skeleton), `nox.Animator` (current clip, time, speed, loop). Animation update runs before rendering; skinned bounds for picking/culling.
- **Blending:** crossfades between clips first; then a 1D blend space for locomotion (idle → walk → run by speed from the Phase 29 controller). A full state machine and animation graph are later phases.
- **Hack-and-slash needs:** animation events / notifies at frame times (hit windows, footsteps, VFX) delivered to game code; root motion for attacks (decide: extract on import, apply through the character controller). Attaching an entity to a joint (weapon in hand) — socket transforms.
- **Editor:** play / scrub a clip on the selected entity in Edit mode, show the skeleton with debug draw, an animation preview in the Content Browser (reuses Phase 27's preview viewport).
- Hot reload of game code mustn't reset animation state (animation state lives in components → already handled by Phase 17's snapshot).

**Milestone:** the Phase 29 character is a skinned glTF model that blends idle/walk/run with speed and plays an attack clip whose hit frame fires an event in `game.dll`; a sword entity follows the hand joint.

---

## Phase 32 — Prefabs *(suggested)*

**Goal:** reusable entity templates (`.noxprefab` assets) — essential for a hack-and-slash with many enemy types and pickups. Placed instances keep a link to the prefab; edits to the prefab propagate; per-instance overrides are kept.

**Design questions to settle:**
- **Entity UUIDs** come from [Phase 20](engine_design.md#phase-20--undo--redo-) Step 1; prefab entities use them to match instance overrides to the prefab.
- Override storage: per-field diffs by reflected field name (Phase 17 makes this possible).
- Nested prefabs: later, but don't design them out.
- Spawning from `game.dll` at runtime (`scene->Instantiate(prefabId, transform)`) — enemies, projectiles. Must work in `game.exe`.
- Content Browser: drag an entity from the Scene Tree into the browser to create a prefab.

**Milestone:** an enemy prefab placed five times; changing its health in the prefab updates all five except the one with an override; `game.dll` spawns instances at runtime.

---

## Phase 33 — Shadows *(suggested)*

**Goal:** shadows from the directional light (and later point lights), which matter a lot for reading depth in third-person combat.

**Design questions to settle:** single shadow map fitted to the camera frustum first, then cascaded shadow maps (CSM) with stable cascades (no shimmering); PCF filtering; depth bias / normal offset; point-light shadows (cube maps) only for a few lights; shadow settings in project settings; skinned meshes cast shadows (Phase 31 skinning reused in the shadow pass).

**Milestone:** the character casts a stable, soft-edged shadow from the sun at all camera distances without acne or peter-panning.

---

## Backlog

Not scheduled yet; ideas that would help the engine and the hack-and-slash game. Promote one into a numbered phase when it becomes the bottleneck.

| Item | Why it helps | Natural slot |
|---|---|---|
| Frustum culling (+ bounds per entity) | Free performance as levels grow; uses mesh bounds already in the renderer | With Phase 24 or 33 |
| Physics triggers, collision events, layers | Hitboxes / hurtboxes, pickups, damage zones | With Phase 29 (queries) or right after |
| Multi-select in the editor | Move/delete several entities; outline already supports it | After Phase 20 |
| Audio components (`nox.AudioSource`, listener on the camera) | `IAudio` exists but nothing in the scene uses it | Any time after 28 |
| Particles / VFX (CPU first) | Hit sparks, slashes, dust — core hack-and-slash feel | After 26 |
| Skybox / sky from the IBL environment | The environment map from Phase 26 doubles as the background | With 26 |
| Cooked binary scenes for `game.exe` | Faster loads, no JSON parser in shipping builds | After 22 |
| Package only referenced assets | Smaller packaged builds; reference walk by reflection over `AssetID` fields | After 22 |
| Editor *Launch Standalone* button | Run the packaged game from the editor | After 22 |
| Autosave + crash recovery of unsaved scenes | The crash handler exists; pair it with an autosave file | After 21 (settings exist) |
| Asset reference counting and unloading | Memory stays bounded when switching scenes | Before levels get large |
| In-game debug console / stats overlay | Tweak values and see FPS in `game.exe` | After 22 |
| Animation state machine / graph | Combat combos, hit reactions, locomotion states | After 31 |
| Navigation mesh + AI (Recast/Detour) | Enemies that chase the player | After 29 |