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
| 1 | [PBR materials](#pbr-materials) | — (in progress) |
| 2 | [HDR environment maps and sky](#hdr-environment-maps-and-sky) | PBR materials |
| 3 | [Material editor (Unreal-style)](#material-editor-unreal-style) | PBR materials |
| 4 | [glTF import](#gltf-import) | PBR materials |
| 5 | [Skeletal animation](#skeletal-animation) | glTF import |
| — | [Prefabs](#prefabs) | — (slot in when needed) |
| — | [Depth prepass](#depth-prepass) | — (slot in when needed; before Shadows or SSAO) |
| — | [Shadows](#shadows) | — (slot in when needed) |

**Why this order:**
- **PBR first:** Lighting is done (see [Lighting](engine_design.md#lighting)), so PBR has the light data, HDR target, tonemap and sRGB textures it builds on. Lights and cameras are visible and clickable in the Scene view ([Billboards and gizmos](engine_design.md#billboards-and-gizmos)).
- **HDR maps right after PBR:** the split-sum path is in place, only the ambient term changes; the material editor's preview then has a real environment to show.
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

## PBR materials

**Goal:** physically based metallic-roughness materials (the glTF model, also used by Unreal and Unity's standard shaders) lit by the existing directional light, point lights and environment. Existing scenes keep loading and look about the same.

| Decision | Choice | Why / rejected |
|---|---|---|
| BRDF | Cook-Torrance: GGX distribution, Smith-GGX height-correlated visibility, Schlick Fresnel; Lambert diffuse weighted by `(1 - F)(1 - metallic)`. F0 = 0.04 for dielectrics, the base colour for metals. Perceptual roughness (squared for alpha), clamped to >= 0.045. | Burley diffuse rejected: costs more, looks almost the same. UE4 / Filament is the reference the glTF samples are tuned for. |
| Units | Unchanged: `colour x intensity` is what a surface facing the light receives, Lambert without 1/pi. The specular term is multiplied by pi to match, so lights and exposure don't change. | Physical units (lux, candela) rejected for now: every scene would need retuning. |
| Parameters | Base colour (texture x factor); metallic-roughness (glTF packing: G roughness, B metallic) x two factors; normal map + strength; occlusion (R) + strength; emissive (texture x colour x intensity); alpha mode Opaque / Mask + cutoff. An ORM texture goes in both the occlusion and the metallic-roughness slot. | glTF's layout, so glTF import maps 1:1. Blended alpha later: needs sorting and its own pass. |
| `.noxmat` v2 / `.noxmtl` v2 | JSON gains the fields; the cooked file becomes one fixed record (~128 bytes, 5 texture `AssetID`s + factors). v1 still loads: texture -> base colour texture, tint -> base colour factor, metallic 0, roughness 0.5. The editor writes v2 on the next Save. | No mass rewrite on disk. |
| Texture binding | 5 root descriptor tables (t0-t4), each pointing at the texture's own existing SRV; no per-draw copies. Empty slots get 1x1 defaults: white (base colour, ORM, emissive), flat (0.5, 0.5, 1) for normals. | Bindless rejected for now: needs SM 6.6 and fxc -> DXC. A per-draw descriptor ring rejected: more code for nothing at this scale. |
| Material constants | Folded into `DrawConstants` (b1, 144 -> ~208 bytes), pinned by `gpu_constants.hpp` asserts. | A separate b2 CBV rejected: one more root parameter and allocation per draw. |
| Shader variants | Every slot always sampled; defaults make unused slots do nothing. Two PSOs: Opaque and Masked (`clip()`). | `discard` disables early-Z for the whole PSO, so Masked is separate. Compile-time permutations only if profiling asks. |
| Tangents | `.noxmesh` v4: `Vertex` gains `float tangent[4]` (w = handedness), 36 -> 52 bytes, computed by MikkTSpace in the cooker. | Shader-derivative tangents rejected: baked normal maps assume MikkTSpace. |
| Normal-map convention | +Y (OpenGL / glTF); a texture's `.meta` `"flipGreen": true` for DirectX-style maps, flipped by the cooker. | Per-material flip rejected: it's a property of the image. |
| Texture usage | `.meta` `"usage": "color" \| "data" \| "normal"` replaces `"srgb"` (old `"srgb"` still read as color / data). color: sRGB view, mips averaged in linear space. data: linear. normal: linear, mips renormalised. | One setting so colour space and mip filtering can't disagree. |
| Mipmaps | Full chain built by the cooker (2x2 box), `.noxtex` v4 (mip count in `reserved[0]`, every level after the header), `UploadTexture` takes the mips, 8x anisotropic wrap sampler. | Cooker-side keeps the runtime a straight copy. BC7 / BC5 compression: backlog. |
| Ambient specular | The existing sky / ground hemisphere sampled along the reflection vector, weighted by Karis' analytic split-sum (`EnvBRDFApprox`). | Full IBL (HDR environment maps) is its own item, [HDR environment maps and sky](#hdr-environment-maps-and-sky). |
| View modes | Base Colour (replaces Unlit), Roughness, Metallic, Ambient Occlusion; Normals shows the mapped normal. | |
| Editing | Materials panel: every field in plain groups, drag-and-drop on each texture slot, all through `EditorCommands`. `nox.Material`'s `tintOverride` keeps multiplying the base colour. | The Unreal-style editor with a preview is the next item. |

### Steps

Each step leaves a working editor and a green `nox_game.exe` smoke test.

1. **Texture pipeline.** `usage` and `flipGreen` in `.meta`, cooker mips, `.noxtex` v4, `UploadTexture` with mips, anisotropic sampler.
   *Tests:* mip count and sizes for non-power-of-two images; sRGB averaging differs from linear; normal-map mips stay unit length; old `"srgb"` metas still read; v3 is recooked.
2. **Tangents.** MikkTSpace in the cooker, `.noxmesh` v4, 52-byte `Vertex`, input layout.
   *Tests:* a quad's tangent follows +U; mirrored UVs give w = -1; tangents unit length and perpendicular to the normal; v3 recooked.
3. **Materials v2 (data only).** `.noxmat` / `.noxmtl` v2, v1 loading, `MaterialData`, the renderer's `Material`, `RenderSystem` resolving 5 textures, 5 root tables with defaults, Materials panel fields, undo. The image doesn't change yet.
   *Tests:* v1 -> v2; v2 save -> load byte-identical; unknown keys still an error; `Resolve` with missing textures gives defaults; `DrawConstants` asserts.
4. **GGX shading.** New `Brdf()` (HLSL and `lighting_math.hpp`), normal mapping, AO, emissive, view modes.
   *Tests (CPU copy):* F0 0.04 / base colour for metals; no diffuse for metals; no NaN at roughness 0 or N.V 0; a white rough dielectric head-on gives about today's value.
5. **Ambient specular.** Hemisphere + `EnvBRDFApprox`.
   *Tests:* the CPU copy of `EnvBRDFApprox` against reference values; a metal under only ambient isn't black.
6. **Alpha mask.** Masked PSO, routing by alpha mode, cutoff.
   *Tests:* `RecordingRenderer` sees the mode; Opaque never takes the Masked path.
7. **Validation scene.** `game/assets/scenes/pbr_validation.noxscene`: 5 x 5 spheres (roughness across, dielectric -> metal down) plus one normal-mapped textured mesh; the 25 materials generated once by a `tools/` script and committed.

**Done when:** the sphere grid looks right next to the glTF sample viewer's spheres, metals aren't black, an existing scene loads and looks about the same, and `nox_game.exe` renders the validation scene.

---

## HDR environment maps and sky

**Goal:** real image-based lighting and a visible sky from one HDR image, replacing the hemisphere ambient where a scene has one.

**Design questions to settle:** an Environment asset (`.hdr` source via stb_image, cooked to a cubemap: prefiltered specular mips + irradiance as SH9 or a small cube); a BRDF LUT (generated once, or baked into the shader as a fit); `nox.Environment` gains an environment-map field (none = the hemisphere, as now); the skybox pass drawn behind the scene; cook-time cost and cache. Uses the PBR item's split-sum path, so only the ambient term changes.

**Done when:** a metal sphere reflects the sky image at every roughness, the sky shows behind the scene in both views and `nox_game.exe`, and scenes without an environment map look as they did.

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
| Viewport box select, multi-entity Inspector editing, pivot toggle (centre / primary) | Rounds off [Selection](engine_design.md#selection) | Any time |