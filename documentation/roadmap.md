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

## Next up

| | What | Needs first |
|---|---|---|
| 1 | [Multi-select](#multi-select) | — (in progress) |
| 2 | [PBR materials](#pbr-materials) | — |
| 3 | [Material editor (Unreal-style)](#material-editor-unreal-style) | PBR materials |
| 4 | [glTF import](#gltf-import) | PBR materials |
| 5 | [Skeletal animation](#skeletal-animation) | glTF import |
| — | [Prefabs](#prefabs) | — (slot in when needed) |
| — | [Depth prepass](#depth-prepass) | — (slot in when needed; before Shadows or SSAO) |
| — | [Shadows](#shadows) | — (slot in when needed) |

**Why this order:**
- **Multi-select first:** a small editor item picked up before PBR; the outline, the composite undo command and the billboards already handle several entities.
- **PBR next:** Lighting is done (see [Lighting](engine_design.md#lighting)), so PBR has the light data, HDR target, tonemap and sRGB textures it builds on. Lights and cameras are visible and clickable in the Scene view ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)).
- **The material editor after PBR**, so it's designed around the real parameter set instead of texture + tint.
- **glTF before animation:** animation needs a source format with skins and clips; OBJ has neither.

The rendering line (PBR → Material editor) and the animation line (glTF → Skeletal animation) don't depend on each other. Prefabs and Shadows can slot in wherever they become the bottleneck.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer would also replace the billboards' screen-rect test ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)).
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Multi-select

**Goal:** select several entities in the Scene Tree and the Scene view, and move, delete or duplicate them together as one undo step.

| Decision | Choice | Why / rejected |
|---|---|---|
| Model | One `Selection` (`editor/src/scene/selection.hpp`, no ImGui) owned by the Scene Tree (`SceneTreePanel::GetSelection`) and shared with the Scene view (`getSelection`) and the Inspector: an ordered list of `EntityID`s plus a **primary** (the last one clicked). It replaces the tree's `m_selected`; `GetSelected()` / `getSelected` now return the primary. | `EntityID`s like today: Play / Stop, opening a scene and undo of a delete already clear or rebuild the selection. UUIDs rejected for now: nothing has to survive those. Owned by the tree rather than `EditorUI`: every existing `SetSelected` call keeps working. |
| Clicks | Click: only that entity. Ctrl+click: toggle it (in the tree and the viewport). Shift+click in the tree: the range between the primary and the clicked row, in visible tree order; in the viewport: add. Ctrl+A: every entity. Escape or a click on empty space: clear (not with Ctrl / Shift held). In the viewport, a Ctrl / Shift click doesn't drill down from the primary: it takes the root (Alt: the hit). | Unity / Unreal conventions. Box select in the viewport is left for later. The tree tracks its own press / release: ImGui's TreeNode ignores clicks with modifiers held. |
| Hierarchy | Operations act on the **top-most** selected entities: a child whose ancestor is also selected moves, deletes and duplicates with its parent, not twice. | |
| Gizmo pivot | The average of the **top-most** selected entities' world positions (a selected child under a selected parent doesn't pull it twice). With one entity selected, that entity — single selection is unchanged. | Primary as pivot rejected: the handle sits on one corner of the group. Bounds centre rejected: needs mesh bounds, which lights and empties don't have. |
| Gizmo orientation | World mode: world axes. Local mode: the primary's rotation. | |
| Gizmo drag | The gizmo edits a virtual pivot transform; its change `newPivot * inverse(oldPivot)` is applied to every top-most entity's world matrix and turned back into local values with `Math::DecomposeTRS`, so the group moves, rotates around the centre and scales away from it. The pivot is fixed when the drag starts (no drift). One drag is one undo step (a composite of `SetComponent`s). | |
| Inspector | Shows the primary, with "N entities selected" above it. | Editing a field on every selected entity at once is left for later. |
| Overlays | The outline covers every selected entity and its children (one `DrawOutline`); every selected billboard uses the selection tint; every selected light / camera shows its gizmo shape. | |
| Commands | Delete, Duplicate and drag-to-reparent in the tree work on the selection, each one undo step (composite). Duplicate selects the copies. Reparenting keeps world transforms (Unity, Unreal); dropping on empty tree space makes roots. Selecting is not an undo step. | Drag-to-reparent is new: the tree had none. |
| Stale entries | Entities that no longer exist are dropped from the selection every frame (`Selection::Prune`); if the primary goes, the last remaining entry becomes primary. | |

### Steps

Each step leaves a working editor.

1. **`Selection` class.** Set / toggle / range / clear / prune, primary, top-most. *(done)*
   *Tests:* toggle and primary, range in tree order, prune of deleted entities, top-most drops descendants, clear.
2. **Wiring.** Tree, Scene view picking and Inspector use the shared `Selection`; Ctrl / Shift clicks; Ctrl+A; the Inspector's count line. Everything that took one entity uses the primary. *(done)*
   *Tests:* picking with modifiers updates the selection; Play / Stop and opening a scene clear it.
3. **Overlays.** Outline, billboard tint and gizmo shapes for every selected entity. *(done)*
   *Tests:* the outline gets every selected entity and child once; selected billboards get the selection tint.
4. **Delete, Duplicate, reparent.** On the top-most selected entities, one undo step each; Duplicate selects the copies; drag rows onto a row (or empty space) to reparent, keeping world transforms.
   *Tests:* one undo restores all, in the original sibling order; a selected parent and child are deleted / duplicated once; undo / redo keep UUIDs; reparent keeps world positions, refuses a drop into its own subtree, and undoes exactly.
5. **Gizmo on the group.** The gizmo at the average of the top-most selected entities; its change applied to every one of them, one undo step per drag.
   *Tests:* the pivot (average, top-most only); the delta maths (move, rotate around the centre, scale away from it); children of a moved parent untouched; one undo step.

**Done when:** a mixed selection can be moved, rotated, deleted, duplicated and undone in one step each, and every view shows the whole selection.

---

## PBR materials

**Goal:** physically based, metallic-roughness materials (the glTF model, also used by Unreal and Unity's standard shaders) lit by the directional and point lights.

**Material parameters (`.noxmat` v2):** base colour (texture + factor), metallic & roughness (packed texture + factors), normal map (+ strength), ambient occlusion, emissive (texture + colour + intensity), plus alpha mode (opaque / masked with cutoff; blended later). v1 files load as base colour + defaults.

**Design questions to settle:**
- **BRDF:** Cook-Torrance with GGX distribution, Smith-GGX geometry, Schlick Fresnel; Lambert diffuse. Energy conservation between diffuse and specular.
- **Tangents for normal mapping:** vertex tangents in `.noxmesh` (format bump) generated in the cooker (MikkTSpace-compatible, so normal maps baked elsewhere look right), or derivatives in the shader as a stopgap.
- **Texture pipeline:** mipmap generation in the cooker (needed — roughness and normal maps alias badly without mips), per-texture import settings in `.meta` (sRGB, normal-map flag, mips, later compression), `.noxtex` version bump. BC compression (BC7 / BC5 for normals) can be a later step.
- **Image-based lighting:** without it, metals look black. Options in increasing cost: constant ambient → hemisphere ambient → environment cubemap with prefiltered specular + irradiance (split-sum with a BRDF LUT). Recommendation to evaluate: at least a prefiltered environment map from one HDR sky, computed at cook/load time.
- **Shader variants:** a material without a normal map shouldn't pay for one — feature flags in the material, a small fixed set of PSOs, or one uber-shader with branches. Decide before the material editor adds more parameters.

**Rough steps:** `.noxmat` v2 + migration → texture mips + import settings → mesh tangents → GGX shading + material constant buffer → IBL → PSO/variant handling → validation scene (a grid of spheres from rough to smooth, dielectric to metal).

**Done when:** the classic roughness × metallic sphere grid renders plausibly under a directional light and an environment, and existing scenes still load with their materials converted.

---

## Material editor (Unreal-style)

**Goal:** the Materials panel becomes a material editor in the spirit of Unreal's Material Instance editor (without the node graph): a live preview viewport on one side, grouped parameter details on the other, a toolbar with Save / Revert / Browse.

**Features to design:**
- **Preview viewport** — its own render view, preview mesh selector (sphere, cube, plane, cylinder, or any mesh asset), orbit camera, preview light / environment toggle, background options.
- **Details panel** — parameter groups (Base Colour, Surface, Normal, Emissive, Advanced) with collapsible headers, texture slots with **thumbnails**, drag-and-drop textures onto slots (already exists for one slot), a reset-to-default arrow per parameter that differs from default (Unreal's yellow arrow).
- **Material instances (consider):** a `.noxmat` can name a *parent* material and override only some parameters — Unreal's Material / Material Instance split. Changing the parent updates every child. Decide whether this belongs here or later.
- **Rendered thumbnails** for materials (and meshes, textures) in the Content Browser — the preview renderer from this item, rendered into a small atlas and cached in `.nox/thumbnails/`. A tile shows its thumbnail when one exists and the `EditorIcons` glyph otherwise.
- Several material editor windows open at once (one per material, as in Unreal), each with its own dirty `*`.
- All edits through `EditorCommands`; the material dirty-tracking and save rules stay as they are.

**Done when:** opening a material shows a lit, rotatable preview that updates live while dragging any parameter, and Content Browser tiles show rendered thumbnails.

---

## glTF import

**Goal:** import `.gltf` / `.glb` alongside `.obj`. OBJ has no skeletons, skins, animations, tangents or PBR materials, so skeletal animation needs a richer source format; glTF is the open standard, exported by Blender and most DCC tools, and its material model *is* the PBR one.

**Design questions to settle:**
- Parser: a small, permissively licensed glTF loader from vcpkg (e.g. cgltf) inside `engine.cooker.objects`, like stb.
- **One source file, several assets.** A `.glb` can hold meshes, materials, textures, a skeleton and animation clips. The current model is one source → one UUID. Options: sub-asset UUIDs stored in the source's `.meta` (Unity's approach), or import into separate source files. Decide early — it affects the scanner, database, Content Browser (expandable tiles), `.meta` format and `--package`.
- Import settings in `.meta`: scale, up-axis, which parts to import, material generation (create `.noxmat` files or not).
- Static meshes first (multiple primitives → submeshes), then materials, then (with skeletal animation) skins and clips.

**Done when:** a `.glb` dropped into the Content Browser produces a mesh with correct tangents and, optionally, PBR materials that look like they do in Blender.

---

## Skeletal animation

**Goal:** animated characters: skinned meshes, animation clips, playback and blending, driven by gameplay.

**Design questions to settle:**
- **Asset types:** `Skeleton` (joint hierarchy, inverse bind poses), skinned `Mesh` (joint indices + weights per vertex, format bump), `AnimationClip` (per-joint T/R/S keys, sampled or keyframed). Cooked binary formats like `.noxmesh`.
- **Runtime:** sampling (lerp positions/scales, slerp/nlerp rotations), local → model-space pose, skinning matrices; **GPU skinning** in the vertex shader from a per-draw joint-matrix structured buffer (a compute pre-skin pass is the alternative when several passes reuse the result — shadows, outline).
- **Components:** `nox.SkinnedMesh` (mesh, skeleton), `nox.Animator` (current clip, time, speed, loop). Animation update runs before rendering; skinned bounds for picking/culling.
- **Blending:** crossfades between clips first; then a 1D blend space for locomotion (idle → walk → run by speed from the character controller). A full state machine and animation graph come later.
- **Hack-and-slash needs:** animation events / notifies at frame times (hit windows, footsteps, VFX) delivered to game code; root motion for attacks (decide: extract on import, apply through the character controller). Attaching an entity to a joint (weapon in hand) — socket transforms.
- **Editor:** play / scrub a clip on the selected entity in Edit mode, show the skeleton with debug draw, an animation preview in the Content Browser (reuses the material editor's preview viewport).
- Hot reload of game code mustn't reset animation state (animation state lives in components, so the hot-reload component snapshot already covers it).

**Done when:** the [character](engine_design.md#character-controller-noxcharactercontroller) is a skinned glTF model that blends idle/walk/run with speed and plays an attack clip whose hit frame fires an event in `game.dll`, and a sword entity follows the hand joint.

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

## Depth prepass

**Goal:** split the scene pass into a depth-only pass and a shading pass, so every visible pixel is shaded once and lighting gets its own GPU time.

**Why:** in forward shading the light loop runs for every pixel of every mesh, including ones later covered by something closer (overdraw), and lighting can't be timed apart from the rest of the scene pass. A depth prepass fixes both, and it's the usual first step for shadows (same depth-only pipeline), SSAO and clustered forward.

**Design questions to settle:**
- **Pipelines:** a depth-only PSO (vertex shader only, no pixel shader, no colour target), then the mesh PSO with depth test `EQUAL` and depth write off. The vertex shaders must give bit-identical depth (reuse `VSMain`, like the outline mask).
- **Cost vs. gain:** an extra pass over the geometry. Measure with the Performance panel on a dense scene (the character test) before and after; keep it switchable (a project or user setting) until it is clearly a win.
- **Alpha-tested materials** (later, with PBR's masked mode) need the texture in the prepass too.
- **Timing:** new passes "Depth prepass" and "Shading" in `RenderPass`; Shading is then almost all lighting.

**Done when:** the Performance panel shows Depth prepass and Shading separately, the image is identical with the prepass on and off, and `nox_game.exe` renders the same.

---

## Shadows

**Goal:** shadows from the directional light (and later point lights), which matter a lot for reading depth in third-person combat.

**Design questions to settle:** single shadow map fitted to the camera frustum first, then cascaded shadow maps (CSM) with stable cascades (no shimmering); PCF filtering; depth bias / normal offset; point-light shadows (cube maps) only for a few lights; shadow settings in project settings; skinned meshes cast shadows (skinning reused in the shadow pass).

**Done when:** the character casts a stable, soft-edged shadow from the sun at all camera distances, without acne or peter-panning.

---

## Backlog

Not scheduled yet; ideas that would help the engine and the hack-and-slash game. Move one into *Next up* when it becomes the bottleneck.

| Item | Why it helps | When it fits |
|---|---|---|
| Physics triggers, collision events, editable layer matrix | Hitboxes / hurtboxes, pickups, damage zones; layers and queries already exist | Before combat |
| Audio components (`nox.AudioSource`, listener on the camera) | `IAudio` exists but nothing in the scene uses it | Any time |
| Particles / VFX (CPU first) | Hit sparks, slashes, dust — core hack-and-slash feel | After PBR |
| Skybox / sky from the IBL environment | The environment map from PBR doubles as the background | With PBR |
| Cooked binary scenes for `nox_game.exe` | Faster loads, no JSON parser in shipping builds | Any time |
| Package only referenced assets | Smaller packaged builds; reference walk by reflection over `AssetID` fields | Any time |
| Editor *Launch Standalone* button | Run the packaged game from the editor | Any time |
| Autosave + crash recovery of unsaved scenes | The crash handler exists; pair it with an autosave file | Any time |
| Asset reference counting and unloading | Memory stays bounded when switching scenes | Before levels get large |
| In-game debug console / stats overlay | Tweak values and see FPS in `nox_game.exe` | Any time; screen-space text can reuse the debug-text pipeline ([Debug text](engine_design.md#debug-text)) |
| Animation state machine / graph | Combat combos, hit reactions, locomotion states | After Skeletal animation |
| Navigation mesh + AI (Recast/Detour) | Enemies that chase the player | Any time |
| CI step for `nox docs` | Fail the build on undocumented public API, like `/analyze` | Any time |
| Remap entity references inside a duplicated subtree | A duplicated camera still follows the original target | With Prefabs |
| Render interpolation for fixed-step bodies and characters | Smooth motion at frame rates above the physics rate | If 60 Hz steps look stuttery |
| Viewport box select, multi-entity Inspector editing, pivot toggle (centre / primary) | Rounds off Multi-select | After Multi-select |