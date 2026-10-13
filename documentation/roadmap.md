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
| 1 | [Debug labels in the 3D view](#debug-labels-in-the-3d-view) | — |
| 2 | [Lighting: directional & point](#lighting-directional--point) | — |
| 3 | [Editor billboards & light gizmos](#editor-billboards--light-gizmos) | Lighting |
| 4 | [PBR materials](#pbr-materials) | Lighting |
| 5 | [Material editor (Unreal-style)](#material-editor-unreal-style) | PBR materials |
| 6 | [glTF import](#gltf-import) | PBR materials |
| 7 | [Skeletal animation](#skeletal-animation) | glTF import |
| — | [Prefabs](#prefabs) | — (slot in when needed) |
| — | [Shadows](#shadows) | Lighting (slot in when needed) |

**Why this order:**
- **Debug labels first:** small, and it fixes two real problems now (labels missing in `nox_game.exe --debug-draw`, labels drawn through walls). Its text pipeline is also what an in-game stats overlay (backlog) would build on.
- **Billboards reuse the editor icons:** they are the same Lucide icons, drawn in the scene ([Editor icons](engine_design.md#editor-icons)).
- **Lighting before billboards and PBR:** lights are the main thing billboards exist for, and PBR needs light data to shade with. Lighting also brings the renderer groundwork (constant buffers, HDR target, tonemap, sRGB) that PBR relies on.
- **The material editor after PBR**, so it's designed around the real parameter set instead of texture + tint.
- **glTF before animation:** animation needs a source format with skins and clips; OBJ has neither.

The rendering line (Lighting → PBR → Material editor) and the animation line (glTF → Skeletal animation) don't depend on each other. Prefabs and Shadows can slot in wherever they become the bottleneck.

---

## Small open items

Pick these up between larger items, or fold them into the item noted.

- [ ] Debug-draw render regression test (`DrawDebugLines` clamping at `MAX_DEBUG_LINE_VERTS`, depth vs. no-depth PSO) — with `RecordingRenderer`.
- [ ] Per-pass GPU timing → with **Lighting** (the frame gets several passes there).
- [ ] Toasts for a duplicate component name / hash collision and for unknown components in a loaded scene. Needs a way for `RegisterAllComponents` errors inside `game.dll` to reach the editor — e.g. a result list the editor reads after `LoadGame`.
- [ ] Scene Tree: expand to reveal a picked child.
- [ ] Ray-vs-triangle or GPU ID-buffer picking for overlapping / hollow meshes — useful once levels get dense; an ID buffer also picks billboards for free (see Editor billboards).
- [ ] Doxygen `@todo confirm` items (the generated Todo List page): texture upload rule in `IRenderer` and the loaders, three `IScene` buffer questions, `DropMismatchedComponentTypes` after the hot-reload snapshot.
- *Known limit, no action:* gizmo on a child of a rotated, non-uniformly scaled parent loses shear. `PhysicsModule::Shutdown` global state (revisit only for a "restart simulation" feature).

---

## Debug labels in the 3D view

**Goal:** `IDebugDraw::DrawLabel` text is rendered by the engine, inside each view, like every other debug shape. Labels then show up in `nox_game.exe --debug-draw`, and a label with `depthTest = true` is hidden behind meshes.

**Today:** `engine.debugdraw` only collects labels. The editor draws them afterwards as ImGui text over the view image (`PanelUtils::DrawDebugLabels`), so the runtime (no ImGui) never shows them, and they can't be depth-tested because ImGui draws after the 3D image is finished. `DebugDrawOptions::depthTest` is documented as ignored for labels.

### Decisions (proposed)

**1. Textured glyph quads in the renderer (option B).** A font atlas baked once with `stb_truetype` (stb is already a dependency) and one new draw call. Chosen over stroke-font text through `DrawDebugLines` (option A): it reads like the current editor labels (filled glyphs, drop shadow), and the same pipeline can later draw an in-game stats overlay.

**2. The font is a runtime file.** A permissively licensed monospace TTF (**JetBrains Mono Regular**, OFL), monospace so numbers in debug readouts (the movement lab) don't jitter. It lives in `engine/renderer/resources/` with its licence, is copied next to `engine.renderer.dll` like the shader, found by absolute path from the DLL, and **packaged** with `nox_game.exe` (unlike the editor's icon font). Missing font: one warning, labels are skipped, nothing else changes.

**3. Atlas.** ASCII 32–126 baked into one R8 texture at Init, at `16 px × text scale`, with the glyph metrics (UVs, offsets, advance) kept in the renderer. Characters outside the range draw as `?`. The atlas SRV takes a reserved slot in the texture heap.

**4. API.** One new `IRenderer` call, between `BeginView` / `EndView` like `DrawDebugLines`:
```cpp
void DrawDebugText(const vec3& anchor, const char* text, const vec3& color, bool depthTest);
```
- The text is centred on the anchor's screen position, at a **constant pixel size** at any distance (like the outline width).
- `void SetDebugTextScale(float scale)` (outside a frame, rebakes the atlas): the editor passes its DPI scale, `nox_game.exe` 1.0. Glyphs are only ever drawn at the size they were baked at, so they stay sharp (the editor-icons rule).
- Budget: a per-frame glyph limit shared by all views (like `MAX_DEBUG_LINE_VERTS`); past it, text is dropped silently.

**5. Rendering.**
- Per glyph, one instance: anchor (world), pixel offset, UV rect, colour. The vertex shader projects the anchor, then adds the glyph's pixel offset in clip space (scaled by `w` and the view size), so every pixel of a label has the **anchor's depth**: the whole label is hidden or shown by what lies between the camera and its anchor, never half-cut by a nearby surface. A small bias towards the camera keeps a label anchored on a surface from z-fighting with it.
- A 1 px black drop shadow (each glyph drawn twice), matching today's editor labels.
- Two PSOs, like debug lines: depth off, and depth test without depth write. Alpha-blended, drawn after debug lines.
- Instances go into a persistently mapped UPLOAD buffer per frame in flight, like the debug-line buffer.

**6. Debug draw.** `DrawLabel` stores `options.depthTest`; `Draw()` passes each visible label to `DrawDebugText` with `depthTest && !customXRay` (X-ray shows them through walls, as for shapes). The `labels` and `enabled` toggles work as now. `GetLabels()` stays for tools but nothing needs it for drawing.

**7. Default depth.** `depthTest` stays `false` by default for labels, as for every other shape, so nothing changes until a call asks for it. Labels that belong to an object (the movement lab's readouts) pass `.depthTest = true`. *(To confirm.)*

**8. Editor.** `PanelUtils::DrawDebugLabels` and its calls in the Scene and Game views are removed: one rendering path in every host.

### Steps

1. **Font + atlas.** Font and licence in `engine/renderer/resources/`, CMake copy next to the renderer DLL, packaging includes them. Bake the atlas at Init (`SetDebugTextScale` rebakes). Pure layout code (text → glyph quads) in its own file so it is testable without a GPU.
2. **Pipeline + `DrawDebugText`.** Instance buffer, shader, two PSOs, the call, the budget. `RecordingRenderer` records the calls.
3. **Debug draw.** `DrawLabel` honours `depthTest`; `Draw()` emits `DrawDebugText`; interface docs updated (`///`).
4. **Hosts.** Editor: remove the ImGui label path, call `SetDebugTextScale(dpi)`. Runtime: works through `Render()` with no change.
5. **Use it.** Movement lab labels get `.depthTest = true`.
6. **Merge into `engine_design.md`** (Rendering: debug text; Debug drawing; Packaging) and remove this item.

### Tests

- **Layout (`engine.tests`, no GPU):** glyph count and order; centred on the anchor; advance and line height from the metrics; characters outside 32–126 become `?`; empty text gives nothing; text past `DebugLabel::MAX_TEXT` is truncated; the glyph budget drops whole labels, never half a label.
- **Debug draw (`RecordingRenderer`):** a label becomes one `DrawDebugText` with its text, colour and depth flag; X-ray forces depth off; `labels = false` or `enabled = false` emits none; a timed label is drawn in every view of a frame and ages once.
- **Font loading:** a missing font file is a warning and no crash; labels are then skipped.
- **Runtime smoke:** CI's 120-frame `nox_game.exe` run with `--debug-draw` from the package, so a missing font in the package shows up.

**Done when:** labels show in `nox_game.exe --debug-draw`, look the same as in the editor, and a `depthTest = true` label disappears behind a wall in the Scene view, the Game view and the runtime.

---

## Lighting: directional & point

**Goal:** scenes are lit by real lights. `nox.DirectionalLight` (colour, intensity, direction from the entity's rotation) and `nox.PointLight` (colour, intensity, range), reflected components like any other.

**Renderer groundwork (first, before lights):** the current mesh path uses root constants and a texture × tint pixel shader. Lighting needs:
- **Per-frame constant buffer** (camera, light data) and a **per-draw** buffer, replacing root constants; per-frame ring-buffered upload heaps sized for frames in flight.
- **HDR render target** (`R16G16B16A16_FLOAT`) + a **tonemap pass** (ACES or similar) into the back buffer / view target, with exposure. Lights with physical-ish intensities blow out an 8-bit target. The runtime's `PresentView` path gets the same tonemap.
- **Correct colour spaces:** colour textures sampled as sRGB, data textures (normal/roughness, for PBR) as linear. Needs an sRGB flag in texture `.meta` import settings and cooked format.
- Per-pass GPU timing (open item) — the frame now has several passes.

**Design questions to settle:**
- **Forward vs. deferred.** For directional + a modest number of point lights, plain **forward** shading with a light list in a structured buffer is simplest and handles transparency later. Clustered/tiled forward is the upgrade path if light counts grow. Recommendation to evaluate: forward, max N point lights per frame (e.g. 64), light culling by distance on the CPU.
- **Shading model for now.** Write the light loop so the BRDF is one function — Lambert + Blinn-Phong now, GGX with PBR — so PBR doesn't touch the light code.
- **Ambient.** A scene-level ambient colour (or hemisphere sky/ground colours) so unlit sides aren't black; IBL comes with PBR.
- **Where scene-wide settings live** (ambient, exposure): a `nox.Environment` component on one entity, or scene-level data in `.noxscene` next to `entities`.
- Debug views: unlit, lighting only, normals.

**Rough steps:** CB groundwork + `RecordingRenderer` updates → HDR + tonemap → sRGB import setting → light components + `RenderSystem` collects lights → shader light loop → ambient / environment → debug view modes.

**Done when:** the default scene is lit by a directional light and a few coloured point lights, editable in the Inspector, saved with the scene, identical in the Scene view, the Game view and `nox_game.exe`.

---

## Editor billboards & light gizmos

**Goal:** entities without a visible mesh (lights, cameras, empties with gameplay components) show a camera-facing icon in the Scene view that can be clicked to select them, plus shape gizmos for lights.

**Design questions to settle:**
- **Rendering:** screen-aligned quads using an icon atlas texture (the texture half of the hybrid in [Editor icons](engine_design.md#editor-icons): Lucide glyphs rasterised into a texture, or the font atlas texture itself), constant pixel size (like the outline width), depth-tested with a faded "behind geometry" mode, Scene view only, never in `nox_game.exe`.
- **Which icon:** from component metadata (`r.Icon`), with a priority when an entity has several (light > camera > other): extends `EditorIcons::kMainComponentPriority`.
- **Picking:** test billboard screen rects before mesh bounds, or switch picking to a GPU ID buffer, which handles billboards, meshes and the hollow-mesh case in one go (open item).
- **Light gizmos through debug draw:** directional = arrow along its direction; point = range sphere (wireframe, only when selected or always faint). Camera = frustum.
- User settings: billboard size, show/hide per category (Show menu in the Scene view toolbar, like Unreal's).

**Done when:** every light and camera is visible and clickable in the Scene view; selecting a point light shows its range; nothing of this appears in the Game view or `nox_game.exe`.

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
| In-game debug console / stats overlay | Tweak values and see FPS in `nox_game.exe` | Any time |
| Animation state machine / graph | Combat combos, hit reactions, locomotion states | After Skeletal animation |
| Navigation mesh + AI (Recast/Detour) | Enemies that chase the player | Any time |
| CI step for `nox docs` | Fail the build on undocumented public API, like `/analyze` | Any time |
| Separate pitch speed for the follow camera's stick look | `stickSpeed` turns up / down as fast as left / right | Small, any time |
| Remap entity references inside a duplicated subtree | A duplicated camera still follows the original target | With Prefabs |
| Render interpolation for fixed-step bodies and characters | Smooth motion at frame rates above the physics rate | If 60 Hz steps look stuttery |