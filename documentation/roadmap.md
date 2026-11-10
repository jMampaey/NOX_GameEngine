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
a character that animates, a sky, and one attack that hits. glTF import, the depth prepass and shadows are done
([Models (glTF)](engine_design.md#models-gltf), [Depth prepass](engine_design.md#depth-prepass),
[Shadows](engine_design.md#shadows)).

| | What | Needs first |
|---|---|---|
| 1 | [Skeletal animation](#skeletal-animation) (release scope only) — **in progress: step 1 of 7 done** | — |
| 2 | [HDR environment maps and sky](#hdr-environment-maps-and-sky) | — |
| 3 | [Physics triggers and a first attack](#physics-triggers-and-a-first-attack) | Skeletal animation (notifies, sockets) |
| 4 | [Stats overlay in nox_game.exe](#stats-overlay-in-nox_gameexe) | — |
| 5 | [Demo scene](#demo-scene) | 1–4 |
| 6 | [Release v0.1.0](#release-v010) | Demo scene |

**Why this order:**
- **Skeletal animation next:** it turns the demo from a tech test into a game. Only its release scope is needed for v0.1.0 (see the item).
- **HDR sky** finishes the look of every screenshot; rough metals stop looking too dark.
- **Triggers + attack** prove "built for hack & slash"; the **stats overlay** gives the article real numbers.
- **Demo scene** last among features: building it surfaces the bugs that actually matter, and those are fixed before the release.

**Cut line if v0.1.0 needs to ship sooner:** drop 2 (HDR sky) and 4 (stats overlay). Animation and the demo are never cut.

The rendering line (HDR sky) and the animation line (Skeletal animation → Triggers) don't depend on each other.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer would also replace the billboards' screen-rect test ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)) and let clicks go through an alpha-masked material's holes.
- [ ] Per-object selection outlines: with several entities selected, outline each one where it overlaps another selected entity (an ID per object in the outline mask instead of one shared bit). Today the selection is outlined as one shape ([Selection outline](engine_design.md#selection-outline)).
- [ ] Alpha-masked detail that thins out with distance (chain-link fences, foliage): alpha-to-coverage, or mips that preserve alpha coverage in the cooker.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Skeletal animation

**Goal:** animated characters: skinned meshes, animation clips, playback and blending, driven by gameplay.

**Release scope (v0.1.0):** skinned glTF meshes, clip playback, crossfades between clips, animation notifies delivered to `game.dll`, joint sockets (weapon in hand), skinned meshes in the shadow pass. The 1D blend space, root motion and the editor scrub / preview come after the release.

### Decisions (agreed 2026-11-09)

| # | Topic | Decision |
|---|---|---|
| 1 | Assets | Two new model sub-asset types: **Skeleton** (`skeleton:<skin>`, cooked `.noxskel`) and **AnimationClip** (`anim:<name>`, cooked `.noxanim`). A skinned mesh's `.noxmesh` names its skeleton. Separate source files per clip rejected. |
| 2 | Skin data | `.noxmesh` v6: an optional **second vertex stream**, 4 joint indices (uint8) + 4 weights (unorm8), 8 bytes per vertex; the 52-byte `Vertex` and static meshes unchanged. 4 influences, 256 joints per skeleton. |
| 3 | Clips | Resampled at import to **~30 Hz**: every joint's T / R / S per frame (step and cubic curves baked). Sampling: two frames, lerp / nlerp (shortest path), no key search. *(Refined in step 1: frames are evenly spaced over the clip's exact length, so a clip that isn't a whole number of frames gets slightly closer frames instead of a short last one.)* |
| 4 | Poses | A host-owned, non-reflected `AnimationPoses` store (entity → final joint matrices). Components stay small plain data. |
| 5 | Components | `nox.Animator`: `clip` (AssetID), `speed`, `loop`, `crossfade` (s); writing a new `clip` starts a crossfade; time and previous clip are `Transient`. Name in `types.hpp` (`AnimatorComponent`) for `game.dll`. No `nox.SkinnedMesh`: skinning comes from the mesh. |
| 6 | Update order | `PlaySession::Tick`: physics steps → game `Update` → **animation update** → follow cameras → render. Edit mode shows the clip's time 0. |
| 7 | Notifies | Authored per clip in the model's `.meta` (`clips: { "<name>": { notifies: [{ time, name }] } }`), edited in *Import Settings…*. Delivered as `EVENT_ANIMATION_NOTIFY` (entity, name hash, clip) during the animation update; never skipped or doubled across loops or a large `dt`. |
| 8 | Sockets | `nox.JointAttachment` on a **child** of the skinned entity: `joint` (name) + offset; after the animation update it sets the child's local transform from the joint's model-space pose. |
| 9 | GPU skinning | A `NOX_SKINNED` variant of `VSMain` reading per-draw joint matrices from a root SRV (`t7`, in the upload ring), in every mesh pass: shading, depth prepass, shadow pass, outline. Compute pre-skinning is the upgrade path. |
| 10 | Renderer API | `DrawMesh` gains optional `const mat4* joints, uint32_t jointCount`; `RenderSystem` passes the pose from `AnimationPoses`. A separate `DrawSkinnedMesh` rejected. |
| 11 | Bounds | Each clip stores the union of its skinned vertex bounds over all frames (computed at import); culling and shadow casting use bind bounds ∪ the current clip's. |
| 12 | Editor | `nox.Animator` in the Inspector (reflection), **Show > Skeleton** overlay, notifies in *Import Settings…*. Scrub and Content Browser preview after the release. |
| 13 | Test assets | A **Quaternius** character (CC0, idle / run / attack) for the game; Khronos `RiggedSimple` and `CesiumMan` for import tests. Mixamo rejected (redistribution). |

### Steps

1. ✅ **Import and formats** (done 2026-11-10): glTF skins and animations → Skeleton and Clip sub-assets, `.noxmesh` v6 skin stream, `.noxskel` / `.noxanim`, registries, model `.meta` additions.
2. **Animation runtime (CPU):** sampling, crossfade, local → model → skinning matrices, notifies across loops, clip bounds. Split as **2a** sampling and pose matrices, **2b** playback (crossfade, notifies, `AnimationPoses`).
3. **Components and Play:** `nox.Animator`, `nox.JointAttachment`, `AnimationPoses`, the update order, `EVENT_ANIMATION_NOTIFY`, hot reload keeping animation state.
4. **Renderer:** second vertex stream, `t7` joint buffer, `NOX_SKINNED` pipelines for every mesh pass, `DrawMesh` joints, skinned bounds.
5. **Editor:** skeleton overlay, notifies in *Import Settings…*, Animator in the Inspector.
6. **Game:** the Quaternius character: idle / run crossfade from its speed, an attack with a `Hit` notify, a sword in a hand socket.
7. **Validation and docs:** an animation validation scene in the editor and a packaged `nox_game.exe`; merge the decisions into `engine_design.md`.

### Step 1 notes (for `engine_design.md`)

What step 1 built, beyond the decisions above:

- **Parser:** `ImportedScene` gains `skins` and `animations`. Joints are reordered parents-first (and skinned meshes' joint indices remapped to match); weights are normalised; a vertex with no weight, or a primitive without `JOINTS_0`, is bound to the root joint. Only the first 4 influences (`JOINTS_0` / `WEIGHTS_0`) are read. A skinned mesh's node transform is ignored, as glTF specifies.
- **Above the skeleton:** the transform of the non-joint nodes above the root joints (Blender's "Armature", often scaled 0.01) and the model's import scale are baked into the root joints' rest pose and into every clip frame's root poses; inverse bind matrices are rescaled to match. The runtime never sees either; the rest pose skins to the identity at any scale.
- **Formats:** `.noxskel` (32-byte header + 176-byte `NoxJoint` per joint, parents first) and `.noxanim` (88-byte header with skeleton UUID and clip bounds, then `NoxAnimNotify[]`, then frame-major `NoxJointPose[]`). Notify names are hashed with `NoxNotifyHash` (FNV-1a, `constexpr`).
- **`.noxmesh` v6:** 56-byte header (`flags` where `reserved` was, plus `skeleton`); a skinned mesh ends with one `NoxSkinVertex` per vertex, weights summing to exactly 255. `MeshLoader` still reads v5; every mesh is re-cooked once by the scanner.
- **Skin through MikkTSpace:** `MeshTangents::Generate` can report each output vertex's input vertex (and then never welds across inputs), so weights survive the tangent split.
- **Asset types:** `AssetType::Skeleton` (`"skeleton"`) and `AssetType::AnimationClip` (`"animation"`), sub-assets only (never a `.meta` of their own). A clip is imported only if it animates an imported skeleton's joints; a skin with more than 256 joints is skipped and its meshes cook static. `kModelImportVersion` 2 re-imports every model once, keeping UUIDs.
- **Runtime:** `MeshRegistry::GetSkeleton`, and `SkeletonRegistry` / `AnimationClipRegistry` (CPU data on top of `ResourceRegistry`: request, retry, hot reload).
- **Not yet:** the skin stream isn't uploaded until step 4 (skinned meshes draw in bind pose until then); notifies aren't read from the `.meta` yet (clips are written without any) until step 5's *Import Settings…*.

### Tests

- Import: skeleton hierarchy and inverse bind matrices, skin stream (weights normalised, indices in range), clip resampling (step / linear / cubic), sub-asset keys and UUIDs stable on re-import, `.noxmesh` v5 still loads. ✅
- Runtime: sampling at frame boundaries and between, nlerp shortest path, crossfade weights, loop wrap, notifies exactly once per pass (loop, large `dt`, speed 0, negative speed refused), skinning matrices = identity in bind pose, clip bounds contain every frame.
- Play: update order, events delivered, sockets follow joints, hot reload keeps time and clip.
- Renderer: `DrawMesh` with joints records them (`RecordingRenderer`), joint count limits, skinned items in the shadow queue.

**Done when (v0.1.0):** the [character](engine_design.md#character-controller-noxcharactercontroller) is a skinned glTF model that crossfades between idle and run, plays an attack clip whose hit frame fires an event in `game.dll`, a sword entity follows the hand joint, and the character casts its animated shadow.

**Done when (full):** additionally blends idle/walk/run with speed via a blend space, and clips can be scrubbed and previewed in the editor.

---

## HDR environment maps and sky

**Goal:** real image-based lighting and a visible sky from one HDR image, replacing the hemisphere ambient where a scene has one.

**Design questions to settle:** an Environment asset (`.hdr` source via stb_image, cooked to a cubemap: prefiltered specular mips + irradiance as SH9 or a small cube); a BRDF LUT (generated once, or keep `EnvBrdfApprox`); `nox.Environment` gains an environment-map field (none = the hemisphere, as now); the skybox pass drawn behind the scene; cook-time cost and cache. `AmbientLighting` (`lighting_common.hlsl`) is the one function that changes: the hemisphere lookups become cubemap samples.

**Done when:** a metal sphere in `pbr_validation.noxscene` reflects the sky image at every roughness, rough metals are no longer darker than the glTF sample viewer's, the sky shows behind the scene in both views and `nox_game.exe`, and scenes without an environment map look as they did.

---

## Physics triggers and a first attack

**Goal:** one sword swing that knocks a prop away and damages a dummy — the smallest proof that Nox is built for hack & slash. Moved forward from the backlog for v0.1.0.

**Design questions to settle:**
- **Triggers:** sensor bodies in Jolt (a `nox.Trigger` component or a sensor flag on the collider); enter / exit events delivered to `game.dll` on the main thread (the contact listener queues them, drained after the physics step — one writer per resource).
- **Collision events** for solid bodies (contact added / removed), through the same queue.
- **Layer matrix:** editable in project settings (layers and queries already exist).
- **Hitbox from animation:** a hitbox entity on the weapon socket, enabled between the attack clip's notify frames; hits deduplicated per swing.
- **Damage:** a minimal `Health` component in the game (not the engine), and an impulse on dynamic props.

**Done when:** pressing attack plays the clip, the hitbox is active only during the hit window, a dummy loses health once per swing, a crate gets knocked away, and all of it works in `nox_game.exe`.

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

Scheduled once the release is out, alongside the remaining scope of Skeletal animation (blend space, root motion, editor scrub / preview) and Shadows (point lights, PCSS).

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
- **Preview viewport** — its own render view, preview mesh selector (sphere, cube, plane, cylinder, or any mesh asset), orbit camera, preview light / environment toggle, background options.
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