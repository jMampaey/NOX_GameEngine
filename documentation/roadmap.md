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
| 1 | [Release v0.1.0](#release-v010) | — |

**Why this order:**
- The attack and the stats overlay (both done) prove "built for hack & slash" and give the article real numbers.
- The seven correctness fixes from the 2026-11-25 review are done (merged into `engine_design.md`), so the demo is built on them.
- **Demo scene** is done: `demo_arena.noxscene` with the Quaternius character, packaged and playtested as a release build with no findings ([Demo](engine_design.md#demo-demo_arenanoxscene)).
- **Packaging and licensing** are done: packages hold only the assets the scenes reference, a missing reference fails the package, and every shipped file needs a row in `game/assets/ASSETS.md` ([Packaging](engine_design.md#packaging), [Asset provenance](engine_design.md#asset-provenance)).

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer would also replace the billboards' screen-rect test ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)) and let clicks go through an alpha-masked material's holes.
- [ ] Per-object selection outlines: with several entities selected, outline each one where it overlaps another selected entity (an ID per object in the outline mask instead of one shared bit). Today the selection is outlined as one shape ([Selection outline](engine_design.md#selection-outline)).
- [ ] Alpha-masked detail that thins out with distance (chain-link fences, foliage): alpha-to-coverage, or mips that preserve alpha coverage in the cooker.
- [ ] Skinned selection outline: `DrawOutline` takes no joints, so an animated mesh is outlined in its bind pose. Joints per outlined mesh (or the scene pass's queued items) fix it.
- [ ] HDR sky, validation: compare a grid of metal spheres at every roughness (the PBR validation scene was removed in the December 2026 cleanup; rebuild a small one) with the glTF sample viewer using the same HDRI; check in RenderDoc that the sky pass only touches uncovered pixels ([Environment maps and sky](engine_design.md#environment-maps-and-sky)).
- [ ] HDR sky, editor: grey out Sky / Ground Color while an environment map is set (needs an "enabled if" next to `VisibleIf`); a toast when an `.hdr` fails to cook (today: the Console and the Inspector's status line).
- [ ] Soak test for physics events + triggers + attacks together (one soak file per major system, as the other systems have).
- [ ] `RenderView::ResetTargets()`: `ResizeView` (`d3d12_renderer_views.cpp`) resets 9 members by hand while `DestroyView` uses `= {}`; one helper so a new target can't be forgotten.
- [ ] Decide `PoolAllocator`'s fate: no production callers — use it or delete it.
- [ ] `lighting_common.hlsl`'s `PointLightFalloff`: clamp distance to ≥ 0 like `lighting_math.hpp` (inert today, keeps CPU and GPU identical).
- [ ] Flaky test: "Focus loss releases everything held, then reports FocusLost" (`test_platform_input.cpp`) failed once when real focus changed during the run (passes alone). Make the platform tests ignore focus messages they didn't post, or give the fixture a window that can't take focus.
- [ ] `GameModule::UpdateAttacks` updates at most 16 entities with a `game.Attack` per frame (`attackers[16]`); a 17th attacker silently does nothing. Fine for the demo; revisit with enemy AI.
- [ ] **Scenes for the build:** packaging includes every scene under `game/assets`. A scene list in Project Settings (startup scene plus extras) once there is more than the demo to choose from.
- [ ] **Generator scripts:** the blocky knight, the props and the `scifi_panel_*` textures have no committed generator (`ASSETS.md` says so). The design doc used to name scripts in `tools/` that were never committed; if an asset is regenerated, commit its script with it.
- [ ] `game/assets/shadow_validation/`: left over after its scene was removed; nothing references it. Delete.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Release v0.1.0

**Goal:** a public, tagged release of the **engine** that people can build, try and read about. The demo is the sample project that shows it off, not the product.

**Steps:**
- [x] **Engine package:** `nox package -Engine` (target `engine.package`, cooker `--package-engine`) builds `package\engine`: editor, runtime, cooker, DLLs, the prebuilt `game.dll` and the sample project, so the editor runs without a build ([Engine package](engine_design.md#engine-package)). The game package moved to `package\game`.
- **README:** what Nox is, screenshots / a GIF of the demo, build steps (vcpkg + `CMakePresets.json`), a short architecture overview (from `engine_design.md`), a link to the Doxygen site.
- [x] **Licence for Nox:** MIT, `LICENSE` at the repo root. Project-original assets fall under it.
- [x] **`THIRD_PARTY_NOTICES.md`** at the repo root: code (Jolt, EnTT, nlohmann-json, miniaudio, stb; editor / tools only: ImGui, ImGuizmo, cgltf, MikkTSpace, doctest), fonts, and the shipped third-party assets (Lantern, the Quaternius character, the Poly Haven sky). Both files ship next to `nox_game.exe` ([Packaging](engine_design.md#packaging)).
  - [ ] Before tagging: check every copyright line against `vcpkg_installed/x64-windows/share/<port>/copyright` (the years were written from memory).
- **Known limitations:** Windows / D3D12 only, OBJ + glTF only, no transparency, double-sided materials or particles yet, and so on.
- **Version:** tag `v0.1.0` (matches `vcpkg.json`). The release is the source at the tag plus, optionally, a zip of the engine package (release preset, licence files included) so people can try the editor without building. The CI workflows aren't running at the moment, so the zip is built and uploaded by hand.
- **CI step for `nox docs`** (moved from the backlog), so the published API docs stay at 0 warnings. Copy the `static-analysis` job's structure (zero-warning baseline, `exit 1` on new warnings).
- **Clean-machine test**, on a machine (or VM) without the dev setup:
  - Unzip the engine package, start `editor.exe`: the sample project opens, Play works, a scene edit saves, and the package's own `engine.cooker.exe --package project <out>` produces a game that runs.
  - A clean clone builds from the README alone and `editor.exe` opens the sample project.
- **Article** for the dev blog, built around two or three design decisions rather than a feature list — e.g. every subsystem a DLL behind a pure interface, with `game.dll` adding components without engine changes; UUIDs on disk vs. handles at runtime; all-or-nothing loading; editor and runtime as separate executables. The 1,817-test suite and the shadows-share-the-skinning-path design are good supporting material.

**Done when:** the tag exists, the release page has the notes, notices and (optionally) the engine package, the engine package runs on a clean machine, a clean clone builds from the README alone, and the article is live.

---

## After v0.1.0

Scheduled once the release is out, alongside the remaining scope of Skeletal animation (a 1D blend space for idle / walk / run, root motion — `UAL1_Standard_RM.glb` has the root-motion versions of the player's clips — clip scrubbing and a Content Browser preview in the editor; a better melee weapon for the player (the sword is still a scaled cube; Quaternius's CC0 LowPoly Medieval Weapons fit the style); [Skeletal animation](engine_design.md#skeletal-animation)) and Shadows (point lights, PCSS).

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