# Nox Engine — Roadmap

Everything that is still planned, in the order it will be built. Finished work and the design of existing features live in [`engine_design.md`](engine_design.md).

**How this file is used.** Each phase below is a *sketch*: the goal, why it sits where it does, what it depends on, the decisions that have to be made, rough steps and a milestone. Before a phase starts, its full design (decisions with options, step checklists, tests) is written out here and agreed. When the phase is finished, its section moves to *Completed Phases* in `engine_design.md` and is removed from this file.

Rules that apply to every phase:
- Every new system gets tests before the next phase starts (see [Testing](engine_design.md#testing)).
- Every delivery leaves a working editor.
- New editor features follow the [notification checklist](engine_design.md#checklist-for-new-features).
- New components are one header + one macro ([Phase 17](engine_design.md#phase-17--component-system--reflection-)); anything the editor edits from Phase 20 on goes through the undo system.

---

## Overview

| # | Phase | Track | Depends on |
|---|---|---|---|
| — | [Before Phase 20: finish & tidy](#before-phase-20-finish--tidy) | Housekeeping | — |
| 16 | [Static analysis in CI](#phase-16--static-analysis-in-ci) | Stability (parallel) | — |
| 20 | [Undo / Redo](#phase-20--undo--redo) | Editor | 17, 19 |
| 21 | [Settings & editor state](#phase-21--settings--editor-state) | Editor | 17 (reflection) |
| 22 | [Editor icons](#phase-22--editor-icons) | Editor | 21 (theme/user settings) |
| 23 | [Lighting: directional & point](#phase-23--lighting-directional--point) | Rendering | — |
| 24 | [Editor billboards & light gizmos](#phase-24--editor-billboards--light-gizmos) | Editor | 22, 23 |
| 25 | [PBR materials](#phase-25--pbr-materials) | Rendering | 19, 23 |
| 26 | [Material editor (Unreal-style)](#phase-26--material-editor-unreal-style) | Editor | 20, 25 |
| 27 | [Input system with actions](#phase-27--input-system-with-actions) | Gameplay | 21 (project settings) |
| 28 | [Character controller & third-person camera](#phase-28--character-controller--third-person-camera) | Gameplay | 27 |
| 29 | [Standalone runtime (`game.exe`)](#phase-29--standalone-runtime-gameexe) | Runtime | 21, 27, 28 |
| 30 | [glTF import](#phase-30--gltf-import) *(suggested)* | Assets | 25 |
| 31 | [Skeletal animation](#phase-31--skeletal-animation) | Animation | 28, 30 |
| 32 | [Prefabs & entity UUIDs](#phase-32--prefabs--entity-uuids) *(suggested)* | Editor / Scene | 20 |
| 33 | [Shadows](#phase-33--shadows) *(suggested)* | Rendering | 23 |
| — | [Backlog](#backlog) | — | — |

### Why this order

1. **Undo/Redo first.** It is the one feature that gets more expensive with every editor feature built before it: each edit path (Inspector, gizmo, Scene Tree, Materials panel, Content Browser drops) must become a command. Today there are a handful of choke points — `ComponentEdit::Commit`, `SceneEdit`, `MaterialEditor` — so it is the cheapest it will ever be. Everything after it (light placement, the material editor) is born undoable.
2. **Settings and editor state next**, because several later phases need somewhere to store things: input actions and the startup scene are *project* settings, the outline colour and camera speed are *user* settings, and the open panels and camera pose are *editor state*. Built once on reflection, so a settings struct is drawn by the same generic code as a component.
3. **Icons before billboards** — billboards *are* icons drawn in the scene, and the toolbar / Content Browser / Scene Tree icons use the same atlas.
4. **Lighting before billboards and PBR.** Lights are the main thing billboards exist for, and PBR is a lighting model — it needs light data to shade with. Lighting also forces the renderer groundwork (constant buffers instead of root constants, HDR target, tonemap, sRGB) that PBR then relies on.
5. **The material editor after PBR**, so it is designed around the real parameter set instead of texture + tint.
6. **Gameplay foundation, then `game.exe`.** Input → character → camera is the minimum for something playable; `game.exe` is the payoff (the first build that runs without the editor) and it surfaces every hidden editor dependency in one go.
7. **Skeletal animation last of the requested features.** It is the largest, needs a file format that has skins (OBJ doesn't — hence glTF import first), and is most useful once there is a character to animate.

The rendering track (23 → 25 → 26) and the gameplay track (27 → 28 → 29) don't depend on each other. If you want to see your hack-and-slash character move sooner, swap the two tracks — 27–29 only need Phase 21.

---

## Before Phase 20: finish & tidy

Small items to close before new feature work, so the design document matches the code.

- [ ] **Phase 19 Steps 3 and 4 are unchecked** in `engine_design.md`, but the milestone says reached and Step 6 relies on both ("accept a dragged material since Step 3", "migrating `default.noxscene` (automatic, Step 4)"). Verify in code (v3 scene format, `MaterialAssetRegistry` renamed to `MaterialRegistry`, `RequestCreateMaterial` / `RequestWriteMaterial`, v2 → v3 migration) and tick them — or finish what's missing.
- [ ] **Phase 17 Step 4b is unchecked**, but 5b says the Inspector has no per-component code any more. Same check.
- [ ] Commit `default.noxscene` (and the other scenes) re-saved as v3 (supersedes Phase 17's "re-save as v2").
- [ ] Add ✅ to the Phase 10, 18 and 19 headings.
- [ ] Rename `IPanel` → `EditorPanel` (it holds state; the `I` prefix is for pure interfaces).

### Open items carried from reviews

Still open from [Reviews & Fixes](engine_design.md#reviews--fixes) and earlier phases. Each is small; pick them up between phases or fold them into the phase noted.

- [ ] Debug-draw render regression test (`DrawDebugLines` clamping at `MAX_DEBUG_LINE_VERTS`, depth vs. no-depth PSO) — with `RecordingRenderer`.
- [ ] Per-pass GPU timing → **Phase 23** (the frame gets several passes there).
- [ ] Check that the nightly soak/ASAN job covers every `engine.soak` test (CI config).
- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene (Phase 17). Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Scene Tree: expand to reveal a picked child (Phase 15).
- [ ] Outline colour / width → user settings in **Phase 21**.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; ID buffer also picks billboards for free (see Phase 24).
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Phase 16 — Static Analysis in CI

*Unchanged from the original plan. Independent of everything else — can be done between any two phases.*

**Goal:** every nightly run analyses all first-party code with MSVC `/analyze` and reports the warning count, so regressions like F2 (static-in-recursion) and F9 (row-pitch revert) are flagged the day they land.

### Design decisions
- **MSVC `/analyze` first, `clang-tidy` later.** It uses the compiler and headers the project already builds with (D3D12, Win32), needs no second toolchain, and runs from a CMake preset. `clang-tidy` (with `compile_commands.json`, which both presets already export) is a possible follow-up for modernize/readability checks.
- **A separate `analyze` preset and build directory.** `/analyze` roughly doubles compile time; normal Debug/Release builds are unaffected.
- **Controlled by one CMake option**, `NOX_STATIC_ANALYSIS` (OFF by default), applied with `add_compile_options` next to the `/W4 /WX` line. vcpkg ports are built by vcpkg and are not analysed.
- **Third-party headers are not analysed:** `/analyze:external-` combined with the existing `/external:anglebrackets`.
- **Analysis warnings never fail the build:** `/analyze:WX-` overrides `/WX` for C6xxx/C26xxx only. Normal compiler warnings stay errors.
- **Non-blocking at first.** The job reports; it doesn't gate. Once the baseline is zero (fixed or suppressed with a reason), it becomes blocking so new warnings fail the run.

### Step 1 — Build support
- [ ] `NOX_STATIC_ANALYSIS` option in the root `CMakeLists.txt` adding `/analyze /analyze:external- /analyze:WX-`
- [ ] `analyze` configure + build preset in `CMakePresets.json` (inherits `debug`, `build/Analyze`)
- [ ] Local run: `cmake --preset analyze && cmake --build --preset analyze 2>&1 | tee analyze.log`

### Step 2 — Baseline triage
- [ ] First local run: record the warning count per module here
- [ ] Fix real defects; each gets a line in this section with `file:line`
- [ ] False positives: `#pragma warning(suppress: C6xxx) // reason` on the line, never a file-wide disable
- [ ] Record the baseline count here

### Step 3 — Nightly CI job
- [ ] `static-analysis` job in `.github/workflows/ci.yml` (nightly schedule + manual trigger), `continue-on-error: true`
- [ ] Counts unique `warning C6…` / `C26…` / `C28…` / `C33…` lines (a header warning repeats per translation unit), writes the list to the job summary and uploads the log as an artifact
- [ ] Discord message includes the count, as the other stages do

### Step 4 — Make it blocking
- [ ] When the baseline reaches zero: remove `continue-on-error` and fail the job on any analysis warning
- [ ] Tick the Priority 5 item and the carried item in [Reviews & Fixes](engine_design.md#reviews--fixes)

**Milestone:** the nightly job analyses every first-party target, the baseline is zero, and a newly introduced analysis warning fails the run.
---

## Phase 20 — Undo / Redo

**Goal:** every edit made in the editor can be undone and redone with Ctrl+Z / Ctrl+Y (and Edit menu entries showing what will be undone: *Undo Move "Box"*).

**Why here:** see [Why this order](#why-this-order). Depends on Phase 17 (edits go through reflection) and Phase 19 (materials are assets with their own dirty state).

**Design questions to settle:**
- **Command pattern granularity.** A small set of generic commands rather than one class per action:
    - `SetComponentFieldCommand` / `SetComponentCommand` — stores the component's bytes (or reflected JSON) before and after. Covers the Inspector, the gizmo and every game component automatically, because they all end in `ComponentEdit::Commit`.
    - `AddComponentCommand` / `RemoveComponentCommand`.
    - Structure commands: create, delete subtree, duplicate, reparent, rename, reorder. Delete stores the subtree with `SaveSubtreeToString` and restores it with `LoadAdditiveFromString` — the serializer already does the hard part.
    - `EditMaterialCommand` — before/after `MaterialData`, going through `MaterialEditor` so dirty tracking stays correct.
    - `CompositeCommand` for multi-step actions (drop 3 meshes = one undo step).
- **Entity identity across undo.** `EntityID`s change when a deleted subtree is restored, so commands that refer to entities must survive that. Options: (a) a stable editor-side entity GUID (overlaps with Phase 32's entity UUIDs — consider pulling that part forward), or (b) commands remap IDs on restore. Recommendation to evaluate: (a), since prefabs need it anyway.
- **Merging.** A gizmo drag or a slider drag produces one command, not one per frame: open a command on drag start, update its "after" value, close it on release (ImGui's `IsItemActivated` / `IsItemDeactivatedAfterEdit`).
- **Play mode.** The undo stack is frozen during Play (edits are discarded on Stop anyway); Stop doesn't touch the stack.
- **Scope.** Content Browser file operations (move, rename, delete to Recycle Bin) are *not* undoable in this phase — they go through the watcher and Explorer can't undo them consistently. Opening / New scene clears the stack.
- **Dirty state.** `SceneDocument::HasUnsavedChanges` is already exact (serialized comparison), so undoing back to the saved state clears the `*` with no extra work. Keep the stack's "saved" marker only for the title-bar shortcut.
- **Memory.** Cap by count (e.g. 200) or by bytes; delete-subtree commands can be large.

**Rough steps:** command interface + `UndoStack` (no ImGui, fully unit-tested) → route `ComponentEdit::Commit` and the gizmo → Scene Tree / `SceneEdit` structure commands → material edits → Edit menu, shortcuts, merging → soak (thousands of random edits, undo all → scene byte-identical to the start, redo all → byte-identical to the end).

**Milestone:** any sequence of editor edits can be fully undone back to the opened scene and redone, verified byte-for-byte by the serializer in a soak test.

---

## Phase 21 — Settings & Editor State

**Goal:** three kinds of persistent settings, each with a clear owner and file, edited through one generic settings window.

| Kind | Examples | File | In Git? |
|---|---|---|---|
| **Project settings** | startup scene, input actions (Phase 27), physics gravity / step rate, default material, renderer defaults (tonemap, exposure), game window title & resolution | `game/project.noxproject` | Yes |
| **User settings** | theme / UI scale, editor camera speed & sensitivity, gizmo snap steps, outline colour & width, autosave interval, recent scenes list | `%APPDATA%/Nox/user_settings.json` | No (per person) |
| **Editor state** | last open scene, editor camera pose per scene, open panels and dock layout, Content Browser folder & tile size, Scene/Game view toggles | `<project>/.nox/editor_state.json` (+ `imgui.ini`) | No (`.gitignore`) |

**Why here:** Phase 27 (input actions) and Phase 29 (`game.exe` startup scene, window settings) need project settings; Phase 22 icons and several existing "Later: … in editor settings" items need user settings.

**Design questions to settle:**
- **Reuse reflection.** A settings struct declared with the same `NOX_COMPONENT`-style macro (or a `NOX_SETTINGS` variant) gets save/load and an editor UI from existing generic code: `Range`, `Color`, `Angle`, tooltips, enums all work as they do in the Inspector. One new idea: `Category` metadata for grouping into a left-hand tree (like Unreal's Project Settings).
- **Where the generic JSON read/write lives.** It is in the serializer today (`engine.systems.objects`). `game.exe` needs to read project settings too, so it must be reachable from the runtime — same question as Phase 17 Step 6 option B.
- **Versioning and unknown keys** follow the `.noxscene` rules: unknown keys kept/ignored, invalid values fall back to defaults with a warning, never crash on a bad file.
- **Atomic writes** with `WriteFileAtomic`; editor state saved on exit and every N seconds (crash-safe).
- **Edit > Project Settings…** and **Edit > Preferences…** windows; changes apply live where possible; project settings edits mark a dirty `*` and save with Ctrl+S (consistent with materials).
- Does `imgui.ini` move into `.nox/`? (It already holds the Content Browser tile size.)

**Rough steps:** reflected settings structs + JSON read/write + tests → user settings (move outline / snap / camera values) → editor state (restore last scene + camera + panels) → project settings file and window → wire the startup scene.

**Milestone:** close and reopen the editor and it comes back exactly as you left it — same scene, camera, panels and folder; user preferences survive a project switch; project settings are committed and shared.

---

## Phase 22 — Editor Icons

**Goal:** real icons everywhere the editor currently draws ImGui shapes or text: Content Browser tiles (folder, mesh, texture, material, scene), Scene Tree entity rows (by main component), component headers in the Inspector, toolbar buttons (Play/Pause/Stop, Move/Rotate/Scale, World/Local), menu items.

**Design questions to settle:**
- **Icon source.** Options: an icon font (e.g. a permissively licensed one merged into the ImGui font atlas — crisp at any DPI, single colour), or SVG/PNG icons rasterised into an atlas texture (multi-colour, needs a rasteriser for DPI scaling). An icon font is the quickest, sharpest start; Phase 24 billboards need textures in the 3D view, which argues for an atlas.
- **Editor assets vs. game assets.** Icons are editor content, not game content: they live in `editor/resources/` (not `game/assets/`), aren't UUID assets, and `game.exe` never ships them.
- **Icon per component type** comes from reflection metadata (`.Icon("light")`) with a fallback, so game components can have icons too.
- DPI: icons scale with `GetDpiScale()`; rebuild the atlas on DPI change.

**Rough steps:** icon atlas / font loading in `editor_theme` → `EditorIcons::Get(id)` + component icon metadata → replace the ImGui-drawn shapes in the Content Browser → toolbar, Scene Tree, Inspector headers.

**Milestone:** no hand-drawn placeholder icons left; a game component with `.Icon(...)` shows its icon in the Scene Tree and Inspector without editor changes.

---

## Phase 23 — Lighting: Directional & Point

**Goal:** scenes are lit by real lights. `nox.DirectionalLight` (colour, intensity, direction from the entity's rotation) and `nox.PointLight` (colour, intensity, range), reflected components like any other.

**Renderer groundwork (Step 1, before lights):** the current mesh path uses 60 root constants and a texture × tint pixel shader. Lighting needs:
- **Per-frame constant buffer** (camera, light data) and a **per-draw** buffer, replacing root constants; per-frame ring-buffered upload heaps sized for frames in flight.
- **HDR render target** (`R16G16B16A16_FLOAT`) + a **tonemap pass** (ACES or similar) into the back buffer / view target, with exposure. Lights with physical-ish intensities blow out an 8-bit target.
- **Correct colour spaces:** colour textures sampled as sRGB, data textures (normal/roughness, Phase 25) as linear. Needs an sRGB flag in texture `.meta` import settings and cooked format.
- Per-pass GPU timing (carried item) — the frame now has several passes.

**Design questions to settle:**
- **Forward vs. deferred.** For directional + a modest number of point lights, plain **forward** shading with a light list in a structured buffer is simplest and handles transparency later. Clustered/tiled forward is the upgrade path if light counts grow. Recommendation to evaluate: forward, max N point lights per frame (e.g. 64), light culling by distance on the CPU.
- **Shading model for this phase.** Write the light loop so the BRDF is one function — Lambert + Blinn-Phong now, GGX in Phase 25 — so Phase 25 doesn't touch the light code.
- **Ambient.** A scene-level ambient colour (or hemisphere sky/ground colours) so unlit sides aren't black; IBL comes with PBR.
- **Where scene-wide settings live** (ambient, exposure): a `nox.Environment` component on one entity, or scene-level data in `.noxscene` next to `entities`.
- Debug views: unlit, lighting only, normals.

**Rough steps:** CB groundwork + `RecordingRenderer` updates → HDR + tonemap → sRGB import setting → light components + `RenderSystem` collects lights → shader light loop → ambient / environment → debug view modes.

**Milestone:** the default scene is lit by a directional light and a few coloured point lights, editable in the Inspector, saved with the scene, identical in the Scene and Game views.

---

## Phase 24 — Editor Billboards & Light Gizmos

**Goal:** entities without a visible mesh (lights, cameras, empties with gameplay components) show a camera-facing icon in the Scene view that can be clicked to select them, plus shape gizmos for lights.

**Design questions to settle:**
- **Rendering:** screen-aligned quads using the Phase 22 atlas, constant pixel size (like the outline width), depth-tested with a faded "behind geometry" mode, Scene view only, never in `game.exe`.
- **Which icon:** from component metadata (Phase 22's `.Icon`), with a priority when an entity has several (light > camera > other).
- **Picking:** test billboard screen rects before mesh bounds (planned), or switch picking to a GPU ID buffer, which handles billboards, meshes and the hollow-mesh case in one go (carried item).
- **Light gizmos through debug draw:** directional = arrow along its direction; point = range sphere (wireframe, only when selected or always faint). Camera = frustum.
- User settings: billboard size, show/hide per category (Show menu in the Scene view toolbar, like Unreal's).

**Milestone:** every light and camera is visible and clickable in the Scene view; selecting a point light shows its range; nothing of this appears in the Game view.

---

## Phase 25 — PBR Materials

**Goal:** physically based, metallic-roughness materials (the glTF model, also used by Unreal and Unity's standard shaders) lit by the Phase 23 lights.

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

## Phase 26 — Material Editor (Unreal-style)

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

## Phase 27 — Input System with Actions

**Goal:** gameplay code asks about *actions* (`Jump`, `Attack`, `Move`, `Look`), not keys. Bindings are data in project settings, so they can change without recompiling `game.dll` — the model of Unreal's Enhanced Input and Unity's Input System.

**Design questions to settle:**
- **Action types:** button (pressed / held / released this frame), 1D axis, 2D axis (e.g. `Move` from WASD *or* a gamepad stick, composed from four keys).
- **Devices:** keyboard and mouse through `engine.platform` (extend `IPlatform` with key/mouse/raw-delta events instead of polling `GetAsyncKeyState`), gamepad through XInput (hack-and-slash games are often played on a pad). Modifiers: dead zone, invert, sensitivity, scale.
- **Contexts / mapping layers:** a stack of action maps (Gameplay, Menu) that can be pushed and popped, so the same key can mean different things.
- **Frame consistency:** sample input once per frame into a snapshot; "pressed this frame" must not be missed or doubled, including across `game.dll` hot reload.
- **Interface:** `IInput` in `shared/include`, POD-only across the DLL boundary (action IDs = hashed names, like component IDs).
- **Editor integration:** in Play mode the Game view gets input only when focused (click to capture, Shift+F1 to release the mouse, like Unreal); the editor camera never sees game input and vice versa. Mouse lock for gameplay reuses `MouseCapture`.
- Bindings editor in Project Settings (Phase 21), plus "press a key to bind".

**Milestone:** `game.dll` moves a test entity with `Move` and jumps with `Jump`, working from both keyboard and gamepad, with bindings changed in Project Settings and no rebuild.

---

## Phase 28 — Character Controller & Third-Person Camera

**Goal:** a playable third-person character: walk, run, jump, collide with the level, and a camera that follows behind it without clipping into walls.

**Character controller — design questions:**
- **Kinematic vs. dynamic.** A kinematic capsule controller (Jolt's `CharacterVirtual`) is the standard for action games: precise, no physics jitter, handles steps and slopes. Wrap it behind `IPhysics` (no Jolt types across the boundary).
- **Component:** `nox.CharacterController` (capsule size, max slope, step height, gravity scale, ground snapping) — reflected, editable; movement *speed and feel* are game code, the controller only moves and reports ground state.
- **Physics queries needed now:** ray casts and shape casts on `IPhysics` (also used by the camera and later by combat hit detection), collision layers / filtering (player vs. world vs. enemies).
- How the controller fits `PhysicsSync` and Play/Stop (created in `Begin`, removed in `End`).
- Root entities only (as rigidbodies) — or lift that limit here.

**Third-person camera — design questions:**
- `nox.ThirdPersonCamera` or game-side code? Recommendation to evaluate: a reusable engine component (target entity, distance, pitch limits, offset, lag/smoothing, collision radius) driven by the `Look` action.
- **Collision:** sphere-cast from target to desired position; pull in when blocked, ease back out.
- Orbit vs. lock-on: lock-on targeting is very hack-and-slash; design the camera so a target can override the look direction later.
- The camera writes the transform of a `nox.Camera` entity, so the Game view and `game.exe` need nothing new.

**Milestone:** in Play mode you control a capsule with keyboard or gamepad around the default scene — slopes, steps, jumping — with a smooth follow camera that never goes through walls.

---

## Phase 29 — Standalone Runtime (`game.exe`)

**Goal:** a `game.exe` that runs the game without the editor: loads the startup scene from project settings, runs `game.dll`, renders full-screen through the primary camera, and can be packaged into a folder you can copy to another PC.

**Design questions to settle:**
- **What the runtime links.** Today `RenderSystem`, `PhysicsSync`, `SceneAssets` and the serializer are in `engine.systems.objects` (editor + tests); `game.exe` needs them too, but not the editor, ImGui, the asset watcher, the cooker or the database. List every editor-only dependency these systems still have and cut them.
- **A shared host loop.** The editor's `main.cpp` does module loading, init order and the frame loop; `game.exe` needs the same without panels. Extract an `EngineHost` (load modules in order, tick, shut down in reverse) used by both — the editor becomes "host + UI". This also gives the soak tests one place to drive.
- **Packaging (`engine.cooker.exe --package`):** cook `game/assets` → `<out>/assets`, copy DLLs, `game.exe`, shader(s), project settings; scenes as JSON for now (cooked binary scenes are a backlog item). Only referenced assets, or everything? Start with everything.
- **No hot reload** in the runtime: load `game.dll` directly (or link game code statically in a later Release config).
- **Window & display:** title, resolution, windowed / borderless full-screen, vsync from project settings; render straight to the back buffer (no offscreen view needed).
- **Debug-draw in the runtime:** optional DLL, off by default; a console/overlay key later.
- CI: build `game.exe`, package, and smoke-test it (run N frames headless-skip like the integrated soak).

**Milestone:** the packaged folder runs on a machine without the source tree: the character from Phase 28 walks around the startup scene, lit and PBR-shaded, in full screen.

---

## Phase 30 — glTF Import *(suggested)*

**Goal:** import `.gltf` / `.glb` alongside `.obj`. OBJ has no skeletons, skins, animations, tangents or PBR materials, so skeletal animation needs a richer source format; glTF is the open standard, exported by Blender and most DCC tools, and its material model *is* Phase 25's.

**Design questions to settle:**
- Parser: a small, permissively licensed glTF loader from vcpkg (e.g. cgltf) inside `engine.cooker.objects`, like stb.
- **One source file, several assets.** A `.glb` can hold meshes, materials, textures, a skeleton and animation clips. The current model is one source → one UUID. Options: sub-asset UUIDs stored in the source's `.meta` (Unity's approach), or import into separate source files. Decide early — it affects the scanner, database, Content Browser (expandable tiles) and `.meta` format.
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
- **Blending:** crossfades between clips first; then a 1D blend space for locomotion (idle → walk → run by speed from the Phase 28 controller). A full state machine and animation graph are later phases.
- **Hack-and-slash needs:** animation events / notifies at frame times (hit windows, footsteps, VFX) delivered to game code; root motion for attacks (decide: extract on import, apply through the character controller). Attaching an entity to a joint (weapon in hand) — socket transforms.
- **Editor:** play / scrub a clip on the selected entity in Edit mode, show the skeleton with debug draw, an animation preview in the Content Browser (reuses Phase 26's preview viewport).
- Hot reload of game code mustn't reset animation state (animation state lives in components → already handled by Phase 17's snapshot).

**Milestone:** the Phase 28 character is a skinned glTF model that blends idle/walk/run with speed and plays an attack clip whose hit frame fires an event in `game.dll`; a sword entity follows the hand joint.

---

## Phase 32 — Prefabs & Entity UUIDs *(suggested)*

**Goal:** reusable entity templates (`.noxprefab` assets) — essential for a hack-and-slash with many enemy types and pickups. Placed instances keep a link to the prefab; edits to the prefab propagate; per-instance overrides are kept.

**Design questions to settle:**
- **Entity UUIDs** (deferred since Phase 13): stable IDs per entity in scenes and prefabs, needed to match instance overrides to prefab entities. If Phase 20 adopted editor-side entity GUIDs, build on those.
- Override storage: per-field diffs by reflected field name (Phase 17 makes this possible).
- Nested prefabs: later, but don't design them out.
- Spawning from `game.dll` at runtime (`scene->Instantiate(prefabId, transform)`) — enemies, projectiles.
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
| Frustum culling (+ bounds per entity) | Free performance as levels grow; uses mesh bounds already in the renderer | With Phase 23 or 33 |
| Physics triggers, collision events, layers | Hitboxes / hurtboxes, pickups, damage zones | With Phase 28 (queries) or right after |
| Multi-select in the editor | Move/delete several entities; outline already supports it | After Phase 20 |
| Audio components (`nox.AudioSource`, listener on the camera) | `IAudio` exists but nothing in the scene uses it | Any time after 27 |
| Particles / VFX (CPU first) | Hit sparks, slashes, dust — core hack-and-slash feel | After 25 |
| Skybox / sky from the IBL environment | The environment map from Phase 25 doubles as the background | With 25 |
| Cooked binary scenes for `game.exe` | Faster loads, no JSON parser in shipping builds | After 29 |
| Autosave + crash recovery of unsaved scenes | The crash handler exists; pair it with an autosave file | With 21 |
| Asset reference counting and unloading | Memory stays bounded when switching scenes | Before levels get large |
| In-game debug console / stats overlay | Tweak values and see FPS in `game.exe` | With 29 |
| Animation state machine / graph | Combat combos, hit reactions, locomotion states | After 31 |
| Navigation mesh + AI (Recast/Detour) | Enemies that chase the player | After 28 |