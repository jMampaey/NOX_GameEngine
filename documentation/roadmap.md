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
| 1 | [Editor billboards & light gizmos](#editor-billboards--light-gizmos) | — |
| 2 | [PBR materials](#pbr-materials) | — |
| 3 | [Material editor (Unreal-style)](#material-editor-unreal-style) | PBR materials |
| 4 | [glTF import](#gltf-import) | PBR materials |
| 5 | [Skeletal animation](#skeletal-animation) | glTF import |
| — | [Prefabs](#prefabs) | — (slot in when needed) |
| — | [Depth prepass](#depth-prepass) | — (slot in when needed; before Shadows or SSAO) |
| — | [Shadows](#shadows) | — (slot in when needed) |

**Why this order:**
- **Billboards reuse the editor icons:** they are the same Lucide icons, drawn in the scene ([Editor icons](engine_design.md#editor-icons)).
- **Billboards first:** scenes now have lights with no visible mesh; they need to be seen and clicked in the Scene view. Lighting is done (see [Lighting](engine_design.md#lighting)), so PBR has the light data, HDR target, tonemap and sRGB textures it builds on.
- **The material editor after PBR**, so it's designed around the real parameter set instead of texture + tint.
- **glTF before animation:** animation needs a source format with skins and clips; OBJ has neither.

The rendering line (PBR → Material editor) and the animation line (glTF → Skeletal animation) don't depend on each other. Prefabs and Shadows can slot in wherever they become the bottleneck.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Debug-draw render regression test (`DrawDebugLines` clamping at `MAX_DEBUG_LINE_VERTS`, depth vs. no-depth PSO) — with `RecordingRenderer`.
- [ ] Lighting defaults: the components still start at sun 3, point light 5, ambient 0.5, brighter than looks right with the ACES fit (scenes use sun 1, ambient 0.3). Lower them and update `test_lighting.cpp`.
- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Scene Tree: expand to reveal a picked child.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer also picks billboards for free (see Editor billboards).
- [ ] Doxygen `@todo confirm` items (the generated Todo List page): texture upload rule in `IRenderer` and the loaders, three `IScene` buffer questions, `DropMismatchedComponentTypes` after the hot-reload snapshot.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Editor billboards & light gizmos

**Goal:** every light, camera and other mesh-less entity with a component shows a camera-facing icon in the Scene view that can be clicked to select it; selected lights and cameras show shape gizmos. Nothing of this appears in the Game view or `nox_game.exe`.

### Decisions

| Topic | Decision | Why / rejected |
|---|---|---|
| Who draws | A generic `IRenderer::DrawBillboards(texture, items, count)`: each item is a world position, a size in pixels, a UV rect in the texture and a tint. The renderer knows nothing about editor icons. | ImGui over the image rejected: it can't be depth-tested, so icons would show through walls. |
| Icon texture | The editor rasterises the Lucide glyphs it needs (from the font it already loads) into one RGBA atlas with `stb_truetype` and uploads it as a linear texture. | Reuses the editor's icon set; `lucide.ttf` stays out of the renderer. |
| Drawing | Screen-aligned quads, constant pixel size, at the anchor's depth (like debug text), as an overlay after the tonemap. Two passes: hidden parts first at reduced alpha (depth test `GREATER`), then visible parts at full alpha. | Same "hidden" look as the selection outline. |
| Which entities | No `nox.Mesh`, and at least one component besides Transform. Icon from `EditorIcons::ForEntity` (Camera and lights first). | A plain empty gets no icon, like Unreal. |
| Size | **32 px** at 100% scaling, times the DPI scale (like Unreal). | |
| Picking | Billboards first: the screen rect under the cursor, nearest to the camera wins; then mesh bounds. Hidden categories can't be picked. | GPU ID-buffer picking stays an open item. |
| Gizmos | Through debug draw, Scene view only: directional light = arrow along its direction; point light = range sphere (wireframe); camera = frustum at its FOV, cut off at a few metres. Shown for the **selected** entity; a setting "always show light ranges" (off by default) shows every light's gizmo. | |
| Settings | `EditorBillboardSettings` (user): size (32), hidden alpha (0.35), show lights / cameras / other, always show light ranges (off). A **Show** dropdown in the Scene view toolbar for the categories. | Persistent settings are one struct + `NOX_SETTINGS`. |

### Steps

Each step leaves a working editor and a green `nox_game.exe --frames 120`.

1. **Renderer: `DrawBillboards`.** PSOs, per-frame instance buffer and budget (like debug text); `RecordingRenderer` records the calls. A new overlay pass in the GPU timing.
   *Tests:* quad layout in pixels (pure CPU), budget clamping, calls recorded.
2. **Icon atlas.** The editor bakes one cell per icon a component uses.
   *Tests:* every engine component's icon has a cell; UV rects in range.
3. **Collecting billboards.** `Billboards::Collect(scene, settings)` → entity, world position, icon; the Scene view draws them.
   *Tests:* which entities qualify, category filters, children at their world position.
4. **Picking.** Billboards before meshes.
   *Tests:* rect hits, nearest wins, a billboard beats the mesh behind it, hidden categories not picked.
5. **Gizmos.** Arrow, range sphere and frustum for the selection, plus "always show light ranges".
   *Tests:* shape parameters from the components (sphere radius = range, arrow direction = light direction).
6. **Show menu + settings.**
   *Tests:* settings round-trip; the Game view and the runtime never draw billboards.

**Done when:** every light and camera is visible and clickable in the Scene view; a selected point light shows its range; the Game view and `nox_game.exe` look exactly as before.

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
| Frustum culling (+ bounds per entity) | Free performance as levels grow; uses mesh bounds already in the renderer | With Lighting or Shadows |
| Physics triggers, collision events, editable layer matrix | Hitboxes / hurtboxes, pickups, damage zones; layers and queries already exist | Before combat |
| Multi-select in the editor | Move/delete several entities; outline already supports it | Any time |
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
| Separate pitch speed for the follow camera's stick look | `stickSpeed` turns up / down as fast as left / right | Small, any time |
| Remap entity references inside a duplicated subtree | A duplicated camera still follows the original target | With Prefabs |
| Render interpolation for fixed-step bodies and characters | Smooth motion at frame rates above the physics rate | If 60 Hz steps look stuttery |