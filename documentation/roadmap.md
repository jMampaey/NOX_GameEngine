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
| 1 | [Editor icons](#editor-icons) | — |
| 2 | [Lighting: directional & point](#lighting-directional--point) | — |
| 3 | [Editor billboards & light gizmos](#editor-billboards--light-gizmos) | Editor icons, Lighting |
| 4 | [PBR materials](#pbr-materials) | Lighting |
| 5 | [Material editor (Unreal-style)](#material-editor-unreal-style) | PBR materials |
| 6 | [glTF import](#gltf-import) | PBR materials |
| 7 | [Skeletal animation](#skeletal-animation) | glTF import |
| — | [Prefabs](#prefabs) | — (slot in when needed) |
| — | [Shadows](#shadows) | Lighting (slot in when needed) |

**Why this order:**
- **Icons before billboards:** billboards *are* icons drawn in the scene, and the toolbar, Content Browser and Scene Tree icons come from the same source.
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

## Editor icons

**Goal:** real icons everywhere the editor currently draws ImGui shapes or plain text: Content Browser tiles and drag preview (folder, mesh, texture, material, scene), toolbar buttons (Play/Pause/Stop, Move/Rotate/Scale, World/Local, Content Browser New/Import/back/forward), Scene Tree entity rows (by main component), Inspector component headers, and menu items.

**Today:** `ContentBrowserPanel`'s `DrawTypeIcon()` builds all five type icons from `ImDrawList` shapes; toolbars use text labels and `ImGui::ArrowButton`; `editor_theme.cpp` loads Segoe UI at four sizes with nothing merged in.

### Decisions (agreed)

**1. Hybrid icon source — icon font now, texture atlas later.**
- *Now:* the **Lucide** icon font (ISC licence) merged into ImGui's font atlas. Crisp at any DPI, tints with text/theme colours, no D3D12 texture work, zero extra draw calls.
- *Later:* full-colour textures (rendered thumbnails, billboards in the 3D view) come with the material editor and billboards items; they add an atlas texture next to the font, not instead of it.
- *Why Lucide:* thin consistent outline style that matches the flat Unreal-style theme; covers the engine-specific icons this and later items need (box, image, globe, folder, camera, lightbulb, move-3d, rotate-3d, scale-3d, play/pause/square); permissive licence for a public repo; supported by IconFontCppHeaders (`ICON_LC_*`). Considered: Font Awesome Free (weaker 3D/transform icons, heavier style), Material Symbols (larger font, Google look).

**2. Editor content, not game content.**
- Files: `editor/resources/fonts/lucide.ttf` + `editor/resources/fonts/LICENSE-lucide.txt`.
- A CMake post-build step copies `editor/resources/` next to `nox_editor.exe`. Not UUID assets, not scanned by the asset watcher, never packaged with `nox_game.exe`.
- The font path is resolved relative to the executable, not the working directory (asset paths are working-directory relative; editor resources aren't).

**3. Two icon fonts for two sizes.**
- **Inline icons** (buttons, menus, tree rows, headers): Lucide merged into the default 16 px × DPI font (`MergeMode = true`, `GlyphMinAdvanceX` so icons align in columns, a small `GlyphOffset.y` to sit on the text baseline). `ImGui::Button(ICON_PLAY " Play")` just works.
- **Large icons** (Content Browser tiles up to `kMaxTileSize` = 160 px, drag preview): a separate Lucide-only font baked at 96 px × DPI, drawn with `ImDrawList::AddText(font, size, ...)` at the tile size. Glyphs are scaled down from 96 px, never up past it.
- If the vcpkg baseline's ImGui is ≥ 1.92 (dynamic font sizes), the large font is dropped and the inline font is drawn at any size — check the installed version before implementing step 2 and pick one path.
- Glyph ranges: only the codepoints `EditorIcons` uses, not the whole font, to keep the atlas small.
- Missing font file: icons fall back to the current behaviour (text labels / no glyph) with one log warning — the editor still starts.

**4. Semantic icon API — panels never use raw codepoints.**
- `editor/src/app/icons_lucide.hpp` — generated codepoint `#define`s (IconFontCppHeaders), never hand-edited.
- `editor/src/app/editor_icons.hpp/.cpp`, namespace `nox::editor`:
    - Named constants for fixed UI icons: `EditorIcons::Play`, `Pause`, `Stop`, `Move`, `Rotate`, `Scale`, `World`, `Local`, `Add`, `Import`, `Back`, `Forward`, `ChevronRight`, `Entity` (default), …
    - `const char* EditorIcons::ForAssetKind(BrowserItemKind)`
    - `const char* EditorIcons::ByName(std::string_view)` — `"lightbulb"` → glyph, unknown → `nullptr`.
    - `const char* EditorIcons::ForComponent(const ComponentInfo&)` — the component's icon name through `ByName`, else the default.
    - `ImFont* EditorIcons::LargeFont()` (nullptr on the dynamic-size path).
- Swapping icon sets later means changing `editor_icons.cpp` and the generated header only.

**5. Per-type colours from the theme.**
Glyphs are single-colour, so the Content Browser tints by kind using existing theme colours (folder = accent, others = text / text-disabled), keeping the "palette change reaches them" rule. No new hard-coded colours.

**6. Component icons through reflection.**
- The component registration builder gets `.Icon("lightbulb")` — an **icon name string**, not a codepoint, so `game.dll` and engine components don't include an editor header.
- Stored as a `const char*` (string literal) in the component's reflection info; empty = default icon. Inert in `nox_game.exe` (no icon code runs there, just one pointer per type).
- Engine components get icons in the same change (Transform, Mesh, Material, Rigidbody, Camera, CharacterController, ThirdPersonCamera, …).
- **Scene Tree row icon:** the entity's *main* component = the first registered component it has that declares an icon, by a fixed priority list (Camera > CharacterController > Mesh > Rigidbody > others); none → `EditorIcons::Entity`. The priority lives in `editor_icons.cpp` — later items (lights) add to it.

**7. DPI.**
Icons are part of `LoadFonts(dpiScale)`, so they scale with `GetDpiScale()` and are rebuilt wherever fonts are rebuilt on a DPI change.

### Steps

Each step leaves a working editor.

1. **Resources + loading.** Add `lucide.ttf` + licence to `editor/resources/fonts/`, CMake copy step, generated `icons_lucide.hpp`. Merge into the default font, add the large icon font, glyph ranges, missing-file fallback. *Check:* editor starts with and without the font file.
2. **`EditorIcons`.** Named constants, `ForAssetKind`, `ByName`, `LargeFont`. Unit tests (below).
3. **Content Browser.** Replace `DrawTypeIcon()`'s shape code with large-font glyphs (tiles, rename tile, drag preview); toolbar `+ New` / `Import...` and back/forward get icons; breadcrumb chevrons use `ChevronRight`.
4. **Reflection `.Icon()`.** Builder method + storage, icons on every engine component, `ForComponent`. Tests (below). Documented with `///` in `shared/include`.
5. **Scene Tree + Inspector.** Main-component icon per entity row; icon in each component header.
6. **Toolbar + menus.** Play/Pause/Stop, gizmo mode, World/Local; icons on the main menu items that have an obvious one (Save, Open, Undo, Redo, Settings). Tooltips keep the text + shortcut.
7. **Game component check.** Add `.Icon("heart")` to `game/src/components/health.hpp`; it shows in the Scene Tree and Inspector with no editor change.
8. **Merge into `engine_design.md`** (Editor UI section: icon source, `EditorIcons`, `.Icon()` rule) and remove this item.

### Tests (`engine.tests`)

- Every `BrowserItemKind` value maps to a non-null icon (catches a new kind added without an icon).
- `EditorIcons::ByName` returns non-null for every name used by engine components, and `nullptr` for an unknown name.
- `ForComponent` falls back to the default icon for an empty and for an unknown icon name.
- `.Icon()` metadata round-trips through the component registry (set in the builder, read back from the registered info), for an engine and a test-only component.
- Main-component selection: an entity with Mesh + Camera picks Camera; one with no icon-declaring component gets the default.
- No font/ImGui context needed for any of these — the mapping is plain data, the font loading is checked by starting the editor.

**Done when:** no hand-drawn placeholder icons are left, `DrawTypeIcon()`'s shape code is gone, and a game component with `.Icon(...)` shows its icon in the Scene Tree and Inspector without editor changes.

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
- **Rendering:** screen-aligned quads using an icon atlas texture (the texture half of the hybrid from Editor icons — Lucide glyphs rasterised into a texture, or the font atlas texture itself), constant pixel size (like the outline width), depth-tested with a faded "behind geometry" mode, Scene view only, never in `nox_game.exe`.
- **Which icon:** from component metadata (`.Icon`), with a priority when an entity has several (light > camera > other) — extends the Scene Tree's main-component priority.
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