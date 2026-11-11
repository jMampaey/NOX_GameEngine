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
a sky and one attack that hits. glTF import, the depth prepass, shadows and skeletal animation are done
([Models (glTF)](engine_design.md#models-gltf), [Depth prepass](engine_design.md#depth-prepass),
[Shadows](engine_design.md#shadows), [Skeletal animation](engine_design.md#skeletal-animation)).

| | What | Needs first |
|---|---|---|
| 1 | [HDR environment maps and sky](#hdr-environment-maps-and-sky) | — |
| 2 | [Physics triggers and a first attack](#physics-triggers-and-a-first-attack) | Skeletal animation (done: notifies, sockets) |
| 3 | [Stats overlay in nox_game.exe](#stats-overlay-in-nox_gameexe) | — |
| 4 | [Demo scene](#demo-scene) | 1–3 |
| 5 | [Release v0.1.0](#release-v010) | Demo scene |

**Why this order:**
- **HDR sky** finishes the look of every screenshot; rough metals stop looking too dark.
- **Triggers + attack** prove "built for hack & slash"; the **stats overlay** gives the article real numbers.
- **Demo scene** last among features: building it surfaces the bugs that actually matter, and those are fixed before the release.

**Cut line if v0.1.0 needs to ship sooner:** drop 1 (HDR sky) and 3 (stats overlay). The attack and the demo are never cut.

The rendering line (HDR sky) and the gameplay line (Triggers) don't depend on each other.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer would also replace the billboards' screen-rect test ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)) and let clicks go through an alpha-masked material's holes.
- [ ] Per-object selection outlines: with several entities selected, outline each one where it overlaps another selected entity (an ID per object in the outline mask instead of one shared bit). Today the selection is outlined as one shape ([Selection outline](engine_design.md#selection-outline)).
- [ ] Alpha-masked detail that thins out with distance (chain-link fences, foliage): alpha-to-coverage, or mips that preserve alpha coverage in the cooker.
- [ ] Skinned selection outline: `DrawOutline` takes no joints, so an animated mesh is outlined in its bind pose. Joints per outlined mesh (or the scene pass's queued items) fix it.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## HDR environment maps and sky

**Status:** full design, waiting for approval.

**Goal:** real image-based lighting (IBL) and a visible sky from one HDR image, replacing the hemisphere ambient where a scene has one. Scenes without one keep the hemisphere, unchanged.

**Background (what changes and what doesn't):** today `AmbientLighting(n, v, surface, ao, sky, ground)` looks up a two-colour hemisphere for both diffuse (at the normal) and specular (along the bent reflection), weighted by `EnvBrdfApprox`. IBL keeps the exact same structure — the split-sum approximation (Karis, UE4) — and swaps the three ingredients:

| Ingredient | Now (hemisphere) | With an environment map |
|---|---|---|
| Diffuse | `Hemisphere(n)` | Irradiance from SH9 at `n` |
| Specular radiance | `Hemisphere(SpecularDominantDir)` | Prefiltered cubemap at that direction, mip chosen by roughness |
| Specular BRDF | `EnvBrdfApprox(F0, roughness, NdotV)` | BRDF LUT (scale, bias) + multi-scatter compensation |

Occlusion, `SpecularOcclusion` and the `(1 - env)` diffuse weighting stay as they are.

### Decisions

**D1 — Source format.**
- **A (chosen): Radiance `.hdr` only**, equirectangular (2:1), loaded with `stbi_loadf` (stb_image is already a dependency). Poly Haven publishes every HDRI as CC0 `.hdr`, which also suits the release licence rules.
- B: also `.exr` — needs tinyexr; no need yet. Backlog if someone asks.

**D2 — Asset and cooked format.**
- New `AssetType::Environment` for `.hdr` sources, with a `.meta` like textures. Cooked to **`.noxenv`**: header (version, face size, mip count, rotation baked: none), the **prefiltered specular cubemap** (all mips, all 6 faces) and the **SH9 irradiance** (9 × RGB floats).
- **Pixel format: `R11G11B10_FLOAT`** (4 bytes/texel, range up to ~65 000, no sign). Half the memory of `RGBA16F`; precision (6-bit mantissa) is invisible in a blurry reflection and the sky is tonemapped anyway. `RGBA16F` rejected for size (a 512 cube with mips: ~17 MB vs ~8.4 MB). `R9G9B9E5` considered: same size, more precision, but awkward to write — keep it as a fallback if banding shows in the sky.
- Meta settings (per asset, never hard-coded): `faceSize` (256 / **512** / 1024), `sampleCount` per texel for prefiltering (default 256), `clampRadiance` (default 0 = off; caps the sun's value to tame fireflies on very bright HDRIs).
- Cache: like every cooked asset, keyed by source hash + meta + cooker version.

**D3 — Where prefiltering happens.**
- **A (chosen): in the cooker, on the CPU**, multithreaded over faces × mips. Offline, deterministic, unit-testable, and `nox_game.exe` just loads the result — no compute pipeline needed at runtime. Cook time for a 2k HDRI at face size 512: a few seconds, cached afterwards.
- B: compute shaders at load time — faster cooks, but GPU code that is harder to test and adds a load-time cost to the runtime. Revisit only if environments start changing at runtime (time of day).
- **Method:** equirect → cube (bilinear) for mip 0; mips 1..N-1 by GGX importance sampling with `roughness = mip / (N - 1)` and N = V = R (the usual split-sum assumption), using **filtered importance sampling** (each sample reads a lower mip of the source by its solid angle, Colbert & Křivánek) so bright spots don't turn into fireflies. Mip 0 is unfiltered and **doubles as the sky** — no separate sky texture.

**D4 — Diffuse irradiance.**
- **A (chosen): SH9 (L2 spherical harmonics)**, projected in the cooker, convolved with the cosine lobe (Ramamoorthi & Hanrahan). 27 floats in the per-frame constant buffer; evaluated analytically in the shader; the CPU copy goes into `lighting_math.hpp` and is tested like the rest. A light **Hanning window** on the bands, as a meta option (default on), against ringing from a strong sun.
- B: small irradiance cubemap (32²) — one more texture and descriptor for no visible gain.

**D5 — Specular BRDF term.**
- **A (chosen): a BRDF LUT** (128 × 128, `RG16_FLOAT`, axes NdotV × roughness), the same GGX + height-correlated Smith as the direct BRDF. Generated **once at renderer `Init` on the CPU** by a function in `lighting_math.hpp` (a few ms multithreaded; the same function backs the tests), uploaded as a texture.
- Plus **multi-scatter energy compensation** (Fdez-Agüera 2019): costs nothing extra beyond the LUT and is what actually fixes "rough metals are darker than in the glTF viewer".
- B: keep `EnvBrdfApprox` — rejected: its energy loss on rough metals is the known limit this item is meant to remove.
- **Scope:** the LUT is used only in the **IBL path**. The hemisphere path keeps `EnvBrdfApprox`, so scenes without an environment map are bit-identical to today (part of *Done when*). Switching the hemisphere to the LUT too is a one-line follow-up if we want it later.

**D6 — Component fields (`nox.Environment`).**
- New fields: `environmentMap` (`AssetID`, Environment type; none = hemisphere as now), `iblIntensity` (multiplier on IBL diffuse + specular, default 1), `skyIntensity` (multiplier on the visible sky only, default 1), `rotation` (degrees around world Y, to turn the sun where it suits the scene), `showSky` (default on).
- The hemisphere colours stay and are used when there is no map; the Inspector greys them out while a map is set (Meta condition, if the reflection supports it; otherwise a tooltip).
- Rotation is applied in the shader (rotate the lookup direction; SH rotated on the CPU once per change), not baked — so turning it is instant and needs no recook.
- `.noxscene` stays at the current version: new fields default when missing (the existing reflection rule).

**D7 — Sky pass.**
- A full-screen triangle drawn **after the opaque scene, before tonemapping**, so exposure and the ACES tonemap apply to the sky like everything else. Depth test `EQUAL` against the far plane (the depth the prepass clears to) with depth writes off: only pixels nothing covered get shaded, so the cost is proportional to visible sky. The view direction per pixel comes from the inverse view-projection; samples mip 0 of the cube.
- Drawn in both editor views (Scene and Game) and in `nox_game.exe`. Not drawn when there is no map or `showSky` is off — the clear colour shows as now.
- Grid, gizmos and debug drawing still draw on top (they come later in the frame).

**D8 — Renderer plumbing.**
- `SceneLighting` gains `environment` (`AssetID`), `iblIntensity`, `skyIntensity`, `environmentRotation`, `showSky`. `RenderSystem::CollectLighting` fills them from the winning `nox.Environment`.
- The renderer loads `.noxenv` through the existing resource path (like textures), keeps one GPU cubemap + SH per asset, and binds **one environment per frame**. Missing / not yet loaded: falls back to the hemisphere for that frame (a flag in the constant buffer), never a black scene.
- New descriptors: environment cube SRV and BRDF LUT SRV in the shader-visible heap; one trilinear clamp sampler (cube seams: D3D12 cubemaps filter across faces, so no seam fix-up needed).
- `RecordingRenderer` records the environment id and settings, so tests see what `RenderSystem` passed.

### Steps

1. **Asset + cooker.** `AssetType::Environment`, `.meta` settings, `.hdr` load, equirect → cube, prefiltered mips, SH9, `.noxenv` writer/reader. *Tests:* face orientation (a source with one bright pixel per known direction lands on the right face and texel); a uniform-white source gives white at every mip and an SH9 that evaluates to π·1 diffuse… i.e. irradiance equal to the constant for every normal; prefilter energy is conserved per mip within tolerance; `.noxenv` round-trips; cache hit on an unchanged source.
2. **BRDF LUT + IBL maths on the CPU.** `GenerateBrdfLut`, `EvalSH9`, multi-scatter term, `AmbientLightingIbl` in `lighting_math.hpp`. *Tests:* LUT matches known reference values at a few (NdotV, roughness) points; a white furnace test (white dielectric and white metal in a uniform white environment reflect ≈1 at every roughness with multi-scatter on); the hemisphere path is unchanged (existing tests stay green untouched).
3. **Renderer: IBL.** Load and bind the environment, BRDF LUT at `Init`, shader branch in `AmbientLighting`, rotation, `iblIntensity`. *Tests:* `RecordingRenderer` sees the environment from `CollectLighting`; the lowest-`EntityID` rule still holds. *Check:* `pbr_validation.noxscene` metal spheres reflect the image at every roughness; compare a screenshot with the glTF sample viewer using the same HDRI.
4. **Sky pass.** Both views and `nox_game.exe`, `skyIntensity`, `showSky`, exposure applied. *Check:* RenderDoc shows the pass touching only uncovered pixels; `nox_game.exe --frames 120` green in CI with an environment in the smoke-test scene.
5. **Editor and content.** Component fields + Meta (icons, tooltips, greying), drag-and-drop of an Environment asset onto the field from the Content Browser, an Environment type icon, import toasts for a bad `.hdr` (not 2:1, unreadable). Add one CC0 Poly Haven HDRI to `game/assets/` (listed in the third-party notices) for the validation scene and the demo.
6. **Docs.** Merge D1–D8 into `engine_design.md` (Materials → Ambient row, Lighting, Assets), remove this item from the roadmap, `nox docs` at 0 warnings.

**Done when:** a metal sphere in `pbr_validation.noxscene` reflects the sky image at every roughness, rough metals are no longer darker than the glTF sample viewer's, the sky shows behind the scene in both views and `nox_game.exe`, and scenes without an environment map look as they did.

**Out of scope (noted, not built):** runtime-changing environments / time of day, local reflection probes, `.exr`, fog, a procedural sky.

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
| Compute pre-skinning | Skin once per frame instead of in every pass (shadows × cascades, prepass, shading) | If many skinned characters show in the GPU timings |
| `.exr` environment sources, local reflection probes, procedural sky / time of day | More lighting options beyond one static HDRI | After v0.1.0 |