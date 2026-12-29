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

## Next up

| | What | Needs first |
|---|---|---|
| 1 | [A game in its own repo](#a-game-in-its-own-repo) | — |
| 2 | [Material editor (Unreal-style)](#material-editor-unreal-style) | — |
| 3 | [Double-sided materials](#double-sided-materials) | With 2 |
| 4 | [Prefabs](#prefabs) | — |

Still open from finished systems, to pick up alongside these:

- **[Skeletal animation](engine_design.md#skeletal-animation):** a 1D blend space for idle / walk / run; root motion (`UAL1_Standard_RM.glb` has the root-motion versions of the player's clips); clip scrubbing and a Content Browser preview in the editor.
- **[Shadows](engine_design.md#shadows):** point lights, PCSS.
- **A better melee weapon for the player:** the sword is still a scaled cube. Quaternius's CC0 LowPoly Medieval Weapons fit the style.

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
- [ ] CI step for `nox docs`, so the published API docs stay at 0 warnings. Copy the `static-analysis` job's structure (zero-warning baseline, `exit 1` on new warnings). Only useful once the workflows run again.
- [ ] `game/assets/shadow_validation/`: left over after its scene was removed; nothing references it. Delete.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## A game in its own repo

**Goal:** the hack & slash gets its own repo with its own `game.dll`, assets, scenes and `project.noxproject`, and Nox can build, run, edit and package it. The `game/` folder in the Nox repo stays: it is the engine's sample project.

**Why the sample stays:** CI cooks it, the engine package ships it, and `engine.tests` compiles its attack code. Without it, Nox couldn't build or test itself without a second repo.

**What ties Nox to its own `game/` today:**

| Where | What |
|---|---|
| Root `CMakeLists.txt` | `add_subdirectory(game)` |
| `runtime/CMakeLists.txt` | Cooks `game/assets`, copies its scenes and project file into `bin`, and packages it (`game.package`) |
| `editor/CMakeLists.txt` | The default project and state folder, and the project in `engine.package` |
| `nox.ps1` | `nox cook` cooks `game\assets`; the build folder is always `build\Debug` or `build\Release` |

Opening another project already works with `editor.exe --project <dir>` ([Engine package](engine_design.md#engine-package)). Building its code is what's missing.

**Decisions:**

| Decision | Choice | Why / alternative |
|---|---|---|
| How the game is built | By Nox, with a CMake setting `NOX_GAME_DIR`. The default is Nox's own `game/` | One CLion project for engine and game, and nothing changes for CI and releases. Including Nox from the game with `add_subdirectory` breaks every `CMAKE_SOURCE_DIR` in Nox. A prebuilt SDK is a lot more work, because `game.dll` also links `engine.core.objects`, and it would need a rebuild after every engine change. |
| Build folder | One for each game, `build/<game>-Debug`. `nox.ps1` passes it with `-B`; CLion uses a preset in `CMakeUserPresets.json` (not in Git) | `bin` holds one `game.dll`, one `assets/` and one `scenes/`. Sharing it would mix two games. |
| Code every game needs | A CMake function `nox_add_game()` with the target, the links and the generated component includes | Otherwise each game copies about 50 lines of `game/CMakeLists.txt`, and the copies drift. |
| `engine.package` | Only exists while `NOX_GAME_DIR` is the sample | It copies `game.dll` and the project. With another game it would put private code and assets in an engine release. |
| `engine.tests`, `engine.soak`, CI | Always the sample | Nox's tests can't depend on a repo that others don't have. The game gets tests of its own when it has logic worth testing. |
| Which engine version a game uses | Two folders next to each other. The game's README names the Nox version it was last built with | A Git submodule records it by itself, but gives a second checkout of Nox and an extra step for every engine change. It can still come later. |
| Where code goes | If another game could use it, it goes in Nox | Keeps the engine useful for more than one game. |

**Layout of the game repo:**

```
CMakeLists.txt        nox_add_game()
project.noxproject
src/                  gameplay code, with src/components/
assets/               with scenes/ and ASSETS.md
.gitattributes        the Git LFS rules, copied from Nox
.gitignore            with .nox/
```

**Steps:**
1. [x] **`NOX_GAME_DIR` in CMake:** `cmake/game_dir.cmake`; the root, `runtime/` and `editor/` use it instead of `game/`. A folder without `project.noxproject` or `CMakeLists.txt` stops the configure with a clear message. The editor's `.nox/` state goes in the game's folder, and stays in the repo root for the sample. A build folder belongs to the game it started with, and Nox's tests are only built with the sample. Done: the sample works as before, and a copy of `game/` outside the repo builds, plays and hot reloads.
2. [x] **`nox_add_game()`** (`cmake/nox_add_game.cmake`): builds every source in `src/`, with the generated component includes, so a game's `CMakeLists.txt` is that one line. The sample uses it.
3. [ ] **`nox.ps1`:** in a game's folder, or with `-GameDir`, the commands for building, running, cooking and packaging work for that game. CLion gets a preset with the same build folder ([cheat sheet](command_cheat_sheet.md#a-game-in-its-own-folder)). *Written; waiting for the first run.*
4. [ ] **Notices for a packaged game:** `THIRD_PARTY_NOTICES.md` is only about code and fonts. A game's own `assets/ASSETS.md` ships as `LICENSE-Assets.txt`. *Written; waiting for the first package.*
5. [ ] **The game repo:** Whetstone (working title), in a folder next to Nox, with Git LFS set up before the first commit. It starts with a small arena and the sample's player and attack code. *Written; waiting for the first build.*
6. [ ] **CI, for Nox:** configure and build a tiny game outside the repo, so `NOX_GAME_DIR` doesn't break unnoticed.

**Failure modes:** a change to both engine and game takes two commits, and the engine's comes first. Unlike the plugins, `game.dll` has to be built with the same compiler and configuration as the engine; building both together takes care of that.

**Done when:** the game repo builds from a clean clone next to Nox; the editor opens it, and Play, hot reload, saving a scene and `nox package` work; the sample still builds, tests and packages without any setting; and no Nox package contains anything from the game.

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

## Double-sided materials

A `doubleSided` flag on `.noxmat` (glTF `doubleSided` maps to it, removing the import warning); a cull-none variant of each mesh pipeline, chosen by `MeshPipelineFor`; back faces flip their normal in the pixel shader (`SV_IsFrontFace`). Needed for capes, cloth and foliage. Shadow and depth-prepass pipelines get the same variant.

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
| In-game debug console | Tweak values in `nox_game.exe` (the [stats overlay](engine_design.md#nox_gameexe) only shows numbers) | Any time; reuses the debug-text pipeline ([Debug text](engine_design.md#debug-text)) |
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