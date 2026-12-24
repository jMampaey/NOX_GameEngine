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
| 1 | [Editor plugins and remote play controls](#editor-plugins-and-remote-play-controls) | — |
| 2 | [Game plugins and the stats overlay](#game-plugins-and-the-stats-overlay) | 1 |
| 3 | [Release v0.1.0](#release-v010) | — |

Items 1 and 2 are for private tools and not part of what v0.1.0 has to prove; the release doesn't depend on them.

### First release (v0.1.0)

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

**What is already in place:**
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

## Editor plugins and remote play controls

**Goal:** a private program on the same PC can play, pause, step and stop the Nox editor, and always shows the editor's current state. Nox gets a small, general hook that loads editor plugins; the remote control itself is a private plugin that uses it.

**Split between public and private:**

| Part | Where it lives | Released |
|---|---|---|
| Plugin hook: loads plugin DLLs, one interface header | Nox repo | Yes, but it does nothing without a plugin |
| Remote plugin: named pipe, its thread, the messages | Outside the Nox repo, with the private project | Never |

The game (`nox_game.exe`) gets neither. The plugin knows the hook; nothing in Nox knows the plugin.

**Already there:** `PlayController` has every call this needs (`Play`, `Pause`, `Resume`, `StepOnce`, `Stop`, `Current`), and both toolbars use it, so a remote command and a click do the same thing ([Play mode](engine_design.md#play-mode)).

**Decisions:**

| Decision | Choice | Why / alternative |
|---|---|---|
| How a plugin attaches | A DLL in `plugins/` next to `editor.exe`, loaded with `ScopedModule` | Fits the DLL design, and `editor.exe` is the same with or without it. A static library behind a CMake option is simpler, but a local build with the option on would put the plugin in the engine package. |
| Where the plugin's source lives | Outside the Nox repo | v0.1.0 releases the source at the tag, so a CMake option alone wouldn't keep it private. |
| Interface | One header without other Nox includes, `shared/include/interfaces/i_editor_plugin.hpp`: `IEditorPlugin` (`Name`, `Start`, `Update`, `Stop`), `IPlayControls` (`Play`, `Pause`, `Step`, `Stop`, `State`), a log function, an API version and the `NOX_EDITOR_PLUGIN` export macro | Follows the [DLL boundary rules](engine_design.md#dll-boundary-rules). The version check refuses a plugin built against an older header instead of crashing. |
| When `Update` runs | Once per frame, right after `PollEvents` and before `UpdateInputFocus` | The frame then sees the new mode everywhere, as it does when Escape stops Play. |
| Input after a remote Play | The game gets no input until the Game view is clicked if the editor isn't the active window | That is how input focus works today, and it keeps the cursor free. Alternative: bring the editor to the front on a remote Play. |
| Play while the editor is busy | Ignored while a popup or dialog is open or a mouse button is held | The toolbar can't be clicked then either. Playing behind "Save changes?" could save or replace the wrong scene. |
| Turning it off | No `plugins/` folder means no plugins and no message | A user setting can come later if there is ever more than one plugin. |

**Steps:**
1. [ ] **Hook in Nox:** `EditorPlugins` (`editor/src/plugins/`) loads the DLLs at the end of startup, updates them each frame and stops them first in `Shutdown`; `EditorPlayControls` puts `IPlayControls` over `PlayController`. *Written; waiting for the first build and test run (`EditorPlugins`, `EditorPlayControls`).*
2. [ ] **Packaging:** neither package copies `plugins/`: both only take files directly in `bin`. *Test written (`Packaging`).* The tests' own plugin DLLs go to `bin/test_plugins` for the same reason.
3. [ ] **Remote plugin, in the private project:** the pipe server on its own thread, with commands queued for the main thread and state changes sent back. Neither side holds a lock while calling Nox or the pipe. *Tests:* message parsing (half a line, several lines, too long, unknown) and the command table, without a real pipe.
4. [ ] **Connect the external program,** then check by hand: its buttons, state changes made in the editor itself, a reconnect while playing, and a second editor.

**Failure modes:** a plugin that doesn't load gives a warning toast and a log line, and the editor carries on. A second editor can't open the same pipe: its plugin logs that once and stays idle. While the main thread is blocked (a breakpoint, a Windows file dialog), commands wait until frames continue.

**Done when:** all four controls work from the external program and it follows changes made in the editor; closing the editor takes no longer than before, connected or not; the editor behaves the same without a `plugins/` folder; and neither package nor the Nox repo contains the remote plugin.

---

## Game plugins and the stats overlay

**Goal:** a private program on the same PC can switch the stats overlay (F3) of a running `nox_game.exe` on and off, and always shows whether it is on. It works like the editor's remote play controls: Nox gets a general hook, and the plugin itself stays private.

**Needs first:** the plugin hook of [Editor plugins and remote play controls](#editor-plugins-and-remote-play-controls); its loader is reused.

**As it is now** (`runtime/src/main.cpp`): the overlay is `showStats`, a local variable in `Run()`. `--stats` sets its start value and F3 flips it. `--debug-draw` is something else: it decides at startup whether `engine.debugdraw.dll` is loaded, so it can't be switched while the game runs.

**Decisions to agree before work starts:**

| Decision | Proposal | Why / alternative |
|---|---|---|
| When the game loads plugins | Only with `--plugins`, from `game_plugins/` next to `nox_game.exe` | The editor and the game share `bin`, and the editor treats every DLL in `plugins/` as its own. Without the option the game doesn't look for the folder. |
| Loader in packaged games | Stays in | It does nothing without `--plugins`, and whoever can add a DLL there can replace `game.dll` too. Leaving it out would need a second build of the runtime. |
| Interface | A header of its own, `i_game_plugin.hpp`, with its own API version | A shared version would refuse editor plugins after a change that is only for the game. |
| Loading code | Move it out of `EditorPlugins` into one template in `shared/include`, used by both | The runtime may not contain editor code, and a copy would drift. `EditorPlugins` and its tests keep working as they are. |
| What a plugin can switch | Only the stats overlay: `IStatsOverlayControls` with `SetVisible(bool)` and `IsVisible()` | Every addition raises the API version, so start small. Debug drawing can come later, but only for a game started with `--debug-draw`. |
| One value | F3, `--stats` and `SetVisible` change the same value, and turning the overlay on resets its averages in every case | The external program then follows F3, and all three behave the same. |
| When `Update` runs | Every frame right after F3 is read, before the check for a minimized window | That check skips the rest of the frame, so a later call would stop the plugin while the game is minimized. |

**Steps:**
1. [ ] **Shared loader:** the template, with `EditorPlugins` on top of it. *Tests:* the existing `EditorPlugins` suite passes unchanged.
2. [ ] **Game hook:** `i_game_plugin.hpp`, `GamePlugins`, `--plugins` (also in the usage text), and the overlay switch moved out of `Run()` into a small class. Plugins start after the scene is loaded and stop first in `Shutdown`. *Tests:* loading, updating and stopping a game plugin; an editor plugin in `game_plugins/` is refused; the switch starts from `--stats`, follows F3 and `SetVisible`, and setting the same value again changes nothing.
3. [ ] **Packaging:** the existing plugin test also covers `game_plugins/`.
4. [ ] **Game plugin, in the private project,** then check by hand: the button, F3 on the keyboard, a minimized game, closing the game while connected, and the game without `--plugins`.

**Failure modes:** the game has no toasts, so a plugin that doesn't load gives a log line and the game starts anyway. With `--plugins` but without the folder, one log line says so, because the option was given on purpose.

**Done when:** the button and F3 both switch the overlay and the external program always shows the right state; without `--plugins` the game behaves exactly as before; and neither package contains `game_plugins/`.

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