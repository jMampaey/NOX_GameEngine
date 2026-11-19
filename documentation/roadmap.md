# Nox Engine — Roadmap

What to build next, in order. How the engine works now is described in
[`engine_design.md`](engine_design.md).

**How this file is used.** Each item is a *sketch*: the goal, what it needs first,
the decisions to make, rough steps and when it's done. Before work starts, the item's
full design (decisions with options, steps, tests) is written out here and agreed.
When it's finished, its lasting design decisions are merged into `engine_design.md`
and the item is removed from this file.

Rules for everything on this list:
- Every new system gets tests before moving on (see [Testing, CI and conventions](engine_design.md#9-testing-ci-and-conventions)).
- Every delivery leaves a working editor.
- New editor features follow the [editor UI rules](engine_design.md#editor-ui-rules), including the notification checklist.
- Persistent settings are one struct + `NOX_SETTINGS` ([Settings](engine_design.md#settings)); never hard-code a value a user or the project may want to change.
- New components are one header + one macro ([Components](engine_design.md#components)); anything the editor edits goes through the undo system ([Undo and redo](engine_design.md#undo-and-redo): `EditorCommands`).
- **`nox_game.exe` keeps working.** Anything that touches runtime code keeps CI's package check and runtime smoke test (`nox_game.exe --frames 120`) green.
- New public API in `shared/include` is documented with `///` in the same change; `nox docs` stays at 0 warnings.

---

## Next up: first release (v0.1.0)

The goal of v0.1.0 is one claim, backed by a playable demo and an article:
**a DLL-based engine with a real editor, built for a hack & slash.** The editor side
already supports it; what's missing is what the demo and the article's screenshots show:
one attack that hits. glTF import, the depth prepass, shadows, skeletal animation and
the HDR sky are done ([Models (glTF)](engine_design.md#models-gltf),
[Depth prepass](engine_design.md#depth-prepass), [Shadows](engine_design.md#shadows),
[Skeletal animation](engine_design.md#skeletal-animation),
[Environment maps and sky](engine_design.md#environment-maps-and-sky)).

| | What | Needs first |
|---|---|---|
| 1 | [Physics triggers and a first attack](#physics-triggers-and-a-first-attack) | Skeletal animation (done: notifies, sockets) |
| 2 | [Stats overlay in nox_game.exe](#stats-overlay-in-nox_gameexe) | — |
| 3 | [Demo scene](#demo-scene) | 1–2 |
| 4 | [Release v0.1.0](#release-v010) | Demo scene |

**Why this order:**
- **Triggers + attack** prove "built for hack & slash"; the **stats overlay** gives the article real numbers.
- **Demo scene** last among features: building it surfaces the bugs that actually matter, and those are fixed before the release.

**Cut line if v0.1.0 needs to ship sooner:** drop 2 (stats overlay). The attack and the demo are never cut.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer would also replace the billboards' screen-rect test ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)) and let clicks go through an alpha-masked material's holes.
- [ ] Per-object selection outlines: with several entities selected, outline each one where it overlaps another selected entity (an ID per object in the outline mask instead of one shared bit). Today the selection is outlined as one shape ([Selection outline](engine_design.md#selection-outline)).
- [ ] Alpha-masked detail that thins out with distance (chain-link fences, foliage): alpha-to-coverage, or mips that preserve alpha coverage in the cooker.
- [ ] Skinned selection outline: `DrawOutline` takes no joints, so an animated mesh is outlined in its bind pose. Joints per outlined mesh (or the scene pass's queued items) fix it.
- [ ] HDR sky, validation: compare `pbr_validation.noxscene` (metal spheres, every roughness) with the glTF sample viewer using the same HDRI; check in RenderDoc that the sky pass only touches uncovered pixels ([Environment maps and sky](engine_design.md#environment-maps-and-sky)).
- [ ] HDR sky, content: a CC0 Poly Haven HDRI in `game/assets/environments/` (listed in the third-party notices) for the validation scene and the demo, in place of the generated test maps; an environment in the CI smoke-test scene, so `nox_game.exe --frames 120` covers IBL and the sky.
- [ ] HDR sky, editor: grey out Sky / Ground Color while an environment map is set (needs an "enabled if" next to `VisibleIf`); a toast when an `.hdr` fails to cook (today: the Console and the Inspector's status line).
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Physics triggers and a first attack

**Goal:** one sword swing that knocks a prop away and damages a dummy — the smallest proof that Nox is built for hack & slash. Moved forward from the backlog for v0.1.0.

**Done when:** pressing attack plays the clip, the hitbox is active only during the hit window, a dummy loses health once per swing, a crate gets knocked away, and all of it works in `nox_game.exe`.

### Decisions (agreed)

**D1 — The hitbox is a swept shape query, not a body.** The hitbox lives on an entity under the weapon socket, i.e. a *child*, and `PhysicsSync` only simulates root entities (Decision 9). So instead of a sensor body, `IPhysics::SweepShape(shape, fromPose, toPose, mask, hits, max)` returns every body and character the shape touches between two poses. The attack system keeps the hitbox's world pose from its last sweep and sweeps from there to the current pose every fixed step, so a fast swing can't pass through a target between two steps.
- Translation is swept exactly (Jolt `CastShape`, all-hits collector). Rotation can't be cast, so the path is split into pieces of at most 15° (slerp), each overlapped at its start and cast along its translation; a last overlap checks the end pose. At most 8 pieces; a bigger turn in one sweep uses bigger pieces and prints a warning.
- Bodies the shape is already inside are hits at fraction 0. Each body or character is reported once, at its first touch; hits are sorted by fraction. Characters are found through their inner body and come back as a `CharacterID`.
- The first step after `HitStart` has no previous pose: it sweeps from the current pose to itself (an overlap).
- *Known limit:* the centre moves in a straight line between two samples. An arc is only as fine as the pose sampling (once per frame, from the animation).
- *Rejected:* kinematic sensor bodies on the socket children — breaks Decision 9 and needs world-to-local writeback every step.

**D2 — Triggers are Jolt sensor bodies on root entities.** A `nox.Trigger` component (shape, sizes, layer mask of what it reports). `PhysicsSync` creates it as a static sensor (`mIsSensor`) on the Trigger layer. For level volumes: damage zones, doors, checkpoints.

**D3 — Contact events go through one queue, drained on the main thread.** Jolt's `ContactListener` runs on job threads; it only pushes `{bodyA, bodyB, kind, point, normal}` into a mutex-guarded vector. After `Step`, `PhysicsSync` drains it, maps bodies to entities and publishes `EVENT_TRIGGER_ENTER` / `EVENT_TRIGGER_EXIT` and `EVENT_COLLISION_BEGIN` / `EVENT_COLLISION_END` (payload `{entityA, entityB, point, normal}`). One writer per resource. Exits come from `OnContactRemoved` (body IDs only, which is enough).

**D4 — The layer matrix is a project setting.** `settings.Project.Collision` (`ProjectCollisionSettings`): one bool per pair of layers, so it is symmetric by construction and reads as words in the project file; the defaults are `CollisionMatrix::Default()`, the table the engine always had. `ProjectSettings::CollisionMatrixFrom` turns it into a `CollisionMatrix`; `PlaySession` hands it to `IPhysics::SetCollisionMatrix` on `Begin` and when it changes while playing (editor and `nox_game.exe` alike). The physics filters read the module's live matrix; dynamic bodies are woken on a change so nothing is left floating. Queries keep filtering by their own mask. Project Settings → Physics shows it as a half grid (`CollisionMatrixEditor`).

**D5 — The hit window comes from notifies.** The attack clip gets `HitStart` and `HitEnd` notifies. A game-side `Attack` component holds the hitbox entity (`EntityUUID`), damage, impulse and mask, plus transient `active`, the last swept pose and `hitThisSwing`. `HitStart` clears the list and activates; `HitEnd` deactivates. Each target is hit at most once per swing.

**D6 — Damage is the game's, knockback the engine's.** Damage subtracts from `game.Health` and respects `invulnerable`. Knockback uses `IPhysics::AddImpulse(BodyID, vec3)` on the target's body (the game reaches `PhysicsSync::BodyOf` through the game context): attacker to target, flattened, plus a small upward kick.

**D7 — Editor feedback.** The collider overlay draws trigger volumes in their own colour; while playing, an active hitbox is drawn red with debug draw, so the hit window can be checked by eye.

### Steps

Each leaves a working editor and green CI.

1. *(Done.)* **`SweepShape` + `AddImpulse`** in `IPhysics` and `PhysicsModule`. Both are non-pure virtuals with no-op defaults, so the test fakes of `IPhysics` keep compiling. Tests (`tests/modules/test_physics_sweep.cpp`): a thin wall hit by a fast sweep and missed by overlaps at both ends; two targets in order; a turning blade hits a target on its arc and misses it held still; starting inside a body gives fraction 0; one report per body; mask filtering; characters come back as characters; `maxHits` and the null buffer; invalid arguments and before `Init`; impulse / mass on a dynamic body, nothing on a static one.
2. *(Done.)* **Layer matrix setting** and the Project Settings grid. Tests (`test_physics_layers.cpp`, `test_collision_settings.cpp`): the default matches the old table; `Set` keeps it symmetric; a non-symmetric matrix is repaired; a cleared World / Dynamic pair drops a box through the floor, also one already asleep on it; a cleared Dynamic / Dynamic pair lets boxes pass through each other; a cleared World / Character pair drops a character; the settings' defaults equal the default matrix; every pair has one bool in either order; project-file round trip and a file without the section; `PlaySession` sends the matrix on `Begin` and on a change, not when unchanged or stopped.
3. *(Done.)* **Contact queue + collision events** for solid bodies. `IPhysics::DrainContacts` (non-pure, like steps 1–2) hands out `ContactEvent`s: a `ContactQueue` listener counts sub-shape contacts per body pair under a mutex and queues a Begin at 0→1 and an End at 1→0; `DestroyBody` / `DestroyCharacter` forget a body's pairs without an End. Jolt removes a pair's contacts when its bodies fall asleep and adds them back on waking; the queue parks such a pair instead (no End, no second Begin), and ends it only if its bodies are awake for two steps without Jolt re-adding it (moved apart while asleep). `PhysicsSync` drains after the write-back and publishes `EVENT_COLLISION_BEGIN` / `EVENT_COLLISION_END` (IDs 2 and 3, `physics_events.hpp`; 4–5 reserved for triggers) with a `CollisionEvent` of two entities, when `PlaySession::SetEventBus` gave it a bus; `Begin` and `End` throw leftovers away. Characters only touch dynamic bodies this way. Tests (`test_physics_contacts.cpp`, `test_collision_events.cpp`): one Begin for a landing box however long it lies; End when lifted, a new Begin when it lands again; mid-air pairs; nothing for a cleared layer pair; character contacts come back as characters; destroying a body leaves no End and nothing queued; counting and partial drains; entities in the payload, positions already written when it fires, End on moving away, nothing published on `End()` and a clean next session, contacts dropped without a bus.
4. *(Done.)* **`nox.Trigger`**: `TriggerDesc` in `types.hpp` (shape, sizes, `reportDynamic` / `reportCharacters` / `reportEnemies`), its component header in `engine/scene/src/components/trigger.hpp` (order 42, icon `scan`). `BodyDesc::is_sensor` makes a static Jolt sensor on the Trigger layer that also sees kinematic bodies (characters); `ContactEvent::sensorA` / `sensorB` say which side is one; `DebugBodyInfo::sensor` draws it yellow. `PhysicsSync` creates one per root entity with the component (skipped with a warning next to a rigidbody or character controller) and publishes `EVENT_TRIGGER_ENTER` / `EVENT_TRIGGER_EXIT` (`TriggerEvent {trigger, other}`) when the trigger reports the other side's layer, read from the component at that moment; contacts with a sensor are never collision events. The sleep parking from step 3 means a body resting inside stays inside. Tests (`test_physics_sensors.cpp`, `test_trigger_events.cpp`): a box falls through untouched with one enter and one exit; a box asleep inside stays inside until moved out; a character walks through, unblocked; the matrix hides a layer; sensors are flagged in the debug bodies; entity events, report flags for boxes and characters, no collision events from triggers, skipped on a rigidbody or a child.
5. **Game: `Attack`, hit window, damage, impulse.** `game.Attack` (`game/src/components/attack.hpp`) on the entity with the nox.Animator: hitbox entity (`EntityUUID`, usually the blade under a nox.JointAttachment), box size, damage, knockback, layer flags; Transient window state. `AttackLogic` (`game/src/attack_logic.*`, no input or game module): `HitStart` / `HitEnd` notifies open and close the window (one closing sweep after `HitEnd`, and a 2 s safety limit); every frame in between, `GameModule::UpdateAttacks` sweeps the hitbox from last frame's pose to this one — per frame, not per fixed step, because the pose only changes once per frame (animation); entities are found from `ShapeHit::userData`, which `PhysicsSync` now fills with the EntityID (`BodyDesc::user_data`, `CharacterDesc::userData`); the attacker and its parents are skipped, each entity is hit once per swing; a hit takes `damage` from `game.Health` (not below 0, not when invulnerable) and pushes a dynamic body away, flattened, plus `knockbackUp`. The open window is drawn as a red box with debug draw. `blocky_knight.gltf.meta`'s Attack clip gets `HitStart` (0.30 s) and `HitEnd` (0.60 s) around its `Hit`. `attack_logic.cpp` is compiled into engine.tests too. Tests (`tests/systems/test_attack.cpp`): window opening, closing and the safety limit; once per swing and again next swing; a 6 m one-frame swing through a 4 cm plank; never the attacker's parent; layer flags; damage, clamping, invulnerable; knockback direction and a static body that stays; the whole loop through two props.
6. **Wire it up:** an attack input action plays the clip; a test scene with a dummy (`Health`) and a dynamic crate; check it with `nox game`.

---

## Stats overlay in nox_game.exe

**Goal:** FPS, frame time (CPU / GPU), draw calls and entity count on screen in `nox_game.exe`, toggled with a key or `--stats`. Moved forward from the backlog for v0.1.0; the in-game debug console stays in the backlog.

**Design questions to settle:** screen-space text reusing the debug-text pipeline ([Debug text](engine_design.md#debug-text)); which numbers come from the Performance panel's timers; the toggle stored as a user setting.

**Done when:** `nox_game.exe --stats` shows stable, readable numbers in the demo scene, good enough for the article's screenshots.

---

## Demo scene

**Goal:** a small playable arena that shows everything in v0.1.0, packaged as `nox_game.exe`. It is the subject of the article and the first test of the engine as a whole.

**Contents:** the skinned, animated character with the third-person camera; an arena with PBR materials, the HDR sky and shadows; a few physics props and a training dummy; the attack from [Physics triggers and a first attack](#physics-triggers-and-a-first-attack). Only assets whose licence allows redistribution (listed in the third-party notices); the Khronos samples Lantern and AntiqueCamera are CC0 and fit as set dressing.

**Rules:** bugs found while building the demo are fixed in the engine before release, not worked around in the scene. Anything that would need a backlog feature is noted, not built.

**Done when:** someone else can download the package, run it, walk around and hit things at a stable frame rate without a crash.

---

## Release v0.1.0

**Goal:** a public, tagged release people can build, run and read about.

**Steps:**
- **README:** what Nox is, screenshots / a GIF of the demo, build steps (vcpkg + `CMakePresets.json`), a short architecture overview (from `engine_design.md`), a link to the Doxygen site.
- **Licence** for Nox, plus **third-party notices** (Jolt Physics, EnTT, Dear ImGui, ImGuizmo, miniaudio, stb, nlohmann-json, MikkTSpace, cgltf, Lucide, demo assets and any Khronos sample models used — several need attribution, e.g. DamagedHelmet is CC BY).
- **Known limitations:** Windows / D3D12 only, OBJ + glTF only, no transparency, double-sided materials or particles yet, and so on.
- **Version:** tag `v0.1.0` (matches `vcpkg.json`); a CI release job attaches the packaged demo to the GitHub Release.
- **CI step for `nox docs`** (moved from the backlog), so the published API docs stay at 0 warnings.
- **Article** for the dev blog, built around two or three design decisions rather than a feature list — e.g. every subsystem a DLL behind a pure interface, with `game.dll` adding components without engine changes; UUIDs on disk vs. handles at runtime; all-or-nothing loading; editor and runtime as separate executables.

**Done when:** the tag exists, the release page has the package and notes, a clean clone builds from the README alone, and the article is live.

---

## After v0.1.0

Scheduled once the release is out, alongside the remaining scope of Skeletal animation (a 1D blend space for idle / walk / run, root motion, clip scrubbing and a Content Browser preview in the editor, a Quaternius character in place of the generated one; [Skeletal animation](engine_design.md#skeletal-animation)) and Shadows (point lights, PCSS).

| | What |
|---|---|
| 1 | [Material editor (Unreal-style)](#material-editor-unreal-style) |
| 2 | Double-sided materials (with the material editor) |
| 3 | [Prefabs](#prefabs) |

**Double-sided materials:** a `doubleSided` flag on `.noxmat` (glTF `doubleSided` maps to it, removing the import warning); a cull-none variant of each mesh pipeline, chosen by `MeshPipelineFor`; back faces flip their normal in the pixel shader (`SV_IsFrontFace`). Needed for capes, cloth and foliage. Shadow and depth-prepass pipelines get the same variant.

---

## Material editor (Unreal-style)

**Goal:** the Materials panel becomes a material editor in the spirit of Unreal's Material Instance editor (without the node graph): a live preview viewport on one side, grouped parameter details on the other, a toolbar with Save / Revert / Browse.

**Features to design:**
- **Preview viewport** — its own render view, preview mesh selector (sphere, cube, plane, cylinder, or any mesh asset), orbit camera, preview light / environment toggle (an environment map asset can light it: [Environment maps and sky](engine_design.md#environment-maps-and-sky)), background options.
- **Details panel** — the parameter groups exist (Base Colour, Surface, Normal, Occlusion, Emission, Alpha); add texture slot **thumbnails** and a reset-to-default arrow per parameter that differs from default (Unreal's yellow arrow).
- **Material instances (consider):** a `.noxmat` can name a *parent* material and override only some parameters — Unreal's Material / Material Instance split. Changing the parent updates every child. Decide whether this belongs here or later. An embedded glTF material ([Models (glTF)](engine_design.md#models-gltf)) would be a natural parent.
- **Rendered thumbnails** for materials (and meshes, textures) in the Content Browser — the preview renderer from this item, rendered into a small atlas and cached in `.nox/thumbnails/`. A tile shows its thumbnail when one exists and the `EditorIcons` glyph otherwise.
- Several material editor windows open at once (one per material, as in Unreal), each with its own dirty `*`.
- All edits through `EditorCommands`; the material dirty-tracking and save rules stay as they are.

**Done when:** opening a material shows a lit, rotatable preview that updates live while dragging any parameter, and Content Browser tiles show rendered thumbnails.

---

## Prefabs

**Goal:** reusable entity templates (`.noxprefab` assets) — essential for a hack-and-slash with many enemy types and pickups. Placed instances keep a link to the prefab; edits to the prefab propagate; per-instance overrides are kept.

**Design questions to settle:**
- **Entity UUIDs** already exist ([Entities](engine_design.md#entities)); prefab entities use them to match instance overrides to the prefab.
- Override storage: per-field diffs by reflected field name.
- Nested prefabs: later, but don't design them out.
- Spawning from `game.dll` at runtime (`scene->Instantiate(prefabId, transform)`) — enemies, projectiles. Must work in `nox_game.exe`.
- Content Browser: drag an entity from the Scene Tree into the browser to create a prefab.

**Done when:** an enemy prefab placed five times updates all five when its health changes in the prefab, except the one with an override, and `game.dll` spawns instances at runtime.

---

## Backlog

Not scheduled yet; ideas that would help the engine and the hack-and-slash game. Move one into *Next up* when it becomes the bottleneck.

| Item | Why it helps | When it fits |
|---|---|---|
| Audio components (`nox.AudioSource`, listener on the camera) | `IAudio` exists but nothing in the scene uses it | Any time |
| Particles / VFX (CPU first) | Hit sparks, slashes, dust — core hack-and-slash feel | Any time |
| Blended (transparent) materials | Glass, water, VFX; needs sorting and its own pass after the opaque scene | With Particles |
| BC7 / BC5 texture compression in the cooker | Smaller packages and less VRAM; BC5 suits normal maps | Before levels get large |
| Cooked binary scenes for `nox_game.exe` | Faster loads, no JSON parser in shipping builds | Any time |
| Package only referenced assets | Smaller packaged builds; reference walk by reflection over `AssetID` fields | Any time |
| Editor *Launch Standalone* button | Run the packaged game from the editor | Any time |
| Autosave + crash recovery of unsaved scenes | The crash handler exists; pair it with an autosave file | Any time |
| Asset reference counting and unloading | Memory stays bounded when switching scenes | Before levels get large |
| In-game debug console | Tweak values in `nox_game.exe` (the stats overlay is part of v0.1.0) | Any time; reuses the debug-text pipeline ([Debug text](engine_design.md#debug-text)) |
| Animation state machine / graph | Combat combos, hit reactions, locomotion states | After Skeletal animation |
| Navigation mesh + AI (Recast/Detour) | Enemies that chase the player | Any time |
| Remap entity references inside a duplicated subtree | A duplicated camera still follows the original target | With Prefabs |
| Render interpolation for fixed-step bodies and characters | Smooth motion at frame rates above the physics rate | If 60 Hz steps look stuttery |
| Viewport box select, multi-entity Inspector editing, pivot toggle (centre / primary) | Rounds off [Selection](engine_design.md#selection) | Any time |
| Extract embedded textures from a model | Edit a `.glb`'s textures in an image editor | When someone needs it |
| More than 4 joint influences (`JOINTS_1` / `WEIGHTS_1`) | Keep the 4 largest of 8 instead of only the first set | If an imported character needs it |
| Compute pre-skinning | Skin once per frame instead of in every pass (shadows × cascades, prepass, shading) | If many skinned characters show in the GPU timings |
| `.exr` environment sources, local reflection probes, procedural sky / time of day, fog | More lighting options beyond one static HDRI | After v0.1.0 |
| Hemisphere ambient through the BRDF LUT too | Rough metals in scenes without an environment map keep their energy (today only the IBL path uses the LUT and multi-scatter) | Any time; changes how map-less scenes look |