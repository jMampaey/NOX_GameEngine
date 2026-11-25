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
- **A comment that claims an edge case is handled needs a test that exercises it.** (The 2026-11-25 review found another bug sitting under such a comment.)
- **Every bug fix gets a regression test in the same change**, especially render-state fixes that are otherwise only checked by eye.
- **Every asset added under `game/assets` records its origin and licence in the same change** (generator script, author, or source URL + licence). Generated assets get their generator script committed with them.

---

## Next up: first release (v0.1.0)

The goal of v0.1.0 is one claim, backed by a playable demo and an article:
**a DLL-based engine with a real editor, built for a hack & slash.** The editor side
already supports it; what's missing is what the demo and the article's screenshots show:
one attack that hits. glTF import, the depth prepass, shadows, skeletal animation,
the HDR sky, and physics triggers with a first attack are done ([Models (glTF)](engine_design.md#models-gltf),
[Depth prepass](engine_design.md#depth-prepass), [Shadows](engine_design.md#shadows),
[Skeletal animation](engine_design.md#skeletal-animation),
[Environment maps and sky](engine_design.md#environment-maps-and-sky),
[Physics](engine_design.md#physics), [Melee attacks](engine_design.md#melee-attacks-gameattack),
[stats overlay](engine_design.md#nox_gameexe)).

| | What | Needs first |
|---|---|---|
| 1 | [Correctness fixes](#correctness-fixes-before-release) | — |
| 2 | [Demo scene](#demo-scene) | — (can run in parallel with 1) |
| 3 | [Release packaging and licensing](#release-packaging-and-licensing) | Demo scene's asset list settled |
| 4 | [Release v0.1.0](#release-v010) | 1, 2, 3 |

**Why this order:**
- The attack and the stats overlay (both done) prove "built for hack & slash" and give the article real numbers.
- **Correctness fixes first:** two of them silently drop work a designer authored (a deleted texture still in use, a notify that never fires). A public release is the moment people start authoring content, so these go before it, not after.
- **Demo scene** last among features: building it surfaces the bugs that actually matter, and those are fixed before the release.
- **Packaging and licensing** before the tag: today the packager ships every file in `game/assets`, including CC BY models that the demo never shows.

**Cut line:** the demo and items 1–3 of *Correctness fixes* are never cut. Items 4–7 of *Correctness fixes* may slip to just after v0.1.0 if they block the release date, and are then listed under *Known limitations*.

---

## Correctness fixes (before release)

From the 2026-11-25 code review. Each fix lands with the test named next to it.

1. [ ] **`CountEntityReferences` checks all five material texture slots** (`editor/src/assets/content_browser_model.cpp`): today only base colour is counted, so deleting a normal / ORM / occlusion / emissive texture that's in use passes the delete-safety check. Carried for two review cycles. *Test:* a material using a texture only in each non-base slot reports one reference.
2. [ ] **Looping clip: a notify at exactly `duration` never fires** (`engine/core/src/animation/animation_playback.cpp`, looping branch of `Advance`): `Fire(..., includeEnd = false)` excludes it and the next pass starts at 0, so it's never checked. Fix: treat a notify at `duration` as time 0 when the clip loops (remap at cook or in `BuildClipNotifies`), or fire it with `includeEnd` on the wrap. Fix the misleading comment either way. *Test:* extend `test_animation_playback.cpp` past the wrap — a notify at `duration` fires exactly once per loop, across several loops and with a large `dt` that spans several loops.
3. [ ] **`Attack` hit cap: 8 vs. `kMaxHits = 16`** (`game/src/game_module.cpp`): the local `hits[8]` buffer silently drops the 9th+ target in one sweep. Size it from `Attack::kMaxHits`. *Test:* a sweep through 12 dummies hits all 12.
4. [ ] **Selected entity's collider hidden in Play with the overlay on** (`SceneViewPanel::DrawColliders`): `if (playing && overlay) return;` also skips the selected entities, so a selected body whose motion type is filtered out of the overlay draws nothing — against Step 0's "selected always, also in Play". Fix: in that case still draw selected entities whose motion type the overlay filters out. *Test:* move the decision into `Colliders::Collect` (CPU, already tested) and cover Play + overlay + filtered selection there.
5. [ ] **Regression test for the shadow-gap fix (`442d937`)**: assert casters use cull mode none and the slope-scale bias clamp is `1e-4` in `test_shadow_pass.cpp` — this project has had a correct fix silently revert before (F9).
6. [ ] **`DrawDebugLines` render regression test** (carried four cycles): line-count clamping and depth / no-depth PSO selection on the real renderer, like the other overlay passes.
7. [ ] **One collision-layer resolution function**: `PhysicsModule::CreateBody` and `PhysicsSync::BodyLayer` duplicate "resolve `Auto`, validate, move a moving body off `World`". Extract one shared helper so they can't drift.

**Done when:** all seven boxes are ticked (or 4–7 explicitly moved to *Known limitations*), and CI is green.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer would also replace the billboards' screen-rect test ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)) and let clicks go through an alpha-masked material's holes.
- [ ] Per-object selection outlines: with several entities selected, outline each one where it overlaps another selected entity (an ID per object in the outline mask instead of one shared bit). Today the selection is outlined as one shape ([Selection outline](engine_design.md#selection-outline)).
- [ ] Alpha-masked detail that thins out with distance (chain-link fences, foliage): alpha-to-coverage, or mips that preserve alpha coverage in the cooker.
- [ ] Skinned selection outline: `DrawOutline` takes no joints, so an animated mesh is outlined in its bind pose. Joints per outlined mesh (or the scene pass's queued items) fix it.
- [ ] HDR sky, validation: compare `pbr_validation.noxscene` (metal spheres, every roughness) with the glTF sample viewer using the same HDRI; check in RenderDoc that the sky pass only touches uncovered pixels ([Environment maps and sky](engine_design.md#environment-maps-and-sky)).
- [ ] HDR sky, editor: grey out Sky / Ground Color while an environment map is set (needs an "enabled if" next to `VisibleIf`); a toast when an `.hdr` fails to cook (today: the Console and the Inspector's status line).
- [ ] Soak test for physics events + triggers + attacks together (one soak file per major system, as the other systems have).
- [ ] `RenderView::ResetTargets()`: `ResizeView` (`d3d12_renderer_views.cpp`) resets 9 members by hand while `DestroyView` uses `= {}`; one helper so a new target can't be forgotten.
- [ ] Decide `PoolAllocator`'s fate: no production callers — use it or delete it.
- [ ] `lighting_common.hlsl`'s `PointLightFalloff`: clamp distance to ≥ 0 like `lighting_math.hpp` (inert today, keeps CPU and GPU identical).
- [ ] `tools/pbr_validation/make_pbr_validation.py`: fix its hard-coded paths, broken when the assets moved to `objects/` / `textures/`.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Demo scene

**Goal:** a small playable arena that shows everything in v0.1.0, packaged as `nox_game.exe`. It is the subject of the article and the first test of the engine as a whole.

**Contents:** the skinned, animated character with the third-person camera; an arena with PBR materials, the HDR sky and shadows; a few physics props and a training dummy; the attack ([Melee attacks](engine_design.md#melee-attacks-gameattack); `character_test.noxscene` has a working dummy and crate to copy). Only assets whose licence allows redistribution (listed in the third-party notices); the Khronos samples Lantern (already in `demo_arena.noxscene`) and AntiqueCamera are CC0 and fit as set dressing, and the project's own sci-fi panel material can be used freely. **No CC BY or unverified assets in the demo** — see [Release packaging and licensing](#release-packaging-and-licensing).

**Content to add (makes the demo look like a release, not a test scene):**
- [ ] **A CC0 Poly Haven HDRI** in `game/assets/environments/` for the demo and the validation scene, in place of the generated test maps; also put an environment in the CI smoke-test scene, so `nox_game.exe --frames 120` covers IBL and the sky.
- [ ] **A notify on the last frame of a looping clip** (e.g. a footstep on the walk loop) once correctness fix 2 lands — the demo then exercises the fix.
- [ ] *Optional:* a Quaternius (CC0) character in place of the generated blocky knight, if time allows; otherwise the knight ships and the swap stays in *After v0.1.0*.

**Rules:** bugs found while building the demo are fixed in the engine before release, not worked around in the scene. Anything that would need a backlog feature is noted, not built.

### Step 0 — Colliders visible in Edit mode (found while building the arena)

Collider sizes come from the component, not the transform scale, so they need to be seen while placing them. In Edit mode there are no Jolt bodies, so the collider overlay (`GetDebugBodies`) shows nothing.

**Decisions (agreed):**
- **Selected entities' colliders: always**, like the selected lights' shapes (also with debug drawing off, and in Play). *(Play + overlay + filtered motion type is currently broken — correctness fix 4.)*
- **Every other collider: only while the physics overlay is on** (Debug > Show Debug Drawing + Physics), with its Dynamic / Static / Kinematic filters. In Play the overlay itself draws the real Jolt bodies then, so nothing is drawn twice.
- **The shapes come from the components** and follow `PhysicsSync::Begin`'s rules, so Edit mode shows what Play creates: root entities only (a parented collider gets no body and isn't drawn), a character controller wins over a rigidbody, either wins over a trigger; position and rotation from the transform, scale ignored. Characters are the overlay's kinematic capsule above the feet.
- **Drawn by the debug draw module:** `IDebugDraw::DrawBodies(bodies, count)` (non-pure, no-op default) draws `DebugBodyInfo`s right away with the overlay's shapes and colours (triggers yellow), ignoring the settings. `RenderPhysics` uses the same per-body code.
- `Colliders::BodyFor` / `Collect` (`editor/src/scene/collider_shapes.*`) are CPU code with no Jolt; the Scene view calls them after the light gizmos.

**Tests:** `test_collider_shapes.cpp` — box, sphere, capsule, trigger and character give the body the real `engine.physics.dll` reports after `PhysicsSync::Begin` (rotation included); scale is ignored; parented: nothing (and no body in Play); precedence; selected always, others only when asked and filtered by motion type, selection first. `test_debug_draw_bodies.cpp` — one line list per body in the overlay's colour, sensors yellow, drawn with debug drawing off and not queued.

### Step 0b — Collider offset (found while building the arena)

A floor mesh has its origin on its surface, so a box collider centred on the entity sticks out half above it. Rigidbodies and triggers get an offset.

**Decisions (agreed):**
- **`offset`** (vec3, metres, default 0) on `nox.RigidBody` and `nox.Trigger`, after the size fields: the collider's centre relative to the entity, in its local space, so it turns with the entity; scale doesn't apply, like the sizes. Older scenes load with 0 and behave as before. Not on the character controller: its capsule already stands on the feet.
- **Physics:** `BodyDesc::offset`; `CreateBody` wraps a non-zero offset's shape in Jolt's `RotatedTranslatedShape`, so the body's position stays the entity's (write-back unchanged) and a dynamic body's centre of mass follows the shape. `GetDebugBodies` reports the inner shape at its moved centre. `SweepShape` is unchanged.
- **Edit mode** draws it the same way (`Colliders::BodyFor`).

**Tests** (`test_collider_shapes.cpp`): a rotated, offset box and an offset trigger give the body Play creates; a ray finds the body's top at the offset and nothing at the entity's origin.

**Done when:** someone else can download the package, run it, walk around and hit things at a stable frame rate without a crash.

---

## Release packaging and licensing

**Goal:** the release package contains only what the demo needs, and every file in it has a known origin and a licence that allows redistribution.

**Why:** `tools/cooker/src/package.cpp` cooks and copies everything under `game/assets`, so today's package would include `model_test.noxscene` with **DamagedHelmet and AlphaBlendModeTest (CC BY 4.0, need attribution)** and **BoxTextured and NormalTangentMirrorTest (licence not confirmed; BoxTextured is marked obsolete upstream)** — none of which the demo shows.

**Steps:**
- [ ] **Package only referenced assets** (moved from the backlog): the packager starts from the scenes listed for the build (`demo_arena.noxscene`), walks `AssetID` fields by reflection (scenes → models → materials → textures, animations, environments), and cooks / copies only those. Validation and test scenes stay out of release packages. *Test:* packaging a scene that references one model produces a package without an unrelated model in the same folder; a missing reference fails the package with a clear error.
    - *Fallback if this slips:* move `model_test.noxscene` and its exclusive models (and the other validation scenes) out of `game/assets` into a `test_assets/` folder the packager doesn't scan.
- [x] **`scifi_panel_*` origin** (`game/assets/textures/scifi_panel_{basecolor,normal,orm,emissive}.png`, added in `a3529d3`): **project-original** — generated procedurally for the PBR validation work (no external source). Its generator wasn't committed; recording that in the provenance list is enough for release.
- [ ] **Confirm BoxTextured's and NormalTangentMirrorTest's licences** at `KhronosGroup/glTF-Sample-Assets/Models/Models.md` (only needed if they could end up in a package).
- [ ] **Asset provenance list** in `engine_design.md` (or `game/assets/ASSETS.md`): one line per asset — origin (generator script, author or URL) and licence. All origins are now known: blocky knight, props, tentacle, fence, OBJ primitives and the two test HDRIs are generated by scripts in `tools/`; the `scifi_panel_*` set is project-original (procedurally generated); checkerboard / grid are trivial patterns; Lantern and AntiqueCamera are CC0; DamagedHelmet and AlphaBlendModeTest are CC BY 4.0.
- [ ] **Packaging check in CI:** after packaging, compare the package's asset list against the provenance list and fail on any file without an entry — so a new unlicensed asset can't slip into a release unnoticed.

**Done when:** the v0.1.0 package contains only the demo's assets, every one of them is in the provenance list, and CI enforces it.

---

## Release v0.1.0

**Goal:** a public, tagged release people can build, run and read about.

**Steps:**
- **README:** what Nox is, screenshots / a GIF of the demo, build steps (vcpkg + `CMakePresets.json`), a short architecture overview (from `engine_design.md`), a link to the Doxygen site.
- **Licence for Nox** (a `LICENSE` file at the repo root — none exists yet). Project-original assets (generated models, textures, HDRIs, the `scifi_panel_*` set) fall under it.
- **`THIRD_PARTY_NOTICES`** at the repo root, also copied into the release package next to `nox_game.exe`:
    - *Code, notice required (MIT):* Jolt Physics, EnTT, Dear ImGui, ImGuizmo, nlohmann-json, cgltf.
    - *Code, no notice required but credited:* miniaudio (public domain / MIT-0), stb (public domain / MIT), MikkTSpace (zlib-style; its header's licence notice must stay intact if the source is redistributed).
    - *Test-only, not shipped:* doctest (MIT).
    - *Fonts:* JetBrains Mono (OFL 1.1) and Lucide (ISC, some glyphs MIT) — their licence files already sit next to the fonts; include them in the package too.
    - *Assets:* only what the package actually contains (from the provenance list) — Lantern (CC0), the Poly Haven HDRI (CC0), and anything else used. Any CC BY asset that ships gets its full attribution line here.
- **Known limitations:** Windows / D3D12 only, OBJ + glTF only, no transparency, double-sided materials or particles yet, and any correctness fix that slipped.
- **Version:** tag `v0.1.0` (matches `vcpkg.json`); a CI release job attaches the packaged demo (with `THIRD_PARTY_NOTICES` and licence files) to the GitHub Release.
- **CI step for `nox docs`** (moved from the backlog), so the published API docs stay at 0 warnings. Copy the `static-analysis` job's structure (zero-warning baseline, `exit 1` on new warnings).
- **Clean-machine test:** download the release zip on a machine (or VM) without the dev setup, run it, play for 10 minutes. Then a clean clone builds from the README alone.
- **Article** for the dev blog, built around two or three design decisions rather than a feature list — e.g. every subsystem a DLL behind a pure interface, with `game.dll` adding components without engine changes; UUIDs on disk vs. handles at runtime; all-or-nothing loading; editor and runtime as separate executables. The 1,817-test suite and the shadows-share-the-skinning-path design are good supporting material.

**Done when:** the tag exists, the release page has the package, notices and notes, the package runs on a clean machine, a clean clone builds from the README alone, and the article is live.

---

## After v0.1.0

Scheduled once the release is out, alongside the remaining scope of Skeletal animation (a 1D blend space for idle / walk / run, root motion, clip scrubbing and a Content Browser preview in the editor, a Quaternius character in place of the generated one if it didn't make the demo; [Skeletal animation](engine_design.md#skeletal-animation)) and Shadows (point lights, PCSS).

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