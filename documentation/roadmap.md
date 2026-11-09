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
a character that animates, shadows, a sky, and one attack that hits. glTF import and the depth prepass are done
([Models (glTF)](engine_design.md#models-gltf), [Depth prepass](engine_design.md#depth-prepass)).

| | What | Needs first |
|---|---|---|
| 1 | [Shadows](#shadows) — **in progress** | — |
| 2 | [Skeletal animation](#skeletal-animation) (release scope only) | — |
| 3 | [HDR environment maps and sky](#hdr-environment-maps-and-sky) | — |
| 4 | [Physics triggers and a first attack](#physics-triggers-and-a-first-attack) | Skeletal animation (notifies, sockets) |
| 5 | [Stats overlay in nox_game.exe](#stats-overlay-in-nox_gameexe) | — |
| 6 | [Demo scene](#demo-scene) | 1–5 |
| 7 | [Release v0.1.0](#release-v010) | Demo scene |

**Why this order:**
- **Shadows next:** the biggest visual gain per hour (objects stop floating, depth reads clearly in combat); they reuse the depth prepass's depth-only pipelines. This line can run in parallel with the animation line.
- **Skeletal animation** turns the demo from a tech test into a game. Only its release scope is needed for v0.1.0 (see the item).
- **HDR sky** finishes the look of every screenshot; rough metals stop looking too dark.
- **Triggers + attack** prove "built for hack & slash"; the **stats overlay** gives the article real numbers.
- **Demo scene** last among features: building it surfaces the bugs that actually matter, and those are fixed before the release.

**Cut line if v0.1.0 needs to ship sooner:** drop 3 (HDR sky) and 5 (stats overlay). Shadows, animation and the demo are never cut.

The rendering line (Shadows → HDR sky) and the animation line (Skeletal animation → Triggers) don't depend on each other.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer would also replace the billboards' screen-rect test ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)) and let clicks go through an alpha-masked material's holes.
- [ ] Per-object selection outlines: with several entities selected, outline each one where it overlaps another selected entity (an ID per object in the outline mask instead of one shared bit). Today the selection is outlined as one shape ([Selection outline](engine_design.md#selection-outline)).
- [ ] Alpha-masked detail that thins out with distance (chain-link fences, foliage): alpha-to-coverage, or mips that preserve alpha coverage in the cooker.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Shadows

**Goal:** shadows from the directional light, which matter a lot for reading depth in third-person combat.

**Release scope (v0.1.0):** the directional light only, as cascaded shadow maps with PCF, bias and normal offset, and alpha-masked casters. **Skinned casters** are part of [Skeletal animation](#skeletal-animation) (there are no skinned meshes yet). Point-light shadows (cube maps, a few lights) and contact-hardening soft shadows (PCSS) come after the release.

### Decisions (agreed 2026-11-09)

| # | Decision | Choice | Why / rejected |
|---|---|---|---|
| 1 | Technique | **Cascaded shadow maps** from the start: 1–4 cascades, default 3. One cascade is the single fitted map. | A single fitted map is low-res near the character and swims as the camera turns; a third-person camera sees a near character and a far arena at once. |
| 2 | Stability | Each cascade covers a **bounding sphere** of its slice of the view (the radius depends only on the frustum's shape, never on where the camera looks; rounded up to 1/16 m), and its centre is **snapped to whole shadow-map texels** in light space. | Tight per-frame fitting rejected: sharper, but it shimmers. |
| 3 | Splits | Practical split scheme (blend of logarithmic and even, λ = 0.7) up to a max shadow distance (default 60 m, never past the camera's far plane). A 10% blend band at each cascade's far end; the last cascade fades shadows out instead of ending in a line. | Without the band the resolution change shows as a seam. |
| 4 | Storage | **One `Texture2DArray` (D32), one slice per cascade, 2048² by default, shared by every view.** Each view renders it at the start of its scene phase, then samples it. | One array per view rejected: ~48 MB × 4 views. Views execute in order on one queue, so reuse is safe with barriers. |
| 5 | Filtering | Hardware PCF: comparison sampler, 3×3 taps (bilinear, so effectively 4×4). A quality setting picks 1 tap, 3×3 or 5×5. | PCSS after the release. |
| 6 | Bias | Slope-scaled depth bias in the shadow PSOs' rasterizer state, plus a **normal offset** on the receiver scaled by the cascade's texel size. Both values are on the light. | Fights acne without peter-panning; constant in texels across cascades. |
| 7 | Casters outside the view | `DrawMesh` no longer drops a mesh just because it is outside the camera: it tests the view frustum **and** each cascade's caster volume (the cascade's box stretched 500 m towards the light). Visible → queued as now; shadow-only → queued with a flag, drawn only by the shadow pass; neither → skipped. Casters in front of a cascade's near plane are clamped onto it (depth clip off). | A tree behind the camera must still shade the ground in front of it. The culling stats keep their meaning (camera visibility). |
| 8 | Shadow-pass constants | Per cascade, a `FrameConstants` copy with the light's view-proj in the upload ring; the depth PSOs reuse `VSMain` and `PSDepthMask` unchanged. | Alpha-masked casters get cut-out shadows with no new caster shaders. |
| 9 | Receiving | A `ShadowConstants` cbuffer (`b2`, changed in step 4 from "`FrameConstants` gains...") with the cascade matrices, splits and filter settings; the mesh root signature gains it, a table for the shadow array (`t6`) and a comparison sampler (`s1`). Shadows darken the **directional light only**, never ambient or point lights. | `gpu_constants` tests pin the new layout. |
| 10 | Settings | **Project** (`settings.Project.Rendering`): shadows on / off, cascade count, resolution, max distance, split λ, filter quality. **`nox.DirectionalLight`**: `castShadows`, `depthBias`, `normalBias`. **`nox.Mesh`**: `castShadows` (default on). Older scenes load with the defaults. | Unity's split: quality is project-wide, bias belongs to the light, casting to the object. |
| 11 | Interface | `IRenderer::SetShadowSettings(const ShadowSettings&)`, applied by both hosts like the depth prepass setting (the editor re-applies only on change). `RecordingRenderer` records it. | Same pattern as `SetDepthPrepass`. |
| 12 | Debugging | View mode **Shadow Cascades** (value 7: tint per cascade, shadow factor shown); pass **Shadows** in the GPU timings; `nox_game.exe --shadows on\|off`; an editor toggle that draws the cascade bounds with debug lines. | Shadow bugs are hard to see without them. |

**Code:** `cascade_math.hpp/.cpp` in `engine/renderer/src/` (CPU only, tested), `d3d12/d3d12_renderer_shadows.cpp` (the pass), following the [renderer code layout](engine_design.md#renderer-code-layout).

### Steps

1. **Cascade maths** (CPU, tested) — *done 2026-11-09*: `ComputeCascadeSplits`, `LightViewMatrix`, `BuildShadowCascades` (sphere fit, texel snapping, caster volumes), `CascadeCasterMask`, `SelectCascade`, `CascadeBlendWeight`, `ShadowFadeOut`.
2. **Data** — *done 2026-11-09*: the project settings struct, the light and mesh fields (serializer and Inspector come from reflection), `ShadowSettings` + `SetShadowSettings` on both hosts.
3. **Renderer pass** — *done 2026-11-09*: the shadow array (`R32_TYPELESS`, one DSV per slice, SRV at `SHADOW_MAP_SLOT`, a null SRV without one; recreated at `BeginFrame` when resolution or cascade count change, freed when shadows are off) and its PSOs (depth clip off, slope-scaled bias 2.0; Opaque culls back faces, Masked uses `PSDepthMask` and culls none, for single-sided alpha cards), caster queuing in `DrawMesh` (`MeshDrawItem::visible` / `shadowCascades`, `ClassifyDraw`), the shadow pass recorded before the depth prepass, barriers, `RenderPass::Shadows` (8, first in frame order). The cascades are rebuilt lazily after `SetCamera` / `SetLighting` / `SetShadowSettings`; the shadow pass uses the view's last camera.
4. **Receiving** — *done 2026-11-09*: a separate `cbuffer Shadow : register(b2)` (`shadow_constants.hpp`: cascade matrices, split far / blend-band start / texel size per cascade, PCF radius, the light's biases) instead of growing `FrameConstants` (decision 9 changed: bound once per view after its shadow pass, so receivers use exactly the matrices the map was rendered with, and the shadow pass copies nothing). Root slots 8 (b2) and 9 (t6 table), static comparison sampler s1 (bilinear, LESS_EQUAL, white border = lit). `ShadowFactor` in `mesh_shader.hlsl`: cascade choice, PCF (1, 3×3 or 5×5 bilinear taps), blend band, fade-out; depth and normal bias move the lookup position in world space, in the cascade's texels. Only the directional light is shadowed, in Lit and Lighting Only. CPU copies tested against `cascade_math`.
5. **Tools** — *done 2026-11-09*: view mode **Shadow Cascades** (7, `shadow-cascades`: red / green / blue / yellow per cascade, a quarter brightness in full shadow, grey without a cascade; exact colours); `IRenderer::GetShadowCascadeBounds(view, proj, lightDir)` (computed with the current settings, nothing kept; `shadow_debug.hpp`) drawn by the Scene view's **Show > Shadows > Cascades (Game Camera)** (not saved) in the same colours; the Shadows row in the Performance panel (step 3); `nox_game.exe --shadows on|off` (overrides only the switch, logs the shadow settings in use).
6. **Validation and docs:** `shadow_validation.noxscene` (thin poles and a fence for peter-panning and cut-outs, a long ground plane for acne and cascade seams, a slow camera pan for shimmer) in the editor and a packaged `nox_game.exe`; merge the decisions into `engine_design.md`. *Scene generator (`tools/shadow_validation/make_shadow_validation.py`), tuned defaults (slope bias 1.0 clamped at 1e-4, no culling in the shadow pass, receiver biases 1 / 1) and the Shadows section of `engine_design.md` done 2026-11-09; the validation run is left. When it passes, this item is removed from the roadmap.*

### Tests

- Cascade maths (step 1): splits increase and end at the max distance; every slice's corners lie inside its cascade; the radius doesn't change as the camera turns; centres sit on whole texels and a small move shifts them by whole texels; casters out of view but between it and the sun are kept; selection, blend weights and fade-out at the boundaries; unusable cameras and lights give no cascades.
- `DrawMesh` queuing: visible, shadow-only and skipped items get the right flags; culling stats unchanged; `castShadows` off never queues shadow-only.
- `FrameConstants` offsets; settings round trip; scenes without the new fields load with the defaults.
- Soak: toggling shadows and changing resolution leaks no handles.

**Done when:** the character casts a stable, soft-edged shadow from the sun at all camera distances, without acne or peter-panning, in the editor and in `nox_game.exe`.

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
- **Shadows:** skinned meshes cast shadows through the [Shadows](#shadows) pass (the skinned vertex shader in the shadow and depth-prepass PSOs, or the pre-skin pass).
- **Editor:** play / scrub a clip on the selected entity in Edit mode, show the skeleton with debug draw, an animation preview in the Content Browser (reuses the material editor's preview viewport).
- Hot reload of game code mustn't reset animation state (animation state lives in components, so the hot-reload component snapshot already covers it).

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