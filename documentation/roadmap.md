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
a character that animates, shadows, a sky, and one attack that hits. glTF import is done
([Models (glTF)](engine_design.md#models-gltf)).

| | What | Needs first |
|---|---|---|
| 1 | [Depth prepass](#depth-prepass) | — |
| 2 | [Shadows](#shadows) | Depth prepass |
| 3 | [Skeletal animation](#skeletal-animation) (release scope only) | — |
| 4 | [HDR environment maps and sky](#hdr-environment-maps-and-sky) | — |
| 5 | [Physics triggers and a first attack](#physics-triggers-and-a-first-attack) | Skeletal animation (notifies, sockets) |
| 6 | [Stats overlay in nox_game.exe](#stats-overlay-in-nox_gameexe) | — |
| 7 | [Demo scene](#demo-scene) | 1–6 |
| 8 | [Release v0.1.0](#release-v010) | Demo scene |

**Why this order:**
- **Depth prepass → Shadows next:** shadows are the biggest visual gain per hour (objects stop floating, depth reads clearly in combat) and reuse the depth-only pipeline. This line can run in parallel with the animation line.
- **Skeletal animation** turns the demo from a tech test into a game. Only its release scope is needed for v0.1.0 (see the item).
- **HDR sky** finishes the look of every screenshot; rough metals stop looking too dark.
- **Triggers + attack** prove "built for hack & slash"; the **stats overlay** gives the article real numbers.
- **Demo scene** last among features: building it surfaces the bugs that actually matter, and those are fixed before the release.

**Cut line if v0.1.0 needs to ship sooner:** drop 4 (HDR sky) and 6 (stats overlay). Shadows, animation and the demo are never cut.

The rendering line (Depth prepass → Shadows → HDR sky) and the animation line (Skeletal animation → Triggers) don't depend on each other.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer would also replace the billboards' screen-rect test ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)) and let clicks go through an alpha-masked material's holes.
- [ ] Per-object selection outlines: with several entities selected, outline each one where it overlaps another selected entity (an ID per object in the outline mask instead of one shared bit). Today the selection is outlined as one shape ([Selection outline](engine_design.md#selection-outline)).
- [ ] Alpha-masked detail that thins out with distance (chain-link fences, foliage): alpha-to-coverage, or mips that preserve alpha coverage in the cooker.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Depth prepass

**Goal:** split the scene pass into a depth-only pass and a shading pass, so every visible pixel is shaded once and lighting gets its own GPU time.

**Why:** in forward shading the light loop runs for every pixel of every mesh, including ones later covered by something closer (overdraw), and lighting can't be timed apart from the rest of the scene pass. A depth prepass fixes both, and it's the usual first step for shadows (same depth-only pipeline), SSAO and clustered forward.

**Decisions (agreed):**
- **P1 — A draw queue per view.** `DrawMesh` still culls and writes the draw's constants into the upload ring, then queues a small `MeshDrawItem` (mesh, index range, frame-constants / lights / draw-constants addresses, the material's texture handles and alpha mode) instead of recording. At the end of the scene phase (`TonemapCurrentView`: the first overlay or `EndView`) the queue is recorded: depth, then shading. No `IRenderer` change; `RenderSystem` is untouched. Each item keeps the frame constants it was submitted with, so a `SetCamera` / `SetViewMode` between draws still works. *Rejected:* `RenderSystem` drawing twice with a pass flag (an interface change every host would see); two command lists recorded side by side (more lists and barriers for nothing).
- **P2 — Pipelines.** Depth opaque: the same `VSMain` bytecode, no pixel shader, no colour target. Depth masked: `VSMain` + `PSDepthMask` (base colour alpha and the clip, the same maths as `PSMask` and the Masked pipeline). Shading: the existing pipelines with depth `EQUAL` and depth write off. With the prepass on, **masked materials shade with the opaque pixel shader** (no `clip`): their cut-out pixels already fail `EQUAL`, so the shading pass keeps early-Z. `MeshPipelineFor` becomes `DepthPipelineFor(alphaMode)` and `ShadingPipelineFor(alphaMode, prepass)` in `gpu_constants.hpp`, both tested.
- **P3 — `EQUAL`**, not `LESS_EQUAL`: exact, and a vertex-shader mismatch shows at once as missing pixels instead of hiding.
- **P4 — Switch:** a project setting (`settings.Project.Rendering`, `depthPrepass`, default on) applied at startup in both hosts through `IRenderer::SetDepthPrepass(bool)`; a Performance panel checkbox next to culling overrides it for the session (not saved), for A/B comparisons; `nox_game.exe --depth-prepass on|off`. *Rejected:* a user setting (the packaged game would behave differently per machine).
- **P5 — Timing:** `RenderPass::Scene` becomes **Shading**, and **Depth prepass** is added at the end of the enum (existing values unchanged). With the prepass off, Depth prepass shows 0 and Shading is the old Scene time.
- **P6 — No sorting yet.** Measure first; a front-to-back sort of the prepass by bounds centre is a one-function follow-up if prepass overdraw shows.
- Outline, billboards, debug lines and text are unchanged: they already depth-test against the same buffer.

**Steps:**
1. ~~**Draw queue + replay, prepass off** (`mesh_draw_queue.hpp`): image and timings exactly as before.~~ Done.
2. ~~**Depth PSOs, `EQUAL` shading**, `DepthPipelineFor` / `ShadingPipelineFor` and their tests.~~ Done: `VSMain`'s position maths is `precise`; the prepass falls back to the single pass if any of its PSOs fails to build.
3. **Switch and timing:** `IRenderer::SetDepthPrepass`, `settings.Project.Rendering` (`ProjectSettings::ApplyRendering`; the editor's `RenderingSettingsSync` re-applies it only when it changes, so the Performance panel's override stays), `--depth-prepass on|off`, `RenderPass::Shading` (was Scene, same value) and `DepthPrepass` (7), shown in frame order (`kRenderPassFrameOrder`). *Delivered, being tested.*
4. **Validation:** screenshots on vs off (`pbr_validation`, a dense character scene, the fence) in every view mode; packaged game; before / after numbers from the Performance panel written down.

**Tests:** pipeline selection for every alpha mode with the prepass on and off; the queue keeps submit order and per-draw frame constants, refuses unusable items, and culled draws never reach it; a full upload ring still drops draws cleanly; the setting round-trips; the CLI flag parses.

**Done when:** the Performance panel shows Depth prepass and Shading separately, the image is identical with the prepass on and off, and `nox_game.exe` renders the same.

---

## Shadows

**Goal:** shadows from the directional light (and later point lights), which matter a lot for reading depth in third-person combat.

**Release scope (v0.1.0):** the directional light only — a single shadow map fitted to the camera frustum, or CSM if that one isn't stable enough — with PCF, bias / normal offset, and skinned and alpha-masked casters. Point-light shadows come after the release.

**Design questions to settle:** single shadow map fitted to the camera frustum first, then cascaded shadow maps (CSM) with stable cascades (no shimmering); PCF filtering; depth bias / normal offset; point-light shadows (cube maps) only for a few lights; shadow settings in project settings; skinned meshes cast shadows (skinning reused in the shadow pass); alpha-masked materials cast cut-out shadows (the masked depth-only PSO).

**Done when:** the character casts a stable, soft-edged shadow from the sun at all camera distances, without acne or peter-panning.

---

## Skeletal animation

**Goal:** animated characters: skinned meshes, animation clips, playback and blending, driven by gameplay.

**Release scope (v0.1.0):** skinned glTF meshes, clip playback, crossfades between clips, animation notifies delivered to `game.dll`, joint sockets (weapon in hand), skinned meshes in the shadow pass. The 1D blend space, root motion and the editor scrub / preview come after the release.

**Design questions to settle:**
- **Asset types:** `Skeleton` (joint hierarchy, inverse bind poses), skinned `Mesh` (joint indices + weights per vertex, format bump), `AnimationClip` (per-joint T/R/S keys, sampled or keyframed). Cooked binary formats like `.noxmesh`.
- **Runtime:** sampling (lerp positions/scales, slerp/nlerp rotations), local → model-space pose, skinning matrices; **GPU skinning** in the vertex shader from a per-draw joint-matrix structured buffer (a compute pre-skin pass is the alternative when several passes reuse the result — shadows, outline).
- **Components:** `nox.SkinnedMesh` (mesh, skeleton), `nox.Animator` (current clip, time, speed, loop). Animation update runs before rendering; skinned bounds for picking/culling.
- **Blending:** crossfades between clips first; then a 1D blend space for locomotion (idle → walk → run by speed from the character controller). A full state machine and animation graph come later.
- **Hack-and-slash needs:** animation events / notifies at frame times (hit windows, footsteps, VFX) delivered to game code; root motion for attacks (decide: extract on import, apply through the character controller). Attaching an entity to a joint (weapon in hand) — socket transforms.
- **Editor:** play / scrub a clip on the selected entity in Edit mode, show the skeleton with debug draw, an animation preview in the Content Browser (reuses the material editor's preview viewport).
- Hot reload of game code mustn't reset animation state (animation state lives in components, so the hot-reload component snapshot already covers it).

**Done when (v0.1.0):** the [character](engine_design.md#character-controller-noxcharactercontroller) is a skinned glTF model that crossfades between idle and run, plays an attack clip whose hit frame fires an event in `game.dll`, and a sword entity follows the hand joint.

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

Scheduled once the release is out, alongside the remaining scope of Skeletal animation (blend space, root motion, editor scrub / preview) and Shadows (point lights).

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