# Nox Engine — Roadmap

Everything that is still planned, in the order it will be built. Finished work and the design of existing features live in [`engine_design.md`](engine_design.md).

**How this file is used.** Each phase below is a *sketch*: the goal, why it sits where it does, what it depends on, the decisions that have to be made, rough steps and a milestone. Before a phase starts, its full design (decisions with options, step checklists, tests) is written out here and agreed. When the phase is finished, its section moves to *Completed Phases* in `engine_design.md` and is removed from this file.

Rules that apply to every phase:
- Every new system gets tests before the next phase starts (see [Testing](engine_design.md#testing)).
- Every delivery leaves a working editor.
- New editor features follow the [notification checklist](engine_design.md#checklist-for-new-features).
- Persistent settings are one struct + `NOX_SETTINGS` ([Phase 21](engine_design.md#phase-21--settings--editor-state-)); never hard-code a value a user or the project may want to change.
- New components are one header + one macro ([Phase 17](engine_design.md#phase-17--component-system--reflection-)); anything the editor edits goes through the undo system ([Phase 20](engine_design.md#phase-20--undo--redo-): `EditorCommands`).
- From Phase 22 on: **`game.exe` keeps working.** Every phase that touches runtime code keeps the `runtime-smoke` CI job green.

---

## Overview

| # | Phase | Track | Depends on |
|---|---|---|---|
| — | [Open items carried from reviews](#open-items-carried-from-reviews) | Housekeeping | — |
| 22 | [Standalone runtime (`game.exe`)](#phase-22--standalone-runtime-gameexe) | Runtime | 21 ✅ (project settings) |
| 23 | [Editor icons](#phase-23--editor-icons) | Editor | 21 ✅ (user settings) |
| 24 | [Lighting: directional & point](#phase-24--lighting-directional--point) | Rendering | — |
| 25 | [Editor billboards & light gizmos](#phase-25--editor-billboards--light-gizmos) | Editor | 23, 24 |
| 26 | [PBR materials](#phase-26--pbr-materials) | Rendering | 19, 24 |
| 27 | [Material editor (Unreal-style)](#phase-27--material-editor-unreal-style) | Editor | 20, 26 |
| 28 | [Input system with actions](#phase-28--input-system-with-actions) | Gameplay | 21 ✅ (project settings), 22 |
| 29 | [Character controller & third-person camera](#phase-29--character-controller--third-person-camera) | Gameplay | 28 |
| 30 | [glTF import](#phase-30--gltf-import) *(suggested)* | Assets | 26 |
| 31 | [Skeletal animation](#phase-31--skeletal-animation) | Animation | 29, 30 |
| 32 | [Prefabs](#phase-32--prefabs) *(suggested)* | Editor / Scene | 20 (entity UUIDs) |
| 33 | [Shadows](#phase-33--shadows) *(suggested)* | Rendering | 24 |
| — | [Backlog](#backlog) | — | — |

### Why this order

1. **Undo/Redo first** ✅ *(done: [Phase 20](engine_design.md#phase-20--undo--redo-), with entity UUIDs pulled forward from Phase 32)*. It is the one feature that gets more expensive with every editor feature built before it: each edit path (Inspector, gizmo, Scene Tree, Materials panel, Content Browser drops) must become a command. Today there are a handful of choke points — `ComponentEdit::Commit`, `SceneEdit`, `MaterialEditor` — so it is the cheapest it will ever be. Everything after it (light placement, the material editor) is born undoable.
2. **Settings and editor state next** ✅ *(done: [Phase 21](engine_design.md#phase-21--settings--editor-state-))*, because several later phases need somewhere to store things: input actions and the startup scene are *project* settings, the outline colour and camera speed are *user* settings, and the open panels and camera pose are *editor state*. Built once on reflection, so a settings struct is drawn by the same generic code as a component.
3. **`game.exe` before any new feature** *(moved forward 2026-10-07; was Phase 29)*. Phases 13–21 built scene files, UUID assets, material assets, reflection and project settings, and every one of them claims to be editor-independent. Nothing has proved it yet. Each new phase adds editor code, so finding the hidden editor dependencies gets more expensive over time, exactly like undo did. Doing it now also gives the gameplay phases a runtime to be verified in, and gives every later phase a CI check (`runtime-smoke`) that keeps the editor and runtime apart.
4. **Icons before billboards** — billboards *are* icons drawn in the scene, and the toolbar / Content Browser / Scene Tree icons use the same atlas.
5. **Lighting before billboards and PBR.** Lights are the main thing billboards exist for, and PBR is a lighting model — it needs light data to shade with. Lighting also forces the renderer groundwork (constant buffers instead of root constants, HDR target, tonemap, sRGB) that PBR then relies on.
6. **The material editor after PBR**, so it is designed around the real parameter set instead of texture + tint.
7. **Gameplay foundation: input → character → camera** is the minimum for something playable, built and checked in both editor Play mode and `game.exe`.
8. **Skeletal animation last of the requested features.** It is the largest, needs a file format that has skins (OBJ doesn't — hence glTF import first), and is most useful once there is a character to animate.

The rendering track (24 → 26 → 27) and the gameplay track (28 → 29) don't depend on each other. If you want to see your hack-and-slash character move sooner, do 28–29 right after 22 — they only need Phases 21 and 22, which will both be done.

---

## Open items carried from reviews

Still open from [Reviews & Fixes](engine_design.md#reviews--fixes) and earlier phases. Each is small; pick them up between phases or fold them into the phase noted.

- [ ] Debug-draw render regression test (`DrawDebugLines` clamping at `MAX_DEBUG_LINE_VERTS`, depth vs. no-depth PSO) — with `RecordingRenderer`.
- [ ] Per-pass GPU timing → **Phase 24** (the frame gets several passes there).
- [ ] Check that the nightly soak/ASAN job covers every `engine.soak` test (CI config) → **Phase 22** touches the CI config anyway.
- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene (Phase 17). Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Scene Tree: expand to reveal a picked child (Phase 15).
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; ID buffer also picks billboards for free (see Phase 25).
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Phase 22 — Standalone Runtime (`game.exe`)

**Goal:** a `game.exe` that runs the game without the editor. It loads the startup scene from project settings, runs `game.dll`, renders through the primary camera in a window sized from project settings, and can be packaged into a folder that runs on another PC.

**Why now:** see [Why this order](#why-this-order), point 3.

**Non-goals:** installers, pak/archive files, compression; cooked binary scenes (backlog); hot reload in the runtime; gameplay systems (Phases 28–29); an in-game console (backlog).

### Decisions to settle

#### Decision A — Shared host loop

The editor's `main.cpp` owns module loading, init order, the frame loop and shutdown order. `game.exe` needs the same thing without panels.

| | A1. `EngineHost` class **(recommended)** | A2. Copy the loop into `game.exe` |
|---|---|---|
| How | `EngineHost` (in `engine.systems.objects`): load modules in order through `ScopedModule<T>`, build `GameContext`, `Tick(dt)`, shut down in reverse. The editor becomes "host + UI". | A second `main.cpp` with its own init and shutdown order. |
| Shutdown-order bugs | Fixed once (the Phase 9 renderer-last lesson lives in one place). | Two places to keep in sync. |
| Soak tests | Drive `EngineHost` directly. | Keep their own copy. |

#### Decision B — Play logic outside the editor

`PlayController` (`editor/src/`) holds the fixed-step accumulator, `PhysicsSync` lifetime and the game update order. The runtime needs the same thing minus snapshot/restore.

**Recommended:** extract `PlaySession` (`engine/core/src/systems/play_session.cpp`, header in `shared/include/`): `Begin(scene)`, `Tick(dt, game)`, `End()`, `SetPhysicsSettings(gravity, stepRate)`. `PlayController` keeps the Edit/Play/Paused state machine and the serializer snapshot, built on top of `PlaySession`. The fixed-step tests move with it unchanged.

#### Decision C — Project settings in the runtime

The `settings.Project.*` types are declared in `editor/src/project_settings.*`, so `game.exe` can't see them.

**Recommended:** move the `Project`-scope settings types into `engine/core/src/systems/project_settings.*` (header in `shared/include/`). `SettingsRegistry` and `SettingsFile` are already in `engine.systems.objects`. User settings and editor state stay in the editor.

#### Decision D — What the runtime renders into

| | D1. Back buffer directly **(recommended)** | D2. `DEFAULT_VIEW` + copy |
|---|---|---|
| How | A runtime path in the renderer that sets the camera and draws into the swapchain target | Same view path as the editor, then a full-screen copy to the back buffer |
| Cost | Small renderer addition | One extra copy per frame; no renderer change |
| Later | Tonemap (Phase 24) writes to the back buffer anyway | The copy becomes the tonemap pass |

D2 is the fallback if D1 touches too much of `D3D12Renderer`. Decide after reading the view code.

#### Decision E — Packaging

`engine.cooker.exe --package <outDir>`: cook `game/assets` → `<out>/assets`, copy `game.exe`, the engine DLLs, `game.dll`, shader(s) and `project.noxproject`. Scenes stay JSON (cooked binary scenes are a backlog item).

- **Everything or referenced only?** Start with everything. A reference walk (scene → mesh / material → texture, using reflection to find `AssetID` fields) is a later improvement.
- **`engine.debugdraw.dll`:** optional and off by default in the runtime (`--debug-draw` flag). It is not packaged in Release.
- **Editor-only content** (`editor/resources/`, from Phase 23) is never packaged.

#### Decision F — Runtime command line

`game.exe [--project <path>] [--scene <path>] [--frames <n>] [--headless] [--debug-layer] [--debug-draw]`

- `--frames n` exits cleanly after n frames (CI).
- `--headless` opens no visible window and skips present, if the renderer allows it. Otherwise the CI job probes for a GPU and skips, like the integrated soak.
- `--debug-layer` defaults on in Debug builds and off in Release.
- Exit code 0 on success, non-zero on any load failure, with the reason logged.

### Step 1 findings — editor coupling audit (2026-10-07)

Read from the repository snapshot: `engine/core/CMakeLists.txt`, `editor/CMakeLists.txt`, `game/CMakeLists.txt`, `editor/src/main.cpp`, `play_controller.*`, `project_settings.*`, `shared/include/game_context.hpp`, `i_renderer.hpp`, `i_scripting.hpp`, `settings.hpp`, and the `settings`, `scene_assets`, `render_system` and `physics_sync` sources. Not yet read line by line: `scene_serializer.cpp`, `reflected_json.cpp` — re-check their includes at the start of Step 2.

**Already runtime-clean (no change needed)**
- `engine.systems.objects` links only `engine.interfaces` + nlohmann-json; the sources read include no `editor/` header, no ImGui, no `AssetDatabase` / `AssetWatcher` / cooker. `RenderSystem`, `SceneAssets`, `PhysicsSync` and `SettingsRegistry` / `SettingsFile` can be used by `game.exe` as they are.
- The registries take an absolute cooked root (`Init(cookedDir)`), and the renderer finds `mesh_shader.hlsl` next to its DLL. Neither depends on the working directory.
- `game.dll` links only `engine.core.objects`. `GameModule` uses only `ctx.components` (to register its components); it reads no other `GameContext` field today.
- Reflection metadata: nothing editor-only is needed at load time. Editor behaviour lives in `editor/src/component_extensions.*`, keyed by name and never consulted by the serializer.

**Must change**

| # | Finding | Where | Fix (step) |
|---|---|---|---|
| F1 | Project settings types (`settings.Project.General / Physics / Window`) and `ProjectSettings::StartupScenePath` live in the editor | `editor/src/project_settings.*` | Move to `shared/include/project_settings.hpp` + `engine/core/src/systems/project_settings.cpp` (Decision C, Step 2) |
| F2 | Fixed-step accumulator, gravity and `PhysicsSync` lifetime live in the editor's `PlayController` | `editor/src/play_controller.*` | Extract `PlaySession` (Decision B, Step 2). `tests/CMakeLists.txt` compiles `play_controller.cpp` — update it with the move. |
| F3 | Module loading, init order, `GameContext` assembly and shutdown order are inline in `EditorApp`, interleaved with ImGui/D3D12 setup and `EditorUI::Init` | `editor/src/main.cpp` | `EngineHost` (Decision A, Step 2) |
| F4 | `GameContext` is filled field by field with no check — the old `materialRegistry` nullptr bug can recur in a second host | `main.cpp`, `game_context.hpp` | `GameContext::Validate()`, called by both hosts (Step 2) |
| F5 | **The renderer can't draw to the window.** `DrawMesh` / `DrawDebugLines` are ignored outside a view, and views are offscreen targets the editor only shows through ImGui. There is no back-buffer view and no blit. | `i_renderer.hpp`, `d3d12_renderer.cpp` | Decision D now needs a renderer change either way (see below). Read `d3d12_renderer.cpp` before choosing (Step 3). |
| F6 | **Scenes aren't cooked.** `.noxscene` files are read from `game/assets/scenes/` and `startupScene` is relative to `game/assets`. A packaged folder has no source tree. | `project_settings.cpp`, `NOX_SCENE_DIR` | Packaging copies every `.noxscene` to `<out>/` at the same relative path (`<out>/scenes/default.noxscene`), and the runtime resolves `startupScene` against the exe folder (Decision E, Step 4) |
| F7 | Scene load order: the editor opens the scene **before** `game.dll` registers its components, then calls `ResolveUnresolvedComponents` | `main.cpp` | Runtime loads `game.dll` first, then opens the scene. No unresolved components on the happy path; still call `ResolveUnresolvedComponents` defensively (Step 3) |
| F8 | v1/v2 scenes with a legacy `materials` table are migrated to material assets by the editor only (`MaterialMigration`); the runtime would draw them white | `editor/src/material_migration.*` | Runtime refuses a scene that returns legacy materials (log + non-zero exit). Packaging refuses to package one. Re-save in the editor to upgrade (Steps 3–4). |
| F9 | `IScripting` always starts the file watcher and copies `game.dll` to a temp file — editor behaviour | `engine.scripting.dll` | New Decision G below |
| F10 | Every `NOX_*` path define (`NOX_PROJECT_ROOT`, `NOX_ASSET_SOURCE_DIR`, `NOX_SCENE_DIR`, `NOX_PROJECT_FILE`) is an absolute source-tree path baked in at compile time | `editor/CMakeLists.txt` | `game.runtime` gets **none** of them; every runtime path is relative to the exe folder (or `--project`) (Step 3) |
| F11 | `engine.systems.objects` is documented as "linked ONLY by the editor and the tests" | `engine/core/CMakeLists.txt` | Update the comment: editor, tests and `game.runtime` — still never `game.dll` (Step 3) |
| F12 | The crash handler (minidumps) is editor code | `editor/src/crash_handler.*` | Optional: move it into `engine.systems.objects` so the runtime writes dumps too (Step 3, nice-to-have) |
| F13 | Physics is initialised with hard-coded gravity `{0, -9.8, 0}`; project gravity is applied only on Play | `main.cpp` | `PlaySession::Begin` applies the project gravity, so the runtime gets it automatically. No separate fix. |

#### Decision G — How the runtime loads `game.dll` *(added after the audit, F9)*

| | G1. Load it directly **(recommended)** | G2. Through `engine.scripting.dll` |
|---|---|---|
| How | `ScopedModule<IGameModule>` with `CreateGame` / `DestroyGame`, the way every other module is loaded. Before unloading: `Shutdown`, then `UnregisterAllOwnedBy(ComponentOwner::Game)` | Reuse `IScripting::LoadGame`; add an option to skip the watcher and the temp copy |
| What ships | No scripting DLL, no watcher thread | Scripting DLL + an option only the runtime uses |
| Risk | Must repeat the unregister-before-unload rule (one place, tested) | A watcher could accidentally run in shipped builds |

#### Decision D, revised by F5

Both options now need a renderer change. Pick after reading the view code in `d3d12_renderer.cpp`:
- **D1** — a special `BACKBUFFER_VIEW` handle: `BeginView(BACKBUFFER_VIEW)` targets the current swapchain buffer, with its own depth buffer recreated in `Resize`.
- **D2** — the runtime draws into `DEFAULT_VIEW`, then a new `PresentView(view)` copies or blits it to the back buffer. Phase 24's tonemap pass can later replace that copy.

### Steps

**Step 1 — Editor-coupling audit** ✅ *(2026-10-07; findings below)*
- [x] Editor-only dependencies of `engine.systems.objects`
- [x] Editor-only reflection metadata needed at load time
- [x] Paths that assume the source layout
- [x] What `GameContext` fields `game.dll` reads, and who sets them
- [x] Findings written into this section

**Step 2 — Extraction**
- [ ] `PlaySession` out of `PlayController` (Decision B); fixed-step tests move with it.
- [ ] Project settings types out of the editor (Decision C).
- [ ] `EngineHost` (Decision A); the editor's `main.cpp` moves onto it with no behaviour change.
- [ ] `GameContext::Validate()` asserts every required pointer is set; called by both hosts (guards against a repeat of the `materialRegistry` nullptr bug).
- [ ] Every delivery still leaves a working editor; all existing tests pass.

**Step 3 — `game.exe`**
- [ ] `game/runtime/src/main.cpp`, CMake target `game.runtime` (output `game.exe`). It must not link any `editor` target, ImGui or `engine.cooker.objects`. A CMake check fails the configure if one appears in its link closure.
- [ ] Boot: parse args → load project settings → registries rooted at `<exe dir>/assets` (read-only; no scanner, no watcher) → `EngineHost` → load `game.dll` directly (no scripting watcher) → open the startup scene → `PlaySession::Begin` → loop → `End` → shutdown.
- [ ] Window title, size and fullscreen from `settings.Project.Window`; rendering per Decision D through the primary camera. No camera means a clear colour and a logged warning.
- [ ] Missing startup scene or cooked asset: log the reason, exit non-zero (no toasts in the runtime).

**Step 4 — Packaging**
- [ ] `engine.cooker.exe --package <outDir>` (Decision E).
- [ ] Run the packaged folder from a path outside the repo to prove nothing reads the source tree.

**Step 5 — CI**
- [ ] `runtime-smoke` job (per push, blocking): build `game.runtime` + `engine.cooker`, package, run `game.exe --frames 120` (headless or GPU-probe skip), expect exit 0.
- [ ] Dependency check: `dumpbin /dependents game.exe` lists no ImGui or editor DLL.
- [ ] While in the CI config: confirm the nightly job runs every `engine.soak` test (carried item).
- [ ] Discord notification names the failing stage, like the other jobs.

### Tests
- `PlaySession`: the moved fixed-step tests, plus Begin/Tick/End without an editor.
- `EngineHost`: modules load in order and shut down in reverse; a failing module load unwinds what was loaded.
- `GameContext::Validate`: fails for each missing required pointer.
- Load parity: one fixture scene loaded through the editor path and through the runtime path (cooked root only) gives the same entities, UUIDs, components and resolved materials.
- Project settings load from a packaged folder; missing file → defaults with a warning.
- Soak: `EngineHost` boot → 60 frames → shutdown × N, with no leaked handles (process handle count, as in the scene soak).

### Notifications
The runtime has no toasts; everything goes to the log. For the editor, nothing new is user-visible. If an editor *Launch Standalone* button is added later, it needs Success/Error toasts per the checklist.

**Milestone:** the packaged folder, copied outside the repo, runs `default.noxscene` in a window. Physics runs and `game.dll` updates, with no editor code loaded. `runtime-smoke` is green and blocking, and the editor behaves exactly as before.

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

## Phase 28 — Input System with Actions

**Goal:** gameplay code asks about *actions* (`Jump`, `Attack`, `Move`, `Look`), not keys. Bindings are data in project settings, so they can change without recompiling `game.dll` — the model of Unreal's Enhanced Input and Unity's Input System.

**Design questions to settle:**
- **Action types:** button (pressed / held / released this frame), 1D axis, 2D axis (e.g. `Move` from WASD *or* a gamepad stick, composed from four keys).
- **Devices:** keyboard and mouse through `engine.platform` (extend `IPlatform` with key/mouse/raw-delta events instead of polling `GetAsyncKeyState`), gamepad through XInput (hack-and-slash games are often played on a pad). Modifiers: dead zone, invert, sensitivity, scale.
- **Contexts / mapping layers:** a stack of action maps (Gameplay, Menu) that can be pushed and popped, so the same key can mean different things.
- **Frame consistency:** sample input once per frame into a snapshot; "pressed this frame" must not be missed or doubled, including across `game.dll` hot reload.
- **Interface:** `IInput` in `shared/include`, POD-only across the DLL boundary (action IDs = hashed names, like component IDs).
- **Editor integration:** in Play mode the Game view gets input only when focused (click to capture, Shift+F1 to release the mouse, like Unreal); the editor camera never sees game input and vice versa. Mouse lock for gameplay reuses `MouseCapture`.
- **Runtime integration:** `game.exe` (Phase 22) owns input directly through `EngineHost`; no focus rules needed.
- Bindings editor in Project Settings (Phase 21), plus "press a key to bind".

**Milestone:** `game.dll` moves a test entity with `Move` and jumps with `Jump`, working from both keyboard and gamepad, in the editor and in `game.exe`, with bindings changed in Project Settings and no rebuild.

---

## Phase 29 — Character Controller & Third-Person Camera

**Goal:** a playable third-person character: walk, run, jump, collide with the level, and a camera that follows behind it without clipping into walls.

**Character controller — design questions:**
- **Kinematic vs. dynamic.** A kinematic capsule controller (Jolt's `CharacterVirtual`) is the standard for action games: precise, no physics jitter, handles steps and slopes. Wrap it behind `IPhysics` (no Jolt types across the boundary).
- **Component:** `nox.CharacterController` (capsule size, max slope, step height, gravity scale, ground snapping) — reflected, editable; movement *speed and feel* are game code, the controller only moves and reports ground state.
- **Physics queries needed now:** ray casts and shape casts on `IPhysics` (also used by the camera and later by combat hit detection), collision layers / filtering (player vs. world vs. enemies).
- How the controller fits `PhysicsSync` and `PlaySession` (created in `Begin`, removed in `End`).
- Root entities only (as rigidbodies) — or lift that limit here.

**Third-person camera — design questions:**
- `nox.ThirdPersonCamera` or game-side code? Recommendation to evaluate: a reusable engine component (target entity by `EntityUUID`, distance, pitch limits, offset, lag/smoothing, collision radius) driven by the `Look` action.
- **Collision:** sphere-cast from target to desired position; pull in when blocked, ease back out.
- Orbit vs. lock-on: lock-on targeting is very hack-and-slash; design the camera so a target can override the look direction later.
- The camera writes the transform of a `nox.Camera` entity, so the Game view and `game.exe` need nothing new.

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