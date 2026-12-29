# Nox Engine — Design

A DLL-based, modular 3D game engine with a full editor, built for a hack & slash game.

This document describes **how the engine works and why**, organised by system. It
describes the engine as it is now; planned work lives in [`roadmap.md`](roadmap.md).
API details (every method and parameter) are in the Doxygen docs (`nox docs`).
Build, run and setup commands are in [`command_cheat_sheet.md`](command_cheat_sheet.md).

When a roadmap item is finished, its lasting design decisions are merged into the
matching section here and the item is removed from the roadmap.

---

## Contents

1. [Goals and principles](#1-goals-and-principles)
2. [Architecture](#2-architecture)
3. [Assets](#3-assets)
4. [Scenes and components](#4-scenes-and-components)
5. [Editor](#5-editor)
6. [Gameplay systems](#6-gameplay-systems)
7. [Rendering](#7-rendering)
8. [Runtime and packaging](#8-runtime-and-packaging)
9. [Testing, CI and conventions](#9-testing-ci-and-conventions)

---

## 1. Goals and principles

Nox is an engine for one game, a third-person hack & slash, with an editor
in the spirit of Unreal, Unity and Godot. It's also a learning project: every
system is built to be understood, not just to work.

These principles run through every system:

| Principle | What it means in practice |
|---|---|
| **Modules talk through interfaces** | Every subsystem is a DLL behind a pure abstract interface. Concrete types never cross a DLL boundary. |
| **Data, not code** | Scenes, materials, settings and input bindings are files. Game code adds behaviour; it doesn't build the world. |
| **Stable IDs on disk, handles at runtime** | Files store UUIDs (`AssetID`, `EntityUUID`). Runtime handles (`MeshHandle`, `EntityID`, ...) are never written anywhere. |
| **One writer per resource** | The asset source tree is changed by one thread only (the asset watcher). Shared state is drained on the main thread, never locked across a dispatch. |
| **All-or-nothing loading** | Files are parsed and validated completely before any live state changes. A broken file never leaves half a scene. |
| **The engine runs without the editor** | `nox_game.exe` plays the game from a package with no editor code. Anything the runtime needs lives outside `editor/`. |
| **Nothing depends on the working directory** | Shaders, cooked assets, settings and editor resources are found by absolute paths derived from the executable or the project. |
| **Every system is tested** | Unit tests for behaviour, soak tests for lifetime (thousands of cycles, handle counts). A system isn't done without tests. |

---

## 2. Architecture

### Modules

```
editor.exe / nox_game.exe          (host)
    │
    ├── engine.platform.dll        window, raw OS input (Win32)
    ├── engine.input.dll           actions, bindings, contexts, gamepad (XInput)
    ├── engine.renderer.dll        Direct3D 12: views, meshes, textures, environment maps, debug lines
    ├── engine.scene.dll           entities, hierarchy, components (EnTT)
    ├── engine.physics.dll         rigid bodies, queries, characters (Jolt)
    ├── engine.audio.dll           playback, 3D sound (miniaudio)
    ├── engine.debugdraw.dll       debug shapes, labels, collider overlay (optional)
    ├── engine.scripting.dll       game.dll loading and hot reload (editor only)
    │
    └── game.dll                   gameplay code, hot-reloadable
```

Each module implements one interface (`IPlatform`, `IInput`, `IRenderer`, `IScene`,
`IPhysics`, `IAudio`, `IDebugDraw`, `IScripting`, `IGameModule`), all derived from
`IModule`. The host loads each DLL at runtime with `ScopedModule<T>` and only ever
holds an interface pointer.

**Libraries that aren't DLLs.** Some code is linked statically, as CMake OBJECT
libraries, because a DLL boundary would add cost without benefit:

| Library | Contents | Linked by |
|---|---|---|
| `engine.core.objects` | Allocators, ECS registry, event bus, asset IDs, file helpers, mesh / texture / material / environment registries and loaders | Everything, including `game.dll` |
| `engine.systems.objects` | Scene serializer, reflected JSON, settings, render system, physics sync, play session, engine host, project settings, input bindings | Editor, tests, `nox_game.exe`; **never `game.dll`** |
| `engine.cooker.objects` | Cooker, OBJ and glTF (cgltf) parsers, model import, environment cook, asset scanner, `.meta` files, texture mips, mesh tangents (MikkTSpace), packaging | Cooker, editor, tests |
| `engine.interfaces` | Header-only: everything in `shared/include` | Everything |

`engine.systems.objects` is kept out of `game.dll` on purpose: an OBJECT library puts
all its object files into every target that links it, and nlohmann-json (used by the
serializer and settings) must not end up in the hot-reloaded DLL.

**`shared/include`** is grouped by purpose: `core/`, `interfaces/`, `reflection/`,
`assets/`, `resources/`, `events/`, `systems/`, `settings/`. Every folder is on the
include path and headers are included by file name only (`#include "i_scene.hpp"`),
so moving a header between folders never touches an include. File names must stay
unique within `shared/include` (and within `editor/src`, which works the same way).
Only headers that are genuinely shared between modules belong here; editor-only
headers stay in `editor/src`.

### DLL boundary rules

These are non-negotiable, for ABI stability and safe hot reload:

1. **No STL types across a boundary.** Pass raw pointers with a size, PODs, or handles.
2. **No exceptions across a boundary.** Return `bool`, error codes or result structs.
3. **One factory pair per DLL**, `extern "C"`: `CreateX()` / `DestroyX(X*)`.
4. **Plain data only**: everything that crosses (descriptors, results, events) is a
   POD with fixed-size buffers. Callbacks are plain function pointers plus `void* userData`.

```cpp
extern "C" __declspec(dllexport) IRenderer* CreateRenderer()             { return new D3D12Renderer(); }
extern "C" __declspec(dllexport) void       DestroyRenderer(IRenderer* r) { delete r; }

ScopedModule<IRenderer> module;
module.Load("engine.renderer.dll", "CreateRenderer", "DestroyRenderer");
IRenderer* renderer = module.Create();
```

### Engine host

`EngineHost` owns the module DLLs and the engine-owned systems (event bus, the asset
registries, the component registry). Every host executable uses it, so startup
and shutdown order exist in one place.

- **Startup:** platform and window, input, renderer, scene (registers the engine
  components), physics, audio, optional debug draw, optional scripting.
- **Shutdown, in three stages**, so a host can do work in between (the editor stops
  its asset watcher before the GPU is drained):
  1. `ShutdownGame`: scripting, and with it `game.dll`, first, while every module it
     may use is alive. Checks that no game component outlived `game.dll`.
  2. `ReleaseAssets`: the registries' GPU resources and debug draw, while the
     renderer is alive.
  3. `ShutdownModules`: drain the GPU, then audio, physics, scene, renderer, input,
     platform.

**Rule:** anything that holds GPU resources is released before the renderer shuts
down. Every stage is safe to call twice and after a failed start.

### Game module and `GameContext`

`game.dll` implements `IGameModule` and receives a `GameContext` in `Init`: pointers
to the scene, physics, audio, renderer, input, event bus, registries, component
registry and (optional) debug draw. Every pointer stays valid from `Init` until
`Shutdown` returns. Hosts check the context with `FirstMissing()` before handing it
over, so a missing pointer fails at startup, not as a crash in game code.

### Frame order

```
PollEvents                      platform: window messages, input events
UpdateInput                     input: one snapshot per frame
FlushAssets                     registries: pending loads and reloads (meshes → materials → textures,
                                then the scene's environment map, then skeletons and clips)
BeginFrame
  PlaySession::Tick (playing)   fixed physics steps, then game Update once, then the animation
                                update, then follow cameras (Edit mode: the animation preview)
  views                         per view: camera, RenderSystem::Draw, outline, debug draw
  (editor) ImGui
  PresentView (nox_game.exe)
EndFrame
```

### Threading

Everything runs on the main thread except two worker threads:

- the **asset watcher**, which scans, cooks and carries out file operations;
- the **scripting file watcher**, which notices a rebuilt `game.dll`.

Workers never call into shared state directly. They queue events, and the main
thread drains the queue at a fixed point in the frame. `EventBus`, the registries,
the scene and ImGui are main-thread only. No lock is ever held while dispatching.

### Hot reload of `game.dll`

1. The new `game.dll` is copied and loaded first (staging). If that fails, for
   example because the linker is still writing, the running game keeps running and
   staging is retried.
2. Before the old DLL goes: its game components are snapshotted to JSON by field
   name, it saves its `StateBlob`, it shuts down, its component registrations are
   removed (`UnregisterAllOwnedBy(Game)`), and it's unloaded.
3. The new game starts, registers its components, gets the state back, and the
   component snapshot is restored by field name. Fields that disappeared are
   skipped. Components the new build doesn't know are kept as unresolved data.

The scene belongs to the host, so a reload never rebuilds the scene; it only swaps
behaviour.

### Plugins

A private tool can control Nox from outside through a plugin: a DLL that isn't part of
this repo. Nox only has the hooks that load one. There are two, because the editor and
the game share `bin` and have different things to offer:

| | Editor plugin | Game plugin |
|---|---|---|
| Header | `i_editor_plugin.hpp` | `i_game_plugin.hpp` |
| Folder next to the exe | `plugins/` | `game_plugins/` |
| Loaded | When the folder is there | Only with `nox_game.exe --plugins` |
| Can use | `IPlayControls`: play, pause, step, stop, and the current mode | `IStatsOverlayControls`: show or hide the [stats overlay](#nox_gameexe), and `LastFrame()`, the newest frame's numbers |
| Host class | `EditorPlugins`, `EditorPlayControls` (`editor/src/plugins/`) | `GamePlugins`, `StatsOverlaySwitch` (`runtime/src/`) |

Both hosts use one template, `PluginLoader` (`plugin_loader.hpp`). A plugin derives from
`IEditorPlugin` or `IGamePlugin` (`Name`, `Start`, `Update`, `Stop`), and exports itself
with `NOX_EDITOR_PLUGIN` or `NOX_GAME_PLUGIN`. The [DLL boundary rules](#dll-boundary-rules)
apply.

| Decision | Choice | Why / rejected |
|---|---|---|
| How a plugin attaches | A DLL that is loaded at startup | A static library behind a CMake option rejected: a local build with the option on would put private code in the engine package. |
| Versions | Each header has its own API version, checked before anything is created | A plugin built against an older header is refused instead of crashing. One shared version would refuse editor plugins after a change for the game. |
| Lifetime | Started last, once everything they use exists, and stopped first in `Shutdown` | |
| `Update` in the editor | Once a frame, after `PollEvents` and before input focus | The whole frame sees the new mode, as when Escape stops Play. |
| `Update` in the game | Every frame, before the check for a minimized window | That check skips the rest of the frame, and would stop the plugin with it. |
| Play while the editor is busy | Ignored while a popup or dialog is open, or a mouse button is held | The toolbar can't be clicked then either. Playing behind "Save changes?" could save the wrong scene. |
| Input after a remote Play | None until the Game view is clicked, if the editor isn't the active window | That is how input focus works, and it keeps the cursor free. |
| Overlay on or off | F3, `--stats` and a plugin change one value | A plugin that shows the state then follows F3 too. |
| Cost without a plugin | The game only measures a frame while a plugin runs or the overlay is on | |

A plugin that doesn't load gives a warning (a toast in the editor, a log line in both),
and the program goes on without it. Packages never contain either folder: they only take
files directly in `bin`. Every addition to what a plugin can use raises that API version,
so both interfaces stay small.

### Logging

`Log::Debug / Info / Warning / Error` (header-only, `std::format` syntax, checked at
compile time) writes tagged lines to stdout. Every module can use it, including
`game.dll`. In the editor, `LogCapture` feeds stdout into the Console panel and uses
the tag to set each line's level.

`LogCapture` (engine.systems) also writes every line, with its time and level, to
`logs/<program>.log` next to the exe. The editor always does, `nox_game.exe` only with
`--log-file`. The file starts empty on every run, is up to date after a crash, and
other programs can read it while Nox runs. A second copy of the same program logs a
warning and goes on without a file. Not in the file: `OutputDebugString`, and output
of modules built with the static CRT.

---

## 3. Assets

### Identity

Every asset has a permanent **`AssetID`**: a UUID, stored in a `.meta` sidecar file
next to the source (`cube.obj` → `cube.obj.meta`) and committed to Git. The editor
generates random version-4 UUIDs; any valid non-zero UUID works (a generator script may derive version-5 ones from
paths, so a re-run produces identical files).

| | `AssetID` | `MeshHandle` / `TextureHandle` |
|---|---|---|
| Lifetime | Forever: survives renames, moves, re-cooks, restarts | One run; changes on every hot reload |
| On disk | Yes: `.meta`, cooked headers, scenes, materials | Never |
| Used for | Referring to an asset | Indexing a GPU resource |

The registries are the bridge: `AssetID` → handle.

**Why a sidecar, not a database file:** the UUID must belong to the source file,
which is what gets renamed and moved. A central database is a constant merge
conflict and can fall out of sync with the folder.

### Source and cooked files

The runtime never reads source files. Sources in `game/assets` are cooked into
binary files named by UUID, in the build's `bin/assets`:

| Asset | Source | Cooked |
|---|---|---|
| Mesh | `.obj` | `<uuid>.noxmesh` (v6): 56-byte header (flags, the skeleton's `AssetID`) + submesh table (index offset, index count, default material `AssetID`) + 52-byte vertices (position, normal, UV, colour, tangent) + indices, then for a skinned mesh one 8-byte `NoxSkinVertex` per vertex; two reads, no parsing. v5 still loads. |
| Model | `.gltf` / `.glb` | No file of its own: one `.noxmesh` / `.noxtex` / `.noxmtl` / `.noxskel` / `.noxanim` per sub-asset ([Models (glTF)](#models-gltf)) |
| Skeleton | A model's skin | `<uuid>.noxskel` (v1): 32-byte header + one 176-byte `NoxJoint` per joint, parents first ([Skeletal animation](#skeletal-animation)) |
| Animation clip | A model's animation | `<uuid>.noxanim` (v1): 88-byte header (the skeleton's `AssetID`, frame rate, duration, bounds) + `NoxAnimNotify[]` + frame-major `NoxJointPose[]` |
| Texture | `.png` / `.jpg` / `.tga` | `<uuid>.noxtex` (v4): 48-byte header (flags, mip count) + RGBA8 pixels, every mip level after the header |
| Environment | `.hdr` (Radiance, equirectangular 2:1) | `<uuid>.noxenv` (v1): 160-byte header (face size, mip count, SH9 irradiance) + `R11G11B10_FLOAT` prefiltered cube, face-major ([Environment maps and sky](#environment-maps-and-sky)) |
| Material | `.noxmat` (JSON, version 2) | `<uuid>.noxmtl` (v2): one fixed 144-byte record |
| Scene | `.noxscene` (JSON) | Not cooked; copied as-is |

- Every cooked header carries a magic number, a version and the asset's `AssetID`.
  Loaders reject a wrong magic, an old version or a different ID, so a stray cooked
  file is never loaded as the wrong asset. (The material loader also still reads a
  v1 record; the scanner re-cooks it anyway.)
- Changing a format means bumping its version; the scanner re-cooks stale files
  automatically.
- Because cooked names depend only on the UUID, **moving or renaming a source needs
  no re-cook**.
- The OBJ importer detects left-handed files and converts them, and flips V for
  D3D's top-left texture origin.
- **Tangents** are computed by the cooker with MikkTSpace (`MeshTangents::Generate`),
  `w` = handedness (bitangent sign; -1 where UVs are mirrored). Normal maps baked in
  other tools assume MikkTSpace, so they look right.
- **Mipmaps:** the cooker builds the full chain (2×2 box filter, odd sizes handled),
  so the runtime upload is a straight copy. Compression (BC7 / BC5) is a backlog item.

**Texture import settings** live in the texture's `.meta`, written in full so they
can be edited:

```json
{ "uuid": "...", "type": "texture", "usage": "color", "flipGreen": false, "metaVersion": 1 }
```

| Setting | Values | Effect |
|---|---|---|
| `usage` | `color` (default) | sRGB: sampled through an `_SRGB` view (the sampler decodes and filters in linear space), mips averaged in linear space. Albedo, emissive, UI art. |
| | `data` | Linear, as stored. Roughness / metallic / occlusion, masks. |
| | `normal` | Linear; every mip level renormalised to unit length. Tangent-space normal maps. |
| `flipGreen` | `false` (default) / `true` | Inverts green while cooking. The engine expects +Y (OpenGL / glTF) normal maps; set it for DirectX-style ones. |

One `usage` setting instead of separate colour-space and filter switches, so they can't
disagree. The older `"srgb": true / false` is still read (as color / data) when there is
no `usage`, and never written. A setting of the wrong type or an unknown value makes the
`.meta` malformed rather than silently meaning the default. Changing a setting recooks
the texture (the `.meta` is newer than the cooked file). Settings are edited in the
Content Browser's *Import Settings…* dialog ([Models (glTF)](#models-gltf)).

**Environment import settings** (the `.hdr`'s `.meta`, `"type": "environment"`):
`faceSize` (a power of two, default 512), `sampleCount` (prefilter samples per texel,
default 256), `clampRadiance` (0 = off; caps very bright texels such as the sun, against
fireflies) and `softenIrradiance` ([Environment maps and sky](#environment-maps-and-sky)).
Edited in the Content Browser's *Import Settings…* dialog (face size as a list of the allowed sizes,
so an invalid one can't be picked); Apply sends `AssetWatcher::RequestEnvironmentSettings`
with an `EnvironmentImportSettings` (`asset_meta.hpp`), which the watcher checks
(`IsValid`) and writes, and the map re-cooks. Unchanged settings write nothing.

**Editor resources are not assets.** The editor's own files (the icon font and its
licence) live in `editor/resources/` and are copied next to the editor exe
(`bin/resources/`) by a post-build step. They have no UUID or `.meta`, the watcher
never sees them, and they are never packaged with `nox_game.exe`.

### Models (glTF)

`.gltf` and `.glb` files are **models**: one source that holds several assets
(meshes, materials, embedded textures, skeletons and animation clips). Skins and
animations are covered in [Skeletal animation](#skeletal-animation).

| Decision | Choice | Why / rejected |
|---|---|---|
| Parser | cgltf (vcpkg, MIT, one C header) in `engine.cooker.objects`, wrapped behind an importer-neutral `ImportedScene` (primitives already in engine space, materials, images). | Another backend (ufbx, assimp for FBX) can be added without touching the cook, scanner or `.meta` code. |
| Sub-assets | `AssetType::Model` is a container. Its parts are listed in the model's `.meta` (`subAssets: [{ key, uuid, type, ... }]`) and get display paths `"<file>\|<key>"`. Keys are `mesh:<name>`, `material:<name>`, `texture:<name>`, `skeleton:<skin>`, `anim:<name>`, falling back to `<kind>#<index>`. | Every part has its own permanent `AssetID`, so scenes reference a mesh, not a file. |
| Nothing next to the source | Only the `.meta` is written next to a model. Embedded textures are cooked straight from the image bytes in the file (`CookTextureFromMemory`), materials straight from the glTF material (`WriteCookedMaterial`). Textures referenced by URI are the tree's own `.png`s. | Generated `<stem>_materials/` and `<stem>_textures/` folders rejected: clutter, and two sources of truth. A model is one file in the tree, as in Unity and Godot. |
| Submeshes | `.noxmesh` v5 has a submesh table; each submesh is drawn on its own with its default material. An entity's `nox.Material` overrides every submesh. OBJ cooks to one submesh without a default material, so older scenes look the same. | Per-slot overrides wait for the material editor or prefabs. |
| Coordinates | glTF is right-handed, +Y up, metres, CCW front faces, UV origin top-left: positions, normals and winding are taken as-is and **V is not flipped** (unlike OBJ). Both are pinned by tests, so a change to the engine's convention fails a test instead of mirroring imports. | |
| Node transforms | The world transform of the first node that uses a mesh is baked into it; a mesh no node uses keeps identity. | Importing nodes as entities waits for prefabs. |
| Materials | baseColor → base colour; metallicRoughness → the same packing, no repack; normal + scale; occlusion + strength; emissive + `KHR_materials_emissive_strength`; MASK + cutoff → Mask. BLEND imports as opaque and double-sided as one-sided, each with a warning, until those features exist. Texture usage comes from the slot (normal → Normal; MR, occlusion → Data; base colour, emissive → Color), so packed ORM textures just work. | The glTF material model *is* the engine's ([Materials](#materials-pbr)). |
| Re-import | The model is the cook unit: one cook writes every sub-asset, and the model needs a cook when any of them is stale. Keys keep their UUIDs, new keys get new ones, and a vanished key is reported Removed (its cooked file stays until *Clean Orphaned Files*). | |

**Model `.meta`** (written by the watcher only):

| Field | Meaning |
|---|---|
| `scale` | Import scale, default 1 |
| `tangents` | `auto` (the file's when every primitive has them, else MikkTSpace) or `generate` (always MikkTSpace) |
| `importMaterials` | Default on. Off keeps the texture and material entries already imported, their UUIDs and the remap; the meshes just get no default materials. |
| `subAssets` | `key`, `uuid`, `type`; textures also `usage` and `flipGreen`; optional `label` |
| `materialRemap` | `[{ key, uuid }]`: submeshes whose default material is that key use the extracted material instead |
| `importVersion` | `kModelImportVersion` (2: skeletons and clips). A lower or missing value makes the scanner re-import the model once, keeping UUIDs; the watcher writes 0 when `importMaterials` changes, to force it. |
| `clips` | `{ "<clip key>": { "notifies": [{ "time", "name" }] } }`: notifies cooked into that clip's `.noxanim` ([Skeletal animation](#skeletal-animation)). Written only for clips that have some. |

There is no up-axis setting: glTF is always Y-up.

**Labels:** the import stores a `label` for parts without a good name (an unnamed
texture becomes `"<material> · <slot>"`). The editor shows it (`AssetDatabase::SubAssetName`);
keys never change.

**Extracted materials:** embedded materials are read-only. *Extract Materials…*
writes one `.noxmat` per material into a folder you pick (default: the model's folder;
names from the materials, `_2` if taken) and records the remap in the same watcher
operation. Re-import never touches extracted files; textures stay embedded. *Use
embedded* removes a remap entry. `AssetDatabase` reads labels and remaps from model
metas at Scan and on Added, Updated and Moved events, and answers `ExtractedFrom(id)`
and `IsExtracted(model, key)`. Neither action is an undo step (like creating a
material). The watcher operations are `AssetFileOp::ExtractMaterials`,
`UseEmbeddedMaterial` and `ImportSettings`.

**In the editor:**
- **Model tiles expand in place** (▸, as in Unity): meshes, materials and textures
  follow the model as smaller tiles on a tinted background. Search finds parts too.
- **Parts belong to their file:** rename, move and delete are disabled on them
  ("Part of crate.glb"); moving or deleting the model takes them along.
- **Dragging a model** into the scene: one mesh → one entity; several → a parent named
  after the file with one child per mesh, all at the origin (transforms are baked).
  One undo step. Payload items `Model` and `ModelMesh` (`AssetDragDrop::CreateDropped`).
- **Materials panel:** an embedded material says "Embedded in X.glb" and has *Extract*;
  an extracted one says "Extracted from X.glb" and has *Use embedded*.
- **Import Settings…** (Content Browser context menu) for models (scale, tangents,
  import materials, and each clip's notifies), texture files and embedded textures
  (usage, flip green), with Apply / Revert because every change re-cooks the whole model.

**Validation:** the import was checked against the glTF Sample Viewer with the Khronos
samples BoxTextured, DamagedHelmet, NormalTangentMirrorTest, AlphaBlendModeTest, Lantern
and AntiqueCamera, in the editor and a packaged `nox_game.exe`. Expected differences:
AlphaBlendModeTest's blended quads draw opaque, and without an environment map rough
metals are a little darker (the hemisphere path). The test models were removed from
`game/assets` in the December 2026 cleanup; only Lantern (CC0) remains, in the demo.

### The watcher: one writer for the source tree

`AssetScanner` compares the source tree with the last known table and reports
`Added`, `Moved`, `Modified` and `Removed`. One instance runs at startup (main
thread), and the `AssetWatcher` thread runs its own instance every 500 ms after that.
The watcher is the **only** code that writes to the source tree. The editor's file
operations (move, rename, delete, create folder, import, create scene, create or
write material, extract materials, import settings) are requests to the watcher,
carried out on its thread in request order. Requests still queued at shutdown are
carried out before the watcher stops.

Rules:

- A source without a `.meta` gets one. A broken or newer-version `.meta` is never
  overwritten, since that would give the asset a new UUID.
- **Duplicate UUID** (a file copied with its `.meta`): the oldest file keeps the UUID,
  and the copy gets a new one.
- **Source moved without its `.meta`:** if exactly one `.meta` became orphaned for a
  source of the same name and type, it's moved along and the UUID is kept.
- **A cook is needed** when the cooked file is missing, older than the source or its
  `.meta`, or an older format version.
- **A failed cook isn't retried every poll**: it waits until the source or `.meta`
  changes.
- **Deleting a source** keeps its cooked file until *Clean Orphaned Files*. Deletes
  from the editor go to the Recycle Bin.
- Scanner warnings are logged once, not every poll.

### Asset events

Workers report through queued events, published on the main thread:

| ID | Event | Meaning |
|---|---|---|
| 16 | `EVENT_ASSET_UPDATED` | Re-cooked; registries mark it stale |
| 17 | `EVENT_ASSET_ADDED` | New asset; a registry that asked for it earlier retries |
| 18 | `EVENT_ASSET_REMOVED` | Source gone; the cooked file stays |
| 19 | `EVENT_ASSET_MOVED` | New display path; nothing re-cooked |
| 20 | `EVENT_ASSET_COOK_FAILED` | Once per failure; the old cooked file stays in use |
| 21 | `EVENT_ASSET_FILE_OP` | An editor file operation finished (success or failure) |

Event IDs 1–15 are reserved for the engine (1 is `EVENT_ANIMATION_NOTIFY`,
[Skeletal animation](#skeletal-animation); 2–5 are the collision and trigger events,
[Contacts and collision events](#contacts-and-collision-events)), 16–31 for assets, and 32 and up for the game.
Fixed-size `EventQueue`s refuse a full queue or an oversized payload instead of dropping
data silently; the asset watcher uses an unbounded queue, because its events per poll
grow with the number of assets.

### Registries and hot reload

`MeshRegistry`, `TextureRegistry`, `MaterialRegistry` and `EnvironmentRegistry` share
one template, `ResourceRegistry<Key, Traits>`, with one contract:

- `Request(id)` registers an asset and loads it at the next `FlushPending`. This is
  the safe way to ask for an asset from anywhere, including mid-frame UI code.
- `Load(id)` loads now (tools and tests).
- `MarkStale(id)` schedules a reload. A successful reload issues a **new handle** and
  destroys the old one only afterwards; a failed reload keeps the old version.
- A failed load stays registered and is retried when the asset is marked stale (e.g.
  after it's cooked), or when it is requested again — so a caller that asks every
  frame must only ask when what it wants changes.
- Main thread only.

`FlushPending` runs once per frame before `BeginFrame`, in the order **meshes →
materials → textures**, because a newly loaded material requests its textures; the
environment map follows them.

Since handles change on reload, nothing stores a texture handle: a material stores
its textures' `AssetID`s and `MaterialRegistry::Resolve` looks every handle up on
every draw (an empty or unloaded slot resolves to `INVALID_TEXTURE`, which the
renderer replaces with that slot's default). A missing or unloaded material draws
with the default material. An entity's `tintOverride` is multiplied with the
material's base colour (`Math::CombineTint`), never with the emissive colour.

`MeshRegistry::FlushPending` takes the material registry (`FlushPending(renderer, &materials)`),
so a mesh's submesh default materials are requested when it loads. Every host must pass
it; without it a packaged game draws every model with the default (white) material.

`EnvironmentRegistry` (`environment_registry.hpp`, capacity 16) is owned by
`EngineHost`, which requests the scene's environment map **when it changes**
(`FlushAssets`), so a map whose load failed is not retried every frame; the editor's
`AssetReloader` marks it stale when it is re-cooked
([Environment maps and sky](#environment-maps-and-sky)).

`SkeletonRegistry` and `AnimationClipRegistry` (`animation_assets.hpp`) use the same
template for CPU-only data: no handle, the loaded asset itself. `EngineHost` owns them,
flushes them after the others, and the editor's `AssetReloader` marks them stale
on `EVENT_ASSET_UPDATED`.

**Known limits:** assets are never unloaded (no reference counting), and there's no
dependency tracking.

---

## 4. Scenes and components

### Ownership

The scene belongs to the host (the editor, or `nox_game.exe`), not to `game.dll`.
Game code finds the entities it needs by name or UUID and adds behaviour; it doesn't
create the world. That's why a `game.dll` hot reload never touches the scene.

### Entities

| | `EntityID` | `EntityUUID` |
|---|---|---|
| What | Runtime slot in the ECS | Permanent identity |
| Changes | When an entity is destroyed and recreated: undo, Play → Stop, reopening | Never: saved in the scene, survives undo, Play/Stop and hot reload |
| Use | Calling `IScene` this frame | Anything that must find "the same entity" later: undo commands, entity references, prefabs |

Every entity has a name (not unique), a parent and a sibling order (always compact,
0..n-1). Transforms are local, and world transforms are computed through the hierarchy.

### Components

Every component is described once by **reflection**, and from that one description
the serializer, the Inspector, Play mode, undo and hot reload all handle it. No
engine file changes when the game adds a component.

```cpp
struct Health {
    float current = 100.f;
    float max     = 100.f;
    bool  invulnerable = false;
};
NOX_COMPONENT(Health, "game.Health", current, max, invulnerable)

NOX_META(Health) {
    r.Icon("heart");
    r.Meta(&Health::max).Range(1.f, 100000.f).Tooltip("Maximum hit points");
    r.Validate([](const Health& h, ValidationError& e) {
        if (h.current > h.max) { e.Set("current must not exceed max"); return false; }
        return true;
    });
}
```

**Rules**

- Components are plain data: trivially copyable and destructible, default-constructible.
  Default member initialisers are the defaults. At most 32 fields.
- Field types: `bool`, `int32_t`, `uint32_t`, `float`, `vec3`, `vec4`, `AssetID`,
  `EntityUUID` (entity reference), `char[N]`, and enums with `NOX_REFLECT_ENUM`
  (saved by name).
- **The name string is the identity**: it's the save-file key, and its FNV-1a hash is
  the `ComponentTypeID`. Never derive it from the C++ type name, and never rename a
  component that has been saved.
- Field metadata: `Range`, `Angle`, `Color`, `Asset(type)`, `Tooltip`, `Hidden`,
  `ReadOnly`, `VisibleIf`, and `Transient` (runtime state: not saved, not shown,
  kept across hot reload).
- Component metadata: `Validate` (cross-field rules) and `Icon("name")`, the editor
  icon by its Lucide name ([Editor icons](#editor-icons)). The name is a string, so
  `game.dll` needs no editor header; a malformed name (anything but a-z, 0-9 and `-`)
  fails registration, and a name the editor doesn't have shows the default icon. Only
  the editor reads it. Every engine component has one.

**Adding a component is one header.** Headers in `game/src/components/` (game) and
`engine/scene/src/components/` (engine) are picked up by a generated source file, so
there's no include or registration call to add. A header there must be self-contained.
Engine components use `NOX_ENGINE_COMPONENT(Type, "nox.Name", order, fields...)`; the
order number fixes their position in the Inspector and in files.

**Registration is explicit per DLL.** The macros only add to a list local to their
DLL; nothing touches the engine during static initialisation. Each DLL registers its
list once: the scene module for engine components (`ComponentOwner::Engine`) and
`game.dll` from `Init` (`ComponentOwner::Game`). The registry borrows the
descriptions, so game components are unregistered before `game.dll` unloads.

### Storage: two paths, one API

| | Engine components (`nox.*`) | Game components (`game.*`) |
|---|---|---|
| Storage | EnTT components in `engine.scene`, plus a native table so the generic calls reach them | Type-erased pools owned by the scene: size and alignment only, never a pointer into `game.dll` |
| Why | Typed hot-path calls (`GetWorldTransform`, `GetMesh`, ...) stay as fast as possible | Data survives a `game.dll` reload as plain bytes |
| Access | Typed `IScene` calls, or generic | `scene->Get<T>()` (typed, compile-time ID), or generic |

Engine components that other modules read every frame keep typed `IScene` calls.
Engine components that game code needs (`CharacterControllerComponent`,
`ThirdPersonCameraComponent` in `types.hpp`, `AnimatorComponent` in
`animator_component.hpp`, the light and environment components in `lighting.hpp`)
declare their name in a shared header, so `game.dll` can `Get<T>` them without seeing
`engine.scene`'s headers. Reflection is for the editor, serialization and hot reload,
never per frame in gameplay.

**Unresolved components:** a component in a scene file whose type isn't registered
(game.dll not loaded, or the component was removed) is kept as raw JSON and written
back unchanged, so nothing is lost. It becomes real again when its type is registered.

### Entity references

An `EntityUUID` field references another entity in the same scene. It's saved as the
UUID string (or `null`) and resolved with `IScene::FindEntityByUUID`, so renaming the
target doesn't break it, and a missing target simply resolves to nothing.

### Scene files (`.noxscene`, version 4)

```json
{
  "format": "noxscene",
  "version": 4,
  "entities": [
    {
      "name": "Box",
      "uuid": "9b1f0c2e-5d47-4a8e-b3f1-2c6d8e0a7b45",
      "parent": -1,
      "order": 0,
      "components": {
        "nox.Transform": { "position": [0.0, 5.0, 0.0], "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0] },
        "nox.Mesh":      { "mesh": "3f2a9c1e-7b4d-4e21-9a0f-5c8d2e6b1a47" },
        "nox.Material":  { "material": "e40e8f1a-…", "tintOverride": "FFFFFFFF" },
        "game.Health":   { "current": 80.0, "max": 100.0, "invulnerable": false }
      }
    }
  ]
}
```

- **Parents come first:** a parent's index is always smaller than its children's, which
  also makes cycles impossible.
- Every entity has a unique non-zero `uuid` and a `nox.Transform`.
- Assets are referenced by UUID. A UUID that no asset has is kept and simply draws
  nothing, so deleting an asset never makes a scene unloadable.
- Floats are written in their shortest exact form (save → load → save is
  byte-identical); colours as 8 hex digits; enums by name; number arrays on one line.
- Unknown keys are ignored, so newer files still load in older builds.
- **Loading is transactional:** parse and validate everything, and only then clear and
  rebuild the scene. Errors name the location (`entities[3].parent: 7 is not < 3`).
- Versions 1–4 load; saving always writes 4. Files older than version 3 carry a
  scene-level materials table that the editor migrates to material assets when the
  file is opened. `nox_game.exe` and packaging refuse those files.
- Scenes live in `game/assets/scenes`. They have no `.meta` and aren't cooked.

### Uses of the serializer

| Use | How |
|---|---|
| Save / open | Whole scene to and from a file, written atomically (temp file + replace) |
| Play → Stop | Snapshot to a string on Play, reload it on Stop |
| Duplicate | Subtree to text, loaded back with **new** UUIDs; references between the copied entities [follow along](#entity-references) |
| Undo of a delete | Subtree to text, loaded back with the **same** UUIDs |
| `game.dll` hot reload | Game components to JSON by field name, and back |

The serializer never touches the GPU and never throws. Loading a scene doesn't load
its assets; `SceneAssets::EnsureLoaded` requests them, and the registries load them
at the next flush.

### Physics in the scene

Only **root** entities get a physics body, trigger or character. Bodies live in world
space while the scene stores local transforms; a rigidbody, trigger or controller on a
parented entity is skipped with a warning. Collider sizes come from the component, not
the entity's scale. Something that must follow a parent (a sword's hitbox) is a query
instead of a body: see [Melee attacks](#melee-attacks-gameattack).

---

## 5. Editor

### Panels

| Panel | Purpose |
|---|---|
| **Scene** view | Editor camera, picking, gizmos, selection outline, billboards and light / camera gizmos, debug draw, Play toolbar |
| **Game** view | The scene through its primary camera; takes game input while playing |
| **Scene Tree** | Hierarchy and the editor's [selection](#selection); create, rename, duplicate, delete, drag to reparent; drop target for meshes and materials |
| **Inspector** | Every component, drawn generically from reflection; Add Component; lockable |
| **Content Browser** | Browse, create, rename, move, delete and import assets and scenes; expand models; import settings; drag source |
| **Assets** | Flat asset list, Recook All, Clean Orphaned Files, watcher warnings |
| **Materials** | Edit material assets: every PBR parameter in groups, five texture slots, Save, Revert ([Material editing](#material-editing)) |
| **Console** | Log output by level |
| **Performance** | CPU and GPU frame times, GPU time per pass, the depth prepass and culling switches (not saved), frustum-culling counts |

The editor's `main.cpp` is "host + UI": module lifetime comes from `EngineHost`, and
everything else is panels and editor systems. Editor logic that can be tested without
ImGui lives in plain classes (`SceneEdit`, `ComponentEdit`, `ContentBrowserModel`,
`Picking`, `Selection`, `GroupTransform`, `MaterialEditor`, `MaterialFields`,
`UndoStack`, `EditorIcons`, `Billboards`, `Gizmos`, ...); panels only draw and forward
actions.

**Views render only when seen.** The main loop renders the Scene view only while
its panel is open and not a hidden tab (`SceneViewPanel::IsVisible`), and the Game
view only while `GameViewPanel::WantsRender` (visible, with a primary camera).
Visibility is last frame's, so a view that comes back shows its old image for one
frame. Debug-draw shapes are queued and aged (`Advance`) every frame whether or not
a view draws them.

Every panel derives from `EditorPanel`, which has two names: `GetLabel()` is the plain
name ("Scene Tree"), used for saved state such as the open panels in `imgui.ini`;
`GetName()` is the ImGui window name, `"<icon>  Scene Tree###Scene Tree"`. The part
after `###` is the window ID, so the icon never changes the docking layout. Without an
icon provider (tests, before the theme loads) `GetName()` is the plain name.

**Component extensions** (`component_extensions.hpp`): editor behaviour a component
needs beyond its reflected fields (can't be removed, locked while playing, a status line
under the section). `nox.Environment`'s says whether its environment map is loading,
loaded or failed (`environment_status.hpp`, tested).

### Scene document

`SceneDocument` tracks the open file and unsaved changes in two layers: a dirty flag
for the window title's `*`, and an **exact** check (the scene serialized now vs. as last
saved) for the unsaved-changes prompt. An edit that forgot to mark the scene dirty can
therefore never be lost, and an edit undone by hand doesn't prompt.

The **unsaved-changes prompt** (New, Open, Exit) covers the scene, dirty materials and
project settings together: Save saves them all, Discard reverts them, Cancel stays.
Escape never quits the editor.

### Play mode

`PlayController` has three modes: Edit, Play and Paused.

- **Play** snapshots the scene to a string and starts a `PlaySession`.
- **Stop** ends the session and reloads the snapshot, so nothing done while playing
  survives (like Unity). Entity IDs change, so the selection is cleared.
- **Paused** freezes physics and the game; *Step* runs exactly one fixed step.
- While playing, the scene can't be saved, structural edits and rigidbody edits are
  disabled, materials and project settings are read-only, and the undo history is
  frozen. Transform edits while playing teleport the body or character.

**Input focus (like Unreal's play-in-editor):** game input is enabled only while
playing *and* the Game view has input focus. Play gives it focus; clicking the Game
view gives it back (that click is ignored); Shift+F1, Stop, hiding the Game view or
another window becoming active release it. With focus the cursor is hidden and
locked, and ImGui gets no mouse or keyboard, so editor shortcuts never see game input.

### Undo and redo

Every edit to the scene or a material can be undone (Ctrl+Z) and redone (Ctrl+Y /
Ctrl+Shift+Z). The Edit menu names the step: *Undo Move "Box"*.

- **All edits go through `EditorCommands`.** No panel calls an `IScene` setter or
  `MaterialEditor` for an edit.
- **A few generic commands** cover everything through reflection: set / add / remove
  component, create / delete subtree, reparent, edit material, and composite (several
  as one step). New component types need nothing.
- **Commands store plain data:** entity UUIDs and bytes, never an `EntityID` or a
  pointer. A delete keeps the subtree as text and restores it with the same UUIDs, so
  earlier commands on those entities still work.
- **Several entities, one step:** `DeleteSubtrees`, `DuplicateAll` and `Reparent` take
  a list, drop entries whose ancestor is also in it, and record one composite step. A
  multi-delete records its subtrees from the last sibling place to the first, so the
  undo (which runs the other way) puts each back at a place that already exists. A
  reparent keeps world transforms and stores, for every parent involved, its children's
  order before and after, so undo and redo restore the hierarchy exactly.
- **Merging:** a drag (slider, gizmo) is one step; a drag that ends where it started
  records nothing.
- **One global history** for scene and material edits, limited to 200 steps or 64 MB.
  A new edit after an undo drops the redo list. New, Open and scene reloads clear it.
- **A step whose target is gone** (an asset deleted meanwhile) fails cleanly with a
  Warning toast and is dropped.
- **Not undo steps:** selecting, settings edits, material Save / Revert, Content
  Browser file operations, extracting materials and import settings.

To make a new kind of edit undoable: if it's a component value, call
`EditorCommands::SetComponent` (or `RecordComponentEdit` if the value was already
written, `RecordComponentEdits` for several entities at once); if it creates entities,
`RecordCreated`; for drags, `BeginMerge` / `EndMerge`. Anything else gets its own
`ICommand` that stores UUIDs and bytes and returns false when its target is gone.

### Selection

The editor has one selection of any number of entities, shared by the Scene Tree, the
Scene view and the Inspector.

| Decision | Choice | Why / rejected |
|---|---|---|
| Model | `Selection` (`editor/src/scene/selection.hpp`, no ImGui): an ordered list of `EntityID`s plus a **primary**, the entity clicked last. Owned by the Scene Tree (`SceneTreePanel::GetSelection`); the Scene view reads it through `getSelection`. `GetSelected()` / `getSelected` return the primary. | `EntityID`s, not UUIDs: Play / Stop, opening a scene and undo of a delete already clear or rebuild the selection. Owned by the tree rather than `EditorUI` so every existing `SetSelected` call kept working. |
| Clicks | Click: only that entity. Ctrl+click: toggle it (tree and viewport). Shift+click: in the tree the rows between the primary and the clicked one, in visible order; in the viewport add it. Ctrl+A: everything; Escape: nothing (Scene Tree focused). A plain click on empty space clears; with Ctrl or Shift held it keeps the selection. | Unity / Unreal conventions. |
| Viewport picking | A plain click drills down a hierarchy from the primary (root first, one level per click; Alt: the hit itself). With Ctrl or Shift held there is no drilling: the click adds or toggles the root (Alt: the hit). | Drilling from the primary while building a selection would toggle children of the wrong entity. |
| Hierarchy | Operations act on the **top-most** selected entities: a child whose ancestor is also selected is deleted, copied, moved and reparented with its parent, not twice. | |
| Inspector | Shows the primary, with "N entities selected" above it. | Editing a field on every selected entity at once is a backlog item. |
| Overlays | One outline for every selected entity and its children; every selected billboard in the accent colour; every selected light / camera shows its shape. | |
| Commands | Delete, Duplicate and drag-to-reparent work on the whole selection, each one undo step. Right-clicking an unselected row acts on that row only. Duplicate selects the copies. | |
| Stale entries | Entities that no longer exist are dropped every frame (`Selection::Prune` in the Scene Tree's `Tick`, and right after a Delete or an undo / redo); if the primary goes, the last remaining entry becomes primary. | |

**Scene Tree clicks are tracked by hand** (press on a row, release on the same row
without dragging), not with `IsItemDeactivated`: ImGui's `TreeNode` refuses a click on
its label while Ctrl, Shift or Alt is held, so the item never activates. Pressing and
dragging a row still starts an entity drag (to an Inspector field, or onto another row
to reparent).

**Reparenting in the tree:** drop a row on another row to move it, and the rest of the
selection if it is selected, under that entity; drop it on empty space to make it a
root. World transforms are kept (Unity, Unreal), the moved entities become the new
parent's last children, and a drop into its own subtree does nothing. The window-wide
drop target loses to a row's because ImGui gives a drop to the smallest target under
the mouse.

**Group gizmo:** with two or more top-most entities selected, the gizmo moves, rotates
and scales them as a group (`GroupTransform`, `editor/src/scene/group_transform.hpp`):

| Decision | Choice | Why / rejected |
|---|---|---|
| Pivot | The average of the top-most selected entities' world positions. With one entity selected, that entity (the single-entity path is unchanged). | Primary as pivot rejected: the handle sits on one corner of the group. Bounds centre rejected: lights and empties have no bounds. |
| Axes | World mode: world axes. Local mode: the primary's rotation, scale removed. Scale is always along the pivot's axes. | |
| Applying a drag | ImGuizmo edits a virtual pivot matrix. Its change `delta = inverse(startPivot) * currentPivot` (row vectors) is applied to every entity's world matrix **as captured when the drag started**, and turned back into a local transform under its parent with `Math::DecomposeTRS`. A move writes positions; a rotate positions and rotations; a scale positions and scales. | Accumulating each frame's change rejected: float error drifts over a long drag. |
| Pivot during a drag | Fixed where the drag started; between drags it follows the group. | |
| Undo | The whole drag is one step: every entity's `nox.Transform` from before the drag, recorded on release with `EditorCommands::RecordComponentEdits` ("Move 3 entities"). A value that fails `Validate` puts the whole drag back. | |

A group in World mode containing rotated entities can't be scaled exactly: the result
would need shear, which a TRS transform can't hold (the same limit as a child of a
rotated, non-uniformly scaled parent).

### Scene view tools

- **Fly camera:** hold the right mouse button. The cursor is hidden and locked, and
  rotation uses raw mouse deltas, so it never stops at a screen edge. Focus loss
  always releases the cursor.
- **Picking:** a click (not a drag) first tests the billboard icons
  ([Billboards and gizmos](#billboards-and-gizmos)); a hit selects that entity itself.
  Otherwise it casts a ray through the letterboxed image and tests each mesh's bounds
  in the entity's local space, so rotated and scaled boxes are exact. Ctrl and Shift
  build a multi-selection ([Selection](#selection)); a plain click on empty space
  clears it. Bounds ignore alpha masks: a click through a fence's holes selects the
  fence.
- **Gizmos (ImGuizmo):** W / E / R for move, rotate, scale; World / Local toggle; hold
  Ctrl to snap (steps in Preferences). ImGuizmo assumes a right-handed view, so the
  view and projection are mirrored around Z before they're passed in. The result is
  turned back into local values with `Math::DecomposeTRS`. A parent with rotation and
  non-uniform scale gives a sheared world matrix whose shear is lost (as in most engines).
  Several selected entities get one gizmo at their centre ([Selection](#selection)).
- **Selection outline:** every selected entity and its children, in one outline, drawn
  in the Scene view only (see [Selection outline](#selection-outline)).
- **Billboards and light / camera gizmos:** icons for mesh-less entities and wireframe
  shapes for lights and cameras, Scene view only
  ([Billboards and gizmos](#billboards-and-gizmos)).
- **Toolbar:** Play controls on the left; the view mode, the **Show** dropdown and the
  gizmo controls on the right.
- **Colliders:** see [Colliders in the Scene view](#colliders-in-the-scene-view).
- **Skeletons:** *Debug > Skeletons* draws every animated entity's bones over the
  Scene view ([Skeletal animation](#skeletal-animation)).
- **Debug-draw showcase:** an entity with `nox.DebugShowcase` makes the editor draw
  every debug-draw primitive around it, in Edit mode too.

### Billboards and gizmos

Lights, cameras and other entities without a mesh would be invisible in the Scene
view. They get a camera-facing **icon** (a billboard) that can be clicked, and the
selected lights and cameras show their **shape**. None of it is drawn in the Game view
or `nox_game.exe`: the Scene view draws it as editor overlays, and nothing else calls
it.

| Decision | Choice | Why / rejected |
|---|---|---|
| Who draws | A generic `IRenderer::DrawBillboards(texture, items, count, hiddenAlpha)` ([Billboards](#billboards) in Rendering). The renderer knows nothing about editor icons. | ImGui over the image rejected: it can't be depth-tested, so icons would show through walls. |
| Icon texture | The editor bakes the Lucide glyphs components use into one RGBA atlas with `stb_truetype` and uploads it linear. | Reuses the editor's icon set; `lucide.ttf` stays out of the renderer. |
| Which entities | No `nox.Mesh` (a mesh is visible already) and at least one component besides `nox.Transform`. A plain empty gets no icon, like Unreal. | |
| Which icon | The Scene Tree's: `EditorIcons::ForEntity`, so cameras and lights come first. | |
| Look | 32 px at 100% scaling × the DPI scale, white, every selected entity's in the accent colour. Faded (alpha 0.35) where it is behind geometry, like the selection outline. | |
| Picking | Before mesh bounds: the drawn square under the cursor, nearest to the camera wins, and it selects the entity itself (no drill-down: the icon names one entity). Hidden categories can't be picked. | GPU ID-buffer picking stays an open item; it would replace the rect test. |
| Shapes | Directional light: a 2 m arrow along the direction the light travels. Point light: its range as a wire sphere (three circles). Camera: its frustum at its field of view, to 3 m or its far plane, at 16:9, with a triangle on top for "up". Every selected entity's shapes always; every other light's (dimmer) with *Always Show Light Ranges*. | Drawn with `IRenderer::DrawDebugLines` directly, not through `IDebugDraw`'s queue, so the Game view's Debug toggle never shows them. |

**Code** (`editor/src/scene/`, all unit-tested without ImGui or a GPU):

- `billboard_icons`: `BillboardCodepoints(registry)` (every registered component's
  icon plus the `Entity` fallback), `BakeIconAtlas` and `BillboardIconAtlas`, which
  owns the texture and answers `UvFor(glyph)`.
  - Grid of square cells with a 1 px empty border, so linear filtering never pulls in
    a neighbour. White everywhere with the glyph's coverage in alpha, so the tint
    colours it.
  - stb_truetype is compiled `STBTT_STATIC` in that one file: ImGui and the renderer's
    debug text have their own copies.
- `billboards`: `Classify` (qualifies? which icon, which category: Camera wins over
  Light over Other), `Collect` (every shown entity at its world position, in
  `EntityID` order), `ToRendererItems` (one selected entity or a list), and picking
  (`ProjectToPixel`, `PickAt`). Picking uses the same projection and whole-pixel
  snapping as the shader, so what you see is exactly what you can click.
- `gizmo_shapes` (shape, per-entity lookup, lines), with the shapes themselves in
  `light_gizmos` and `camera_gizmos`.

**Atlas lifetime:** the Scene view rebuilds the atlas in its `Update` (outside the
renderer's frame) only when the icon size × DPI or the set of component icons changes,
so a `game.dll` reload with new `.Icon()`s just works. A failed build (font missing)
is logged once, and the view then shows no icons. The texture is released with the
renderer's other textures at shutdown.

**Settings:** `EditorBillboardSettings` (user, *Editor/Billboards*): size (16–128),
hidden alpha, show lights / cameras / other, always show light ranges (off). The
Scene view reads them through a pointer `EditorUI` hands it each frame, and its
**Show** dropdown writes the four switches directly, so they autosave with the other
preferences. Size and opacity are in Preferences. The dropdown's *Shadows > Cascades
(Game Camera)* is not a setting: a debugging aid, off at every start ([Shadows](#shadows)).

### Colliders in the Scene view

Collider sizes come from the components, not the transform's scale, so they have to be
seen while placing them. In Edit mode there are no physics bodies for the collider
overlay to read, so the Scene view builds the same description from the components
(`Colliders`, `editor/src/scene/collider_shapes.*`, CPU only, tested against the real
`engine.physics.dll`) and draws it with `IDebugDraw::DrawBodies`: the overlay's shapes
and colours (triggers yellow), drawn at once, ignoring the debug-draw settings.

| Decision | Choice |
|---|---|
| Which shape | `BodyFor` follows `PhysicsSync::Begin`, so Edit mode shows what Play creates: root entities only, a character controller wins over a rigidbody and either over a trigger, position and rotation from the transform plus the component's `offset` turned with it, scale ignored. A character is the overlay's kinematic capsule above the feet. |
| Which entities | `CollectForView(selection, overlay, playing, filter)`. **Selected entities: always**, also with debug drawing off and in Play. **Others:** only while the physics overlay is on (Debug > Show Debug Drawing + Physics), filtered by its Dynamic / Static / Kinematic switches. |
| In Play with the overlay on | The overlay already draws every real body its filter shows, so the Scene view adds only the selected colliders the filter hides, and nothing else: the selection is always drawn, never twice. |


- Shows folders, meshes, models (with their parts, [Models (glTF)](#models-gltf)),
  textures, materials, environment maps and scenes under `game/assets`; never `.meta`
  files or cooked output.
- **Every change goes through the watcher** as a request; the browser never touches
  the disk itself and refreshes from the resulting events.
- **Rename and move keep the `.meta`**, so the UUID and every reference survive.
  **Delete goes to the Recycle Bin**; the confirmation lists how many entities in the
  open scene use each asset (`CountEntityReferences`: any `AssetID` field, and every one of
  the five texture slots of the materials they use; an entity counts once per asset). The open scene can't be deleted, and renaming it updates
  the document's path. A model's parts can't be renamed, moved or deleted on their own.
- **Import:** drop files from Explorer onto the browser, or use *Import…*. Files are
  copied into the current folder; a name clash gets a suffix; every import gets a new
  UUID.
- **Context menu** on a model, texture or environment map: *Import Settings…*; on a model also
  *Extract Materials…* ([Models (glTF)](#models-gltf)).
- **Navigation:** breadcrumb (with subfolder menus), Back / Forward (also Alt+arrows
  and the mouse side buttons), double-click folders. Selection with click, Ctrl and Shift.
- **Tiles** show the asset kind's icon, tinted with theme colours (folders in the
  accent colour), drawn at a baked icon size ([Editor icons](#editor-icons)). A model's
  parts are smaller tiles on a tinted background after it.
- **Drag and drop** (payload `NOX_ASSETS`, assets by `AssetID` and type):

| Drop target | Accepts | Result |
|---|---|---|
| Inspector asset field | Exactly one asset of the field's type (mesh, texture, material, environment) | Sets the field (an undo step) |
| Scene view, empty space | Meshes and models | One entity per mesh (a model with several meshes: a parent with one child per mesh), at the cursor's hit point, the ground plane, or in front of the camera; all of them selected, one undo step |
| Scene view, entity under the cursor | One material | Assigns it |
| Scene Tree entity | One mesh or one material | Assigns it |
| Materials panel texture slot (any of the five) | One texture | Sets that slot (an undo step) |
| Browser folder, breadcrumb | Anything but a model's parts | Move there |

A refused drop shows a red outline, never a toast. **Rule:** copy an ImGui payload out
before `EndDragDropTarget`; its buffer is freed there. `DraggedKind` follows
`BrowserItemKind`'s order up to `Model`; kinds added later (`Environment`) are appended
after `ModelMesh`, so the drag preview maps them by name, not by number.

### Material editing

Materials are assets, so they're saved deliberately, not with the scene.

- **The Materials panel** shows every parameter of the [material model](#materials-pbr)
  in collapsible groups: Base Colour (texture, tint), Surface (metallic-roughness
  texture, metallic, roughness), Normal (map, strength), Occlusion (texture,
  strength), Emission (texture, colour, intensity) and Alpha (mode, cutoff — only for
  Mask). Each texture slot is a combo of every texture asset plus "(none)", a drop
  target, and a tooltip saying what an empty slot falls back to. Save / Revert stay
  above the groups.
- **Embedded and extracted materials:** a material embedded in a model is read-only
  ("Embedded in X.glb", with *Extract*); an extracted one says "Extracted from X.glb"
  and has *Use embedded* ([Models (glTF)](#models-gltf)).
- **Values are always valid:** sliders clamp, and `MaterialFields::Clamp`
  (`editor/src/assets/material_fields.hpp`, no ImGui, tested) brings typed values
  (Ctrl+click), NaN and infinity into range before an edit, so `MaterialEditor` never
  refuses one. The slot table there is in the renderer's order (t0–t4).
- **Undo:** `EditorCommands::EditMaterial` stores the whole `MaterialData` before and
  after, so every parameter is undoable with no per-field command; a slider or colour
  drag is one step.
- Edits apply live (every entity using the material changes at once) and make the
  material **dirty**: dirty means its live data differs from what's on disk, so editing
  a value and back is clean again.
- Ctrl+S saves the scene and every dirty material; the Materials panel saves or
  reverts one. A write goes through the watcher, and the material stays dirty until
  that write is confirmed; edits made after Save stay dirty. Saving always writes
  `.noxmat` version 2.
- **A file changed outside the editor while dirty:** the in-memory edit wins and a
  Warning toast says so; Revert takes the disk version. A clean material simply hot-reloads.
- New materials get their UUID up front, so references can be written immediately.

### Settings

Three kinds of persistent settings, each with its own owner and file:

| Kind | Owner | File | In Git | Saved |
|---|---|---|---|---|
| **Project settings** | The game | `game/project.noxproject` | Yes | Deliberately: `*` in the title, Save / Ctrl+S, Revert |
| **User settings** (Preferences) | The person | `%APPDATA%/Nox/user_settings.json` | No | 1 s after the last change, and on exit |
| **Editor state** | This checkout | `.nox/editor_state.json` + `.nox/imgui.ini` | No | Every 30 s if changed, and on exit |

- Settings are declared like components, with the same reflection:
  `NOX_SETTINGS(Type, "settings.Editor.Grid", User, "Editor/Grid", fields...)` plus an
  optional `NOX_META`. They live in a `SettingsRegistry`, never in a scene or the undo
  history. Code reads them with `settings.Get<T>()`; editor objects copy them every
  frame, so edits apply live.
- **One settings window** for Preferences and Project Settings, built from reflection.
  Edits are validated before they apply. A type can have a hand-written page
  (`SetCustomDrawer`), as the input bindings do.
- **Files are read per field**, unlike a scene: a missing field keeps its default, a bad
  value keeps its default with a warning, unknown types and fields are kept and written
  back, and an unreadable file is backed up to `.bak` and never blocks startup.
- **Editor state** restores the dock layout and open panels, the last scene, the editor
  camera per scene, the Content Browser folder and each view's view mode. Startup opens
  the last scene, else the project's startup scene, else an empty scene. *Reset
  Layout* restores the default docking.
- Settings are engine and editor only for now; `game.dll` declares none. Asset import
  settings are not settings in this sense: they live in the asset's `.meta`.

### Editor icons

Icons are glyphs from the **Lucide** icon font (ISC licence), in
`editor/resources/fonts/lucide.ttf` next to its licence. They are used for Content
Browser tiles, panel tabs, Scene Tree rows, Inspector component headers, the Play and
gizmo toolbars, menu items, and the Scene view's billboards.

| Decision | Choice |
|---|---|
| Font or textures | An icon font: crisp at any DPI, tinted like text, no D3D12 texture work. Where the renderer needs a texture (billboards in the 3D view), the editor bakes the same glyphs into one ([Billboards and gizmos](#billboards-and-gizmos)); rendered thumbnails will be textures next to the font. |
| Icon set | Lucide: a thin outline style that fits the flat theme, with the engine icons later work needs (cameras, lights, 3D transform tools). Considered: Font Awesome Free (weaker 3D icons), Material Symbols (much larger font). |
| Where the file lives | Editor resource, not an asset: copied to `bin/resources/` and found relative to the editor exe. |
| Atlas size | Only the icons in `editor_icons.cpp`'s table are baked into the atlas, not the whole font. Adding an icon is one line in that table. |

**Two uses, two fonts.**

- **Inline icons** (buttons, menus, tree rows, headers, tabs): Lucide is merged into the
  default 16 px UI font (`MergeMode`, `GlyphMinAdvanceX` so icons line up in columns,
  `GlyphOffset.y` = 2 px × DPI to sit on Segoe UI's baseline). A label is just the icon
  string and the text: `std::format("{}  Play", EditorIcons::Play)`.
- **Large icons** (Content Browser tiles, drag preview): Lucide is baked separately at
  24, 32, 40, 48, 64, 80 and 96 px × DPI, and `GetIconFont(size, &bakedSize)` returns the
  largest size that fits. **Rule: an icon is always drawn at a size it was baked at,
  on whole pixels.** A glyph scaled in the atlas is resampled bilinearly with no
  mipmaps and comes out visibly blurred, both scaled down (96 px drawn at 50 px) and
  scaled up (16 px drawn at 96 px). The icon therefore grows in steps as the tile
  size slider moves.

This applies to any ImGui version: ImGui 1.92 rasterises at the drawn size only when
the renderer backend supports dynamic font textures, and otherwise falls back to
scaling, so the sizes are always baked.

**`EditorIcons` (`editor/src/app/editor_icons.hpp`).** Panels never use raw `ICON_LC_*`
codepoints; they use this API, so the icon set can be swapped by changing
`editor_icons.cpp` and the generated `icons_lucide.hpp` only. It has no ImGui
dependency, so it is unit-tested.

- Named icons for fixed UI: `Play`, `Pause`, `Stop`, `Step`, `Move`, `Rotate`, `Scale`,
  `World`, `Local`, `Save`, `Undo`, `Entity` (default), ...
- `ForAssetKind(kind)`: folder, box, boxes (model), image, map, palette, globe
  (environment, the same glyph as `nox.Environment`).
- `ForPanel(label)`: the icon for a panel tab.
- `ByName("lightbulb")`: icons by Lucide name, for component metadata; `nullptr` for a
  name that isn't in the table (it isn't in the atlas either).
- `ForComponent(info)`: the component's `Icon(...)`, or `Entity`.
- `ForEntity(components)`: a Scene Tree row (and a billboard) shows the icon of the
  entity's **main** component: the first match in `kMainComponentPriority` (Camera,
  DirectionalLight, PointLight, Environment, CharacterController, Mesh, RigidBody),
  else the first component with an icon, never `nox.Transform` (every entity has one),
  else `Entity`. New engine components that should win are added to that list.

**Without the font file** the editor still starts: one warning in the Console,
`IconsLoaded()` is false, and every place that shows an icon falls back to its text
label (Content Browser tiles show the kind's initial in a frame). The Scene view then
shows no billboards.

`icons_lucide.hpp` is generated from Lucide's `font/codepoints.json` and never edited
by hand; regenerate it whenever `lucide.ttf` is updated.

### Editor UI rules

**Theme.** Colours come from the style (`ImGui::GetStyleColorVec4`), never hard-coded
in panels; the only exceptions are the status colours, which match the toasts.
Hand-picked pixel sizes are multiplied by `GetDpiScale()`.

**Icons.** Use `EditorIcons`, never a raw codepoint; check `IconsLoaded()` and keep a
text label as the fallback; keep the text in tooltips (with the shortcut) when a button
shows only an icon; draw large icons only at baked sizes. Labels whose icon may come
and go keep a fixed ImGui ID with `###`.

**Notifications.** Toasts (Info, Success, Warning, Error) stack bottom-right; identical
toasts merge with a counter; hover pauses, click dismisses. Main thread only: work on
other threads reports through an event or callback, and the toast is pushed there.

Toasts are for outcomes the user **can't see otherwise**:

- Always toast errors and warnings that mean something failed or is silently off.
- Toast success / info only for background work (cooks, reloads) or something invisible
  (a file written).
- Don't toast what the user just did and can see (selection, edits, Play/Stop), or
  per-item startup work.
- Title is the headline (`"Cook failed"`); the message is the detail and what to do
  next. Keep the `Log::` call too; the Console has the full story.

**Checklist for every new feature:** list its failure modes and toast the invisible
ones; toast background results unless they come in bursts; report from other threads
through events; add a look-alike to *Debug > Test Toasts*; use theme colours,
`GetDpiScale()` and `EditorIcons`.

---

## 6. Gameplay systems

### Play session

`PlaySession` is what "playing" means, without any editor state. The editor's
`PlayController` and `nox_game.exe` both use it.

- `Begin`: applies the project's gravity and collision matrix and creates the bodies,
  triggers and characters. Both settings are applied again when they change while playing.
- `Tick(dt, game)`: as many **fixed physics steps** as the frame time needs
  (`1 / stepRate` s each, from project settings; at most 8 per frame, and the backlog
  is dropped after a hitch), then `game->Update(dt)` **once** with the real frame time,
  then the animation update (`AnimationSystem::Update`), then the follow cameras. A step rate of 0 means one step of the frame's length.
- `StepOnce`: one fixed step and one game update (the editor's Step while paused).
- `End`: destroys the bodies and characters; restoring the scene is the caller's job.

**Rule:** game code reads input and sets velocities in `Update`, never inside a fixed
step. A step can run zero or several times per frame.

### Physics

`engine.physics` wraps Jolt behind `IPhysics`. `PhysicsSync` connects the scene to it:
bodies only exist between `Begin` and `End`, and the scene never stores a physics ID.

- **Rigid bodies:** box, sphere or capsule; static, dynamic or kinematic. Each step,
  dynamic bodies write their position back into their entities. Static and kinematic
  entities are left alone.
- **Collision layers:** a fixed set (`World`, `Dynamic`, `Character`, `Enemy`, `Trigger`).
  `Auto` (the default) picks `World` for static bodies and `Dynamic` for the rest, so
  older scenes are unchanged. The layer a body really ends up on is
  `EffectiveBodyLayer` (`types.hpp`): `Auto` resolved, an unknown value replaced by the
  motion type's default, a moving body taken off `World` (World doesn't collide with
  World: it would fall through the level). `PhysicsModule::CreateBody` (which logs each
  fix) and `PhysicsSync` both call it, so they can't disagree; a sensor then goes on
  `Trigger`.
- **Collider offset:** `nox.RigidBody` and `nox.Trigger` have an `offset` (metres, the
  collider's centre in the entity's local space, turning with it; scale doesn't apply).
  `CreateBody` wraps a non-zero offset's shape in Jolt's `RotatedTranslatedShape`, so the
  body's position stays the entity's and a dynamic body's centre of mass follows the
  shape. The character controller has none: its capsule already stands on the feet.
- **Collision matrix:** which layers collide is the project setting
  `settings.Project.Collision` — one bool per pair, so it is symmetric by construction
  and reads as words in the project file — edited as a half grid in Project Settings →
  Physics (`CollisionMatrixEditor`). `PlaySession` hands it to
  `IPhysics::SetCollisionMatrix`; Jolt's filters read the module's live copy, and dynamic
  bodies are woken on a change so nothing is left floating. Defaults: everything
  collides except World–World, World–Trigger and Trigger–Trigger. Queries don't use it.
- **Queries:** `RayCast` and `SphereCast` (closest hit) and `SweepShape` (every body
  and character a box, sphere or capsule touches between two poses), filtered by a
  `LayerMask`. Anything a query starts inside is hit at distance or fraction 0.
  `SweepShape` casts translation exactly; rotation is sampled every 15° (at most 8
  pieces), because Jolt only casts at a fixed rotation. Hits carry the body's or
  character's **user data** (`BodyDesc::user_data`, `CharacterDesc::userData`), which
  `PhysicsSync` sets to the EntityID — that is how game code gets from a hit to an entity.
- **Impulses:** `AddImpulse` changes a dynamic body's velocity by impulse / mass;
  static and kinematic bodies ignore it.
- Dynamic bodies use linear-cast motion quality, so fast objects don't tunnel.
- New `IPhysics` methods since the first version are non-pure virtuals with no-op
  defaults, so the test fakes of `IPhysics` keep compiling.

#### Contacts and collision events

Jolt reports contacts from its worker threads during the step. The physics module's
`ContactQueue` listener only counts sub-shape contacts per body pair under a mutex and
queues a **Begin** when a pair goes from 0 to 1 and an **End** when it goes back to 0;
the main thread takes them with `IPhysics::DrainContacts` after the step. One writer per
resource: nothing else happens on the worker threads.

- **Sleep:** Jolt removes a pair's contacts when its bodies fall asleep and adds them
  again on waking. The queue parks such a pair instead — no End, and no second Begin on
  waking — and only ends it if its bodies stay awake for two steps without Jolt adding
  it back (moved apart while asleep). So a crate resting on the floor, or inside a
  trigger, stays touching.
- Destroying a body forgets its pairs without an End.
- A character's capsule is kinematic, so it only touches dynamic bodies this way;
  standing on the floor is no contact.

`PhysicsSync` drains after writing positions back (a subscriber sees this step's
positions) and publishes `EVENT_COLLISION_BEGIN` / `EVENT_COLLISION_END` with a
`CollisionEvent` of two entities, plus point and normal on Begin
(`physics_events.hpp`, IDs 2 and 3), on the bus `PlaySession::SetEventBus` gave it.
Contacts with something that isn't one of the session's entities are dropped; `Begin`
and `End` throw leftovers away, so a session never sees another one's contacts, and
ending a session publishes nothing.

#### Triggers (`nox.Trigger`)

A volume that reports what enters and leaves it and pushes nothing: a box, sphere or
capsule with three report flags (Dynamic, Characters, Enemies). `PhysicsSync` makes it a
static Jolt **sensor** on the Trigger layer (`BodyDesc::is_sensor`) that also sees
kinematic bodies, so characters count. Contacts with a sensor (`ContactEvent::sensorA` /
`sensorB`) become `EVENT_TRIGGER_ENTER` / `EVENT_TRIGGER_EXIT` (`TriggerEvent {trigger,
other}`, IDs 4 and 5) when the trigger reports the other side's layer, read from the
component at that moment; they are never collision events. The collision matrix's
Trigger row decides what can reach a trigger at all. An entity that is also a rigidbody
or character keeps those and loses the trigger, with a warning. The collider overlay
draws sensors yellow.

### Character controller (`nox.CharacterController`)

A kinematic capsule (Jolt `CharacterVirtual`) moved by velocity: it collides, slides
along walls, climbs steps up to `stepHeight`, treats ground steeper than `maxSlope` as
something to slide off, and sticks to the floor walking down slopes.

| Decision | Choice |
|---|---|
| Kinematic or dynamic | Kinematic. A dynamic capsule rubs on walls, bounces on steps and slides on slopes. |
| Pushing | Characters push dynamic bodies but are never pushed back by them. |
| Gravity and jumping | Engine side (`CharacterMotion` in `PhysicsSync`), not in the physics module, which only moves the capsule and reports the ground state. |
| How game code drives it | Through the component: write `moveVelocity` and `jumpSpeed` in `Update`, read `grounded` and `velocity`. No physics IDs in game code. |
| When it moves | In the fixed physics step, before the world steps. What `Update` sets in frame N is used by the steps of frame N+1. |

`jumpSpeed` is used up by the next step: on the ground it becomes the vertical speed;
in the air it's dropped. The runtime fields are `Transient`.

### Third-person camera (`nox.ThirdPersonCamera`)

A follow camera on a root camera entity, run by `CameraRig` every frame **after** the
game update, so it sees where the character ended up.

- **Target** by entity reference, looked up every frame; no target leaves the camera
  where it is.
- **Orbit** with the `Look` action (mouse, degrees per count) and `LookStick` (right
  stick, degrees per second: `stickSpeed` left / right, `stickPitchSpeed` up / down,
  360 and 180 by default). They're separate actions because a mouse gives a delta
  per frame and a stick a rate. Pitch is clamped.
- **Follow lag** smooths the pivot (the first frame snaps).
- **Collision:** a sphere cast from the pivot against `World` and `Dynamic`; the camera
  moves **in at once and out slowly** (`returnSpeed`), so it never clips into a wall.
- Game code reads `yaw` to move relative to the camera:
  `forward = (-sin yaw, 0, -cos yaw)`, `right = (cos yaw, 0, -sin yaw)`.
- Every Play starts behind the target; the runtime fields are `Transient`.

### Skeletal animation

Skinned glTF characters, clips played and crossfaded by `nox.Animator`, named moments
(notifies) delivered to `game.dll`, and entities attached to joints.

| # | Decision | Choice | Why / rejected |
|---|---|---|---|
| 1 | Assets | Two model sub-asset types: **Skeleton** (`skeleton:<skin>`, `.noxskel`) and **AnimationClip** (`anim:<name>`, `.noxanim`). A skinned mesh's `.noxmesh` names its skeleton. Both are sub-assets only, never a `.meta` of their own. | Separate source files per clip rejected: the tools export them together. |
| 2 | Skin data | An optional **second vertex stream**: 4 joint indices (uint8) + 4 weights (unorm8, summing to exactly 255), 8 bytes per vertex. The 52-byte `Vertex` and static meshes are unchanged. At most 4 influences and 256 joints per skeleton. | |
| 3 | Clips | Resampled at import to evenly spaced frames, ~30 per second over the clip's exact length: every joint's T / R / S per frame. STEP holds, LINEAR lerps (slerp for rotations), CUBICSPLINE is evaluated. Sampling at runtime: two frames, lerp / nlerp (shortest path), no key search. | Keeping the curves rejected: per-key search and three interpolation modes at runtime. |
| 4 | Poses | `AnimationPoses`: a host-owned store, entity → final joint matrices. Not reflected. | Components stay small plain data. |
| 5 | Component | `nox.Animator`: `clip`, `speed`, `loop`, `crossfade` (s); writing a new `clip` starts a crossfade. The playback state (`playing`, `time`, the clip fading out, ...) is `Transient`. | No `nox.SkinnedMesh`: skinning comes from the mesh. |
| 6 | Update order | `PlaySession::Tick`: physics steps → game `Update` → **animation update** → follow cameras → render. A clip the game picks is used the same frame. Edit mode shows the authored clip's time 0. | |
| 7 | Notifies | Authored per clip in the model's `.meta`, edited in *Import Settings…*, cooked into the `.noxanim`. Delivered as `EVENT_ANIMATION_NOTIFY` during the animation update. | |
| 8 | Sockets | `nox.JointAttachment` on a **child** of the animated entity: a joint name and an offset. | |
| 9 | GPU skinning | A `NOX_SKINNED` variant of `VSMain` reading per-draw joint matrices from a root SRV (`t7`). Compute pre-skinning is the upgrade path. ([Skinning](#skinning)) | |
| 10 | Renderer API | `DrawMesh` takes optional `const mat4* joints, uint32_t jointCount`; `RenderSystem` passes the entity's pose. | A separate `DrawSkinnedMesh` rejected. |
| 11 | Bounds | The renderer culls a skinned draw with the bind box moved by every joint of the current pose (`SkinnedBounds`): exact for any weights, no clip data needed. Each `.noxanim` also stores its clip's bounds over every frame, unused for now. | |

**Conventions:** row vectors (`p' = p * M`): `model = local * parentModel`,
`skinning = inverseBind * model`; quaternions are `vec4` (x, y, z, w).

**Import** (`model_anim`, `anim_cook`):
- Joints are reordered parents first (and the skinned meshes' indices remapped);
  weights are normalised; a vertex with no weight, or a primitive without `JOINTS_0`, is
  bound to the root joint. Only the first 4 influences are read. A skinned mesh's node
  transform is ignored, as glTF specifies.
- The transform of the non-joint nodes above the roots (Blender's "Armature", often
  scaled 0.01) and the model's import scale are baked into the roots' rest pose and every
  clip frame; the inverse bind matrices are rescaled to match. The runtime never sees
  either, and the rest pose skins to the identity at any scale.
- A clip is imported only if it animates an imported skeleton's joints (a door or a
  camera animation is skipped, with a warning); a skin with more than 256 joints is
  skipped and its meshes cook static.
- MikkTSpace can report each output vertex's input vertex (and then never welds across
  inputs), so weights survive the tangent split.

**Playback** (`AnimationPlayback`, `engine.core.objects`): `Play` starts a crossfade
(the same clip only changes `loop`). `Advance` moves time by `dt × speed` and collects
notifies in half-open ranges `[previous, new)`:
- a notify at time 0 fires on the first update that moves time;
- a non-looping clip fires its end inclusively and holds its last frame;
- a looping clip's notify at exactly the duration fires at the end of every pass: the
  wrap includes the end, and the next pass starts at 0 and never comes back to it. A
  notify at 0 and one at the duration are two notifies, and both fire each pass;
- at most 4 passes per update; only the clip fading in fires, never the one fading out.

`BuildPose` blends the fading-out clip under the fading-in one. A clip that isn't loaded
or doesn't fit the skeleton counts as none (rest pose).

**`AnimationSystem`** (`engine.systems.objects`, owned by `EngineHost`):
- Runs every `nox.Animator` on an entity whose own `nox.Mesh` is skinned; the skeleton
  comes from the mesh (`MeshRegistry::GetSkeleton`).
- Skeletons and clips are requested once each; a failed load isn't retried every frame,
  a hot reload retries it.
- The playback state is written back to the component **before** any notify is
  published, since a handler may remove the component. `game.dll` hot reload keeps it
  (Transient fields are snapshotted).
- Poses go when the Animator, the skinned mesh or the entity goes; `Clear()` on Play
  and Stop.
- `Preview` (the editor, while not playing) builds the authored clip at time 0 without
  touching the component or firing anything.

**Notifies:**
- In the model `.meta`: `"clips": { "anim:Attack": { "notifies": [{ "time": 0.45, "name": "Hit" }] } }`.
  Names are 1–55 bytes, times ≥ 0; the cook sorts them by time and clamps them to the
  clip's length (`BuildClipNotifies`). Notifies of a clip that is no longer in the file
  are kept, so a rename in the DCC tool doesn't lose them silently.
- *Import Settings…* has a Clips section (add, edit, remove per clip). Apply goes
  through `AssetWatcher::RequestModelSettings(model, settings, clips)`: only changed
  clips are sent, an empty list removes a clip's notifies, a bad notify refuses the
  whole request. The model then re-cooks and hot-reloads.
- Game code compares the hash: `event->nameHash == NoxNotifyHash("Hit")` (FNV-1a,
  `constexpr`). Payload `AnimationNotifyEvent` (entity, name hash, clip, time).
  `game.dll` must unsubscribe in `Shutdown`: its callback lives in the DLL.

**Sockets (`nox.JointAttachment`):** after the poses (`Update` and `Preview`), the
child's local transform becomes `offset × jointModel`, split with `Math::DecomposeTRS`.
That overwrites its scale too, so a scaled mesh goes on a grandchild. No pose or no
such joint: the child is left alone.

**Editor:** `nox.Animator` and `nox.JointAttachment` in the Inspector (reflection);
*Debug > Skeletons* (`SkeletonDebug`): a line from each joint to its parent, a marker per
joint and a stub for each leaf, through `IDebugDraw` (shows with debug drawing and
Custom Shapes on); notifies in *Import Settings…*. Scrubbing and a Content Browser
preview are roadmap items.

**In the game** (`game.PlayerAnimation`, `game/src/player_animator.cpp`): on the
entity with the player's `nox.Animator`, three clips. Idle / run from the controller's
horizontal speed with a ±20 % dead zone around `runThreshold`; Attack plays once and
scales movement by `attackMoveScale`; it is over when the Animator's time stops
moving (game code doesn't know clip lengths). The `Hit` notify is logged until hit
detection exists. The sword is a `nox.JointAttachment` on the character's right-hand bone.

**Characters:** the demo's player is Quaternius's *Universal Animation Library*
(Standard, CC0): `models/UAL1_Standard.glb`, one skinned humanoid with its clips in the
same file (Nox has no retargeting, so clips must come with the skin). The in-place
file, not `UAL1_Standard_RM.glb`: there is no root motion yet, and root-motion clips
would pull the mesh away from the character's capsule. Its attack clip (1.53 s) carries
`HitStart` / `HitEnd` around the cut, the run clip `Footstep`s. `blocky_knight.gltf`, a
generated 16-bone box character, stays as the character of `character_test.noxscene`
(its generator was never committed, [Asset provenance](#asset-provenance)). Mixamo was
rejected (redistribution).

**Validation:** checked with a generated validation scene (bind pose, Idle, Run, a
looping Attack, quarter speed, a sword socket) in the editor and a packaged
`nox_game.exe`. The scene was removed in the December 2026 cleanup; its props model
(`animation_validation/props.gltf`) stays because the demo uses it.

### Melee attacks (`game.Attack`)

A game component (not engine): the hack & slash proof. It sits on the entity with the
nox.Animator that plays the attack clip.

| Decision | Choice |
|---|---|
| Hitbox | A **swept shape query**, not a sensor body. The blade is a child under a nox.JointAttachment, and only root entities get bodies; a query needs nothing created, moved or torn down. |
| Fast swings | Every frame the hitbox is swept from last frame's pose to this one (`IPhysics::SweepShape`), so a swing can't skip a target between two samples. The first sweep after the window opens is an overlap. |
| When | Once per frame in `GameModule::Update`, not per fixed step: the blade's pose comes from the animation, which changes once per frame. Known limit: the centre moves in a straight line between two frames. |
| Hit window | The clip's `HitStart` / `HitEnd` notifies (model Import Settings, Clips). After `HitEnd` one closing sweep runs; a window whose `HitEnd` never comes closes after 2 s. |
| Who is hit | Entities from `ShapeHit::userData`, on the layers the component allows (props and enemies by default); never the attacker or its parents; each one at most once per swing, up to `Attack::kMaxHits` (16) per swing. `GameModule` passes a buffer of `kMaxHits`, so one sweep can hit all of them. |
| What a hit does | `damage` from `game.Health` (not below 0, not when invulnerable); a dynamic body gets an impulse away from the attacker, flattened, plus `knockbackUp`. Characters take damage but aren't pushed. |
| Seeing it | The open window is drawn as a red box with debug draw. |

The rules live in `AttackLogic` (`game/src/attack_logic.*`: no input, no game module),
which `engine.tests` compiles directly (`tests/systems/test_attack.cpp`); `GameModule`
feeds it. `character_test.noxscene` has the setup: the player's `body` with an Attack
whose hitbox is the `blade`, a kinematic **Training Dummy** on the Enemy layer with
`game.Health`, and an **Attack Crate**. Checked in the editor and `nox_game.exe`.

### Input

Gameplay code asks about **actions** (`Move`, `Look`, `Jump`, `Attack`), never keys.

| Decision | Choice |
|---|---|
| Where | A separate `engine.input` DLL. `IPlatform` stays the device layer and reports events; `engine.input` turns events and XInput into actions. |
| Action IDs | `InputAction("Jump")`: a `constexpr` FNV-1a hash, the same in every DLL. Only PODs cross the boundary. |
| Action types | `Button` (Pressed / Held / Released), `Axis1D`, `Axis2D`. With several bindings, the strongest wins. An analog value counts as held past 0.5. |
| Snapshot | One per frame (`IInput::Update` after `PollEvents`). Edges come from events, so a press and release inside one frame still gives exactly one Pressed and one Released. The state lives in `engine.input`, so a hot reload loses nothing. |
| Contexts | A stack of action maps; an input bound in an upper context is hidden from the contexts below it. Everything is in `Gameplay` for now. |
| Bindings | Project data, in `settings.Project.Input` as text (format in `input_bindings.hpp`), edited in Project Settings with press-to-bind. Applied when Play starts and at `nox_game.exe` startup. Text that can't be read is skipped with a warning; the rest works. |
| Gamepad | XInput, the first connected pad, loaded at runtime (none means no gamepad). Sticks default to a 0.24 dead zone. Ignored while the window isn't focused. |

- Keys and buttons already held when input is enabled, rebinding happens or focus
  returns are **stale**: ignored until released, so a focusing click never fires `Attack`.
- Disabling input releases every held action once, then reports nothing.
- Losing window focus releases everything held (no stuck keys after Alt+Tab).
- The editor camera still polls the OS directly (`IsKeyDown`).

### Audio

`engine.audio` wraps miniaudio: load an asset once, play many instances with 3D
positions, one listener. Without an audio device it runs as a silent engine instead of
failing, so CI runners and machines without sound still start.

---

## 7. Rendering

`engine.renderer` is a Direct3D 12 renderer. D3D12 types never cross its interface;
native objects are passed as `void*`.

### Renderer code layout

`engine/renderer/src/` holds the code that never touches D3D12 (`upload_ring`,
`frustum`, `light_culling`, `mesh_culling`, `mesh_draw_queue`, `debug_text`,
`debug_line_budget`, `billboard_layout`, `gpu_constants`, `color_math`,
`lighting_math`, `ibl_math`, `environment_constants`, `sky_constants`, `gpu_timing`,
`cascade_math`, `shadow_constants`, `shadow_debug`); it is tested in `engine.tests`
without a GPU.
`src/d3d12/` holds `D3D12Renderer`: one class, implemented across one file per
feature, listed at the top of `d3d12_renderer.hpp`:

| File | What |
|---|---|
| `d3d12_renderer.cpp` | Init / Shutdown, device and swap chain, frame loop, GPU timing, DLL exports |
| `d3d12_renderer_views.cpp` | View targets, `BeginView` / `EndView`, `PresentView` |
| `d3d12_renderer_resources.cpp` | Mesh and texture upload and destroy, material texture binding |
| `d3d12_renderer_mesh.cpp` | Constant ring, mesh and depth prepass pipelines, `DrawMesh`, the mesh queue |
| `d3d12_renderer_environment.cpp` | Environment cube upload and destroy, the BRDF LUT, binding `b3` / `t8` / `t9` |
| `d3d12_renderer_sky.cpp` | The sky pipeline and pass |
| `d3d12_renderer_tonemap.cpp` | Tonemap pipeline, the end of a view's scene phase |
| `d3d12_renderer_outline.cpp` | Selection outline |
| `d3d12_renderer_debug_draw.cpp` | Debug lines and debug text |
| `d3d12_renderer_billboards.cpp` | Billboards |
| `d3d12_renderer_shadows.cpp` | Shadow map array, shadow pipelines, cascades, the shadow pass, binding `b2` / `t6` |
| `d3d12_shader_compile.cpp` | Shader files next to the DLL: path, read, BOM-safe compile |

`d3d12_renderer_types.hpp` has the limits, heap slots and GPU storage structs;
`d3d12_renderer_internal.hpp` what the `.cpp` files share (compile flags, mesh
root-signature slots, shader helpers). Both folders are on the include path, so
includes are by file name only. **Rules:** code that doesn't need D3D12 goes in
`src/` and gets tests; a new pass gets its own `d3d12_renderer_<pass>.cpp`.

### Views

Every frame renders into **views**: offscreen targets (colour + depth) with their own
size. The editor shows them in ImGui panels (Scene view, Game view); `nox_game.exe`
copies one to the window with `PresentView`. `DEFAULT_VIEW` is created at startup, and
the older `BeginOffscreen` / `EndOffscreen` calls use it.

```
BeginFrame
  BeginView(view)      once per view per frame; view mode back to Lit
    SetCamera          before any draw
    SetLighting        before any DrawMesh (RenderSystem::Draw does both)
    SetViewMode        optional: debug view modes
    DrawMesh ...       scene phase: queued (culled, constants written)
    -- scene --        at the first overlay, or at EndView: the queue is recorded,
                       depth prepass then shading, then the sky, into the view's HDR target
    -- tonemap --
    DrawOutline        overlays: straight into the display target, exact colours
    DrawDebugLines
    DrawBillboards     editor icons (Scene view only)
    DrawDebugText      labels, last: on top of the lines
  EndView
  SubmitCommandList    e.g. ImGui (timed as "Editor UI")
  PresentView(view)    optional, hosts without ImGui
EndFrame
```

Each view has an `R16G16B16A16_FLOAT` **HDR target** and an `R8G8B8A8` display target.
Meshes draw linear light into the HDR target; the **tonemap pass** turns it into
display colour (see [Lighting](#lighting)). It runs once per view, lazily: at the first
overlay call, or at `EndView` when there is none. A `DrawMesh` after an overlay is
dropped with one warning, because the scene has already been tonemapped.

### Frame-safety contract

| Call | When |
|---|---|
| `UploadMesh` / `UploadTexture` / `UploadEnvironment` | Any time. Each upload executes and is waited for before it returns. |
| `DestroyMesh` / `DestroyTexture` / `DestroyEnvironment` | Any time. Mid-frame they're deferred to the end of `EndFrame`, because lists recorded this frame may still use them; later draws skip them. |
| `Resize`, `CreateView`, `ResizeView`, `DestroyView`, `SetDebugTextScale` | Outside `BeginFrame` / `EndFrame` only. |

### Meshes and materials

Meshes are drawn by `mesh_shader.hlsl` (`VSMain`, `PSMain`). Its root signature:

| Slot | Register | What |
|---|---|---|
| 0 | `b0` root CBV | `FrameConstants` (272 bytes), once per view: view, proj, view-proj, camera position, point-light count, directional light, ambient sky / ground, view mode |
| 1 | `t0` table | Base colour texture |
| 2 | `b1` root CBV | `DrawConstants` (176 bytes), once per draw: world, normal matrix (inverse-transpose, in a full `mat4`), then the material factors: tint, emissive colour, metallic, roughness, normal strength, occlusion strength, emissive intensity, alpha cutoff, alpha mode |
| 3 | `t5` root SRV | The view's point lights, a `StructuredBuffer` of 32-byte `GpuPointLight` |
| 4–7 | `t1`–`t4` tables | Metallic-roughness, normal, occlusion and emissive textures |
| 8 | `b2` root CBV | `ShadowConstants` (352 bytes), once per view, after its shadow pass ([Shadows](#shadows)) |
| 9 | `t6` table | The shadow map array; a null SRV without one |
| 10 | `t7` root SRV | The draw's joint matrices (vertex shader only, [Skinning](#skinning)); a static draw binds a dummy |
| 11 | `b3` root CBV | `EnvironmentConstants` (176 bytes), once per view ([Environment maps and sky](#environment-maps-and-sky)) |
| 12 | `t8` table | The environment's prefiltered cube; a null cube SRV without one |
| 13 | `t9` table | The BRDF LUT |

Static samplers: `s0` anisotropic wrap (materials), `s1` the shadow map's comparison
sampler, `s2` trilinear clamp (the environment cube and the BRDF LUT).

- **Submeshes:** a mesh with several submeshes is drawn one submesh at a time, each with
  its own material ([Models (glTF)](#models-gltf)).
- **Texture slots:** each of the five tables points straight at the texture's own SRV
  in the renderer's heap; nothing is copied per draw. An empty slot (`INVALID_TEXTURE`)
  binds a 1×1 default that makes it do nothing: white for base colour,
  metallic-roughness, occlusion and emissive, flat `(128, 128, 255)` for the normal
  map. So the shader samples every slot every time, with no branches on "has a
  texture". Bindless (SM 6.6, DXC) was rejected for now; a per-draw descriptor ring
  would be more code for nothing at this scale.
- **Draws are queued, not recorded:** `DrawMesh` culls, writes the draw's constants
  and adds a `MeshDrawItem` (`mesh_draw_queue.hpp`) to the view's queue, with the
  frame constants it saw. The queue is recorded once the scene phase ends
  ([Depth prepass](#depth-prepass)).
- **Two pipelines**, picked per draw by `MeshPipelineFor(material.alphaMode)`
  (`gpu_constants.hpp`): **Opaque** (`PSMain` as written) and **Masked** (`PSMain`
  compiled with `NOX_ALPHA_MASK=1`, which adds the `clip()`). A pixel shader that can
  discard may lose early depth testing on some GPUs, so opaque draws never use one.
  An alpha mode out of range is Opaque. If the Masked pipeline fails to build, Mask
  materials draw as opaque and the log says so.
- **Upload ring:** constants and the light list live in one persistently mapped UPLOAD
  buffer per frame in flight (`UploadRing`, 4 MB), a bump allocator with 256-byte
  alignment, reset in `BeginFrame` after that frame's fence. Root CBVs and the root SRV
  point straight into it, so constants need no descriptors. A full ring skips the
  remaining draws and logs once per frame.
- The C++ layouts are `gpu_constants.hpp`; `static_assert`s and `engine.tests` pin every
  offset, so the HLSL and C++ can't drift apart silently. `MakeDrawConstants` passes
  every factor through `SafeFactor`: NaN becomes the default and values are clamped, so
  a bad value never reaches a pixel.
- HLSL cbuffers use `row_major`; all matrices are row-major with row vectors
  (`p' = p * M`).
- Every colour input is authored in sRGB and decoded before any maths: tints, emissive
  colours and vertex colours in the shader, colour textures by their `_SRGB` view,
  light and ambient colours once per view on the CPU.
- The input layout is the 52-byte `Vertex`: `POSITION`, `NORMAL`, `TEXCOORD`, `COLOR`
  (RGBA8) and `TANGENT` (float4, w = bitangent sign) at offset 36.
- Textures upload with their full mip chain (`UploadTexture(..., srgb, mipCount)`);
  meshes sample through an 8× anisotropic wrap sampler.
- Uploads use their own command allocator and list, never the frame's.
- Shaders are compiled at runtime from files next to `engine.renderer.dll` (found by
  absolute path), so they can be edited without rebuilding. `CompileShaderFile` reads
  them itself and strips a UTF-8 BOM (fxc fails on one), takes optional defines (the
  Masked build), and resolves `#include`s next to the DLL through the same handler.
  Shader files are ASCII.
- Mesh bounds are computed at upload, so picking and culling need no format change.

### Materials (PBR)

Physically based **metallic-roughness** materials: the glTF model, also used by Unreal
and Unity's standard shaders, so glTF materials map 1:1 ([Models (glTF)](#models-gltf)).

**Parameters** (`MaterialData`, `shared/include/assets/nox_mat.hpp`; the renderer's
`Material` in `types.hpp` holds the same factors with texture handles):

| Group | Texture (slot) | Factors | Defaults |
|---|---|---|---|
| Base colour | sRGB (t0) | `baseColor` (packed RGBA8 sRGB; alpha is the material's alpha) | white |
| Metallic / roughness | linear, glTF packing: roughness in G, metallic in B (t1) | `metallic`, `roughness` (perceptual), each × its channel | 0, 0.5 |
| Normal | tangent space, +Y (t2) | `normalStrength` (scales the map's X and Y; 0 = flat) | 1 |
| Occlusion | linear, R channel (t3) | `occlusionStrength` (0 = none) | 1 |
| Emission | sRGB (t4) | `emissive` colour, `emissiveIntensity` (0 = none) | white, 0 |
| Alpha | — | `alphaMode` Opaque / Mask, `alphaCutoff` | Opaque, 0.5 |

An ORM texture (occlusion R, roughness G, metallic B) goes in both the occlusion and
the metallic-roughness slot. Blended (transparent) materials are a backlog item: they
need sorting and their own pass.

**Files:**
- `.noxmat` version 2: JSON with every key, written by the editor in a fixed order
  (`format`, `version`, `baseColor`, `baseColorTexture`, `metallic`, `roughness`,
  `metallicRoughnessTexture`, `normalTexture`, `normalStrength`, `occlusionTexture`,
  `occlusionStrength`, `emissive`, `emissiveIntensity`, `emissiveTexture`,
  `alphaMode`, `alphaCutoff`), so diffs show only what changed. Textures are UUIDs or
  `null`. Unknown keys and out-of-range values are errors (`IsValidMaterial`).
- **Version 1** (`texture`, `tint`) still loads: texture → base colour texture, tint →
  base colour, everything else the defaults. The editor writes version 2 on the next
  Save; nothing is rewritten in bulk.
- `.noxmtl` version 2: one fixed 144-byte record (`NoxMatFile`: five texture
  `AssetID`s and the factors), produced by `MaterialToCooked` and read by
  `MaterialFromCooked`. The registry still reads a 48-byte v1 record. Materials embedded
  in a model are cooked straight to this record, with no `.noxmat`.

**Shading** (`mesh_shader.hlsl` with `lighting_common.hlsl`; CPU copy in
`lighting_math.hpp` and `ibl_math.hpp`, tested in `engine.tests` — change both together):

| Decision | Choice | Why / rejected |
|---|---|---|
| BRDF | Cook-Torrance: GGX distribution, height-correlated Smith-GGX visibility, Schlick Fresnel; Lambert diffuse weighted by `(1 - F)(1 - metallic)`, so diffuse and specular never add up to more light than came in. `F0 = lerp(0.04, baseColour, metallic)`; `alpha = roughness²`, roughness raised to at least 0.045. | Burley diffuse rejected: costs more, looks almost the same. UE4 / Filament is the reference the glTF samples are tuned for. |
| Units | Unchanged from before PBR: `colour × intensity` is what a surface facing the light receives, Lambert without 1/π. The specular term is multiplied by π to match, so lights and exposure didn't need retuning. A rough white dielectric lit head-on reflects 0.97. | Physical units (lux, candela) rejected for now: every scene would need retuning. |
| Edge cases | No specular when the camera is exactly opposite the light (no half vector); N·V clamped to 1e-4; light behind the surface adds nothing. | |
| Normal mapping | Per-pixel TBN from the interpolated normal and the vertex tangent, re-orthogonalised (Gram-Schmidt); bitangent = `cross(N, T) × sign`, where the sign is the tangent's `w` times the sign of the world matrix's determinant (mirrored instances). A degenerate tangent falls back to the vertex normal. `PerturbNormal`. | Shader-derivative tangents rejected: baked normal maps assume MikkTSpace. |
| Occlusion | `lerp(1, texture.r, strength)`, applied to ambient light only, never to direct light. | |
| Emission | `texture × colour × intensity`, added after lighting; not occluded. | |
| Ambient | **With an environment map:** image-based lighting, the split sum with SH9 diffuse, the prefiltered cube and the BRDF LUT with multi-scatter compensation (`AmbientLightingIbl`, [Environment maps and sky](#environment-maps-and-sky)). **Without one:** the sky / ground hemisphere is the environment: diffuse ambient is the hemisphere at the normal; specular ambient is the hemisphere along the reflection, bent towards the normal as roughness rises (`SpecularDominantDir`, Frostbite), weighted by Karis' analytic split-sum `EnvBrdfApprox` (clamped to 0–1). Either way diffuse gets `(1 - env)`, so a white dielectric in a uniform environment reflects exactly that environment, and occlusion darkens diffuse fully and specular through `SpecularOcclusion` (Lagarde). | The hemisphere path keeps `EnvBrdfApprox` so scenes without a map look exactly as before; its known limit is that the analytic fit loses energy on rough metals (darker than in the glTF viewer). Moving it to the LUT is a backlog item. |
| Alpha mask | In Mask mode, a pixel whose alpha (texture × vertex colour × tint) is below the cutoff is discarded, in every view mode, in the Masked pipeline only. | |

**Validation:** checked with a generated scene (a 5 × 5 sphere grid over roughness and
metallic, a normal-mapped sci-fi panel, an emissive sphere, an alpha-masked fence, a sun
and two point lights). The scene, its generator and most of its materials were removed
in the December 2026 cleanup; the four materials the demo uses stay in
`materials/pbr_validation/`.

### Frustum culling

`DrawMesh` skips a mesh whose bounds lie outside the open view's camera, in every
host, with no change to game code or `RenderSystem`. A culled mesh writes no
constants and records no draw.

| Decision | Choice | Why / rejected |
|---|---|---|
| Where | Inside the renderer: `SetCamera` builds the view's frustum, `DrawMesh` tests the mesh's local bounds under its world matrix. | No `IRenderer` change for hosts. Culling in `RenderSystem` rejected: it would query bounds per draw and redo the camera maths per view. |
| Test | The local AABB as an oriented box (exact for rotation, scale and shear) against the six planes. Conservative: a box near a frustum corner may still draw; nothing visible is ever culled. Non-finite bounds or matrices are never culled. | |
| No camera yet | `BeginView` and `BeginFrame` clear the frustum; until the view's `SetCamera` nothing is culled, so a view never culls with another view's camera. | |
| Outline | Not culled: one entity, and an off-screen outline draws nothing anyway. | |
| Switch | `SetFrustumCulling(bool)`, on at startup; the Performance panel's checkbox, for comparing. **Not saved.** | A saved setting rejected: too easy to leave off by accident. |
| Stats | `GetCullingStats`: meshes submitted, drawn and culled in the last finished frame, summed over the views. The Performance panel shows them (`Meshes 42 drawn of 120 (78 culled, 65%)`). | |

**Code** (no D3D12, tested in `engine.tests`):
- `frustum.hpp/.cpp`: `Frustum::FromViewProj` (Gribb/Hartmann planes, normalised; a
  degenerate plane culls nothing), `IntersectsSphere`, `IntersectsBox`. Light culling
  uses the same class, so there is one plane-extraction routine.
- `mesh_culling.hpp`: `MeshCuller`, the decision and counters `D3D12Renderer` uses
  (`BeginFrame`, `ResetView`, `SetViewProj`, `ShouldDraw`).
- `culling_summary.hpp` (editor): the Performance panel's line, without ImGui.

`RecordingRenderer` records the switch but culls nothing, so tests still see every
`DrawMesh`.

### Depth prepass

Every view draws its meshes' **depth first**, then shades them with depth test `EQUAL`,
so each visible pixel runs the light loop once, however many surfaces cover it. It is
also the depth-only pipeline shadows reuse.

| Decision | Choice | Why / rejected |
|---|---|---|
| Feeding two passes | A draw queue per view (`MeshDrawQueue`). `DrawMesh` culls, writes the constants into the upload ring and queues a `MeshDrawItem` (mesh, index range, frame-constants / lights / draw-constants addresses, the material's texture handles and alpha mode). `TonemapCurrentView` (the first overlay or `EndView`) records the queue: depth, then shading, from the same items. Each item keeps the frame constants it was queued with, so `SetCamera` / `SetViewMode` between draws still works. | `RenderSystem` drawing twice with a pass flag rejected: an `IRenderer` change every host would see. Two lists recorded side by side rejected: more lists and barriers for nothing. |
| Depth pipelines | Opaque: `VSMain` only, no pixel shader, no colour target. Masked: `VSMain` + `PSDepthMask` (base colour alpha and the clip, the same maths as `PSMain` and `PSMask`), so cut-out pixels write no depth. Chosen by `DepthPipelineFor(alphaMode)`. | |
| Shading pipeline | `PSMain` without the clip, depth `EQUAL`, no depth write, for **every** material (`ShadingPipelineFor(alphaMode, prepass)` gives `Equal`). A Mask material's holes already fail `EQUAL`, so it needs no clip and keeps early-Z. Without the prepass `ShadingPipelineFor` gives the old Opaque / Masked pipelines. | |
| Identical depth | Every pipeline uses the same `VSMain` bytecode and input layout, and its position maths is `precise`, so the prepass, the shading pass and the outline mask get bit-identical depth. | `LESS_EQUAL` rejected: it would hide a mismatch instead of showing it as missing pixels. |
| Switch | `IRenderer::SetDepthPrepass(bool)`, on by default. A project setting, `settings.Project.Rendering` → `depthPrepass` (on), applied at startup by both hosts (`ProjectSettings::ApplyRendering`). The editor re-applies it only when it **changes** (`RenderingSettingsSync`, `editor/src/app/`), so the Performance panel's checkbox overrides it for the session (not saved). `nox_game.exe --depth-prepass on\|off`. | A user setting rejected: the packaged game would render differently per machine. |
| Fallback | If any of the three prepass PSOs fails to build, the renderer logs "depth prepass unavailable - single pass" and always draws in one pass. | |
| Timing | `RenderPass::DepthPrepass` (7) and `RenderPass::Shading` (0, the old `Scene`, still an alias). With the prepass off, Depth prepass is 0. | |
| Sorting | None yet. A front-to-back sort of the prepass by bounds centre is the follow-up if prepass overdraw shows. | |

The depth pass binds no colour target; the HDR target is bound again for shading.
Overlays (outline, billboards, debug lines and text) are unchanged: they test against
the same depth buffer. Validated visually (every view mode, cut-outs, outlines, the
packaged game); no before / after GPU numbers were recorded.

**Code:** `mesh_draw_queue.hpp` (tested), `DepthPipelineFor` / `ShadingPipelineFor` in
`gpu_constants.hpp` (tested), `D3D12Renderer::RecordMeshQueue` / `RecordMeshPass` /
`CreateDepthPrepassPipelines` (`d3d12_renderer_mesh.cpp`), `PSDepthMask` in
`mesh_shader.hlsl`.

### Skinning

Skinned meshes are drawn by the same passes as static ones, with their joints applied
in the vertex shader ([Skeletal animation](#skeletal-animation) has the data side).

| Decision | Choice | Why / rejected |
|---|---|---|
| Vertex data | `UploadMesh` takes an optional skin stream (`NoxSkinVertex`): a second vertex buffer, slot 1, `BLENDINDICES` (R8G8B8A8_UINT) and `BLENDWEIGHT` (R8G8B8A8_UNORM). `GPUMesh::Skinned()`. | One fat vertex rejected: static meshes would pay for it. |
| Joints | `DrawMesh(..., joints, jointCount)` copies up to `MAX_SKIN_JOINTS` (256) matrices into the upload ring per draw; `t7` (root slot 10, vertex only) points at them as a `StructuredBuffer` of `row_major float4x4`. | A per-entity GPU buffer rejected: the ring is reset every frame anyway. |
| Shader | `VSMain` compiled with `NOX_SKINNED`: position, normal and tangent go through the weighted joint matrices, then on as before. | |
| Pipelines | Every mesh pipeline (shading, depth prepass, shadow pass) has a **skinned twin** (`CreateSkinnedVariant`) built from the same state, so the prepass and `EQUAL` shading still match exactly. A twin that fails to build falls back to the static pipeline (bind pose), logged at Init. | |
| When skinned | A draw goes skinned only when it has joints, its mesh has a skin stream and the twin exists (`DrawsSkinned`); otherwise it draws static, in the bind pose. | |
| Culling | `nox::render::SkinnedBounds`: the bind box moved by every joint of the pose. | |
| Outline | Static for now: the selection outline of an animated mesh shows its bind pose (an open item). | |

`RecordingRenderer` records each draw's joints, so tests see what `RenderSystem` passed.

### Lighting

Plain **forward** shading: every pixel of every mesh runs the light loop. Clustered
forward is the upgrade path; it would change how the light list is built, not the loop.

**Components** (structs in `shared/include/core/lighting.hpp`, reflection in
`engine/scene/src/components/`):

| Component | Fields | Notes |
|---|---|---|
| `nox.DirectionalLight` | colour, intensity, cast shadows, depth bias, normal bias | Travels along the entity's world -Z (rotate the entity to aim it). Only one is used: the lowest `EntityID`. The biases are in shadow-map texels ([Shadows](#shadows)). |
| `nox.PointLight` | colour, intensity, range | At the entity's world position (children follow their parent). |
| `nox.Environment` | sky colour, ground colour, ambient intensity, exposure (EV), environment map, IBL intensity, sky intensity, rotation (degrees around +Y), show sky | Scene-wide settings on one entity; the lowest `EntityID` wins, none means the defaults. The sky / ground colours light the scene when there is no environment map ([Environment maps and sky](#environment-maps-and-sky)). Fog goes here later. |

Colours are packed RGBA8 sRGB, edited with the colour picker like material tints.

**Collection:** `RenderSystem::CollectLighting` builds a world-space `SceneLighting`
each frame (it also counts each component type) and `RenderSystem::Draw` hands it to
`IRenderer::SetLighting`, with the environment map's current handle looked up in the
`EnvironmentRegistry`. The renderer copies the point lights and, per view, culls
them against the frustum (sphere vs. planes, `Frustum::IntersectsSphere`) and keeps the
**nearest 64** (`kMaxPointLightsPerView`, `light_culling.cpp`).

**Shading** (`lighting_common.hlsl`, CPU copy `lighting_math.hpp`):
- `Brdf(n, v, l, surface)`: the GGX BRDF of [Materials](#materials-pbr), times N·L.
- `AmbientLighting(n, v, surface, ao, sky, ground)`: diffuse and specular hemisphere
  ambient ([Materials](#materials-pbr)). With an environment map, `AmbientLightingIbl`
  instead ([Environment maps and sky](#environment-maps-and-sky)).
- Point falloff: inverse square, windowed to exactly 0 at the range (UE4):
  `saturate(1 - (d/r)^4)^2 / (d^2 + 1)`. Exactly 0 at the range is what makes culling by
  range correct.
- Hemisphere: ground colour facing down, sky colour facing up, blended on the
  direction's Y.
- Units: colour × intensity is what a surface facing the light receives (no 1/π on
  diffuse). A white rough surface facing a sun of intensity 1 gets about 1.0 before
  the tonemap.

**Tonemap** (`tonemap.hlsl`, CPU copy `color_math.hpp`): exposure `2^EV`, then
Narkowicz's fitted ACES curve (negative input clamped first), then the exact sRGB
encode. The fit runs a little bright, so scenes look right at roughly sun 1, ambient
0.3; those are the component defaults (point light 2). Swapping the curve (Hill's ACES fit, AgX, Khronos PBR Neutral) means changing
`AcesFitted` in both files.

**Editor warnings:** several directional lights or several environments give a warning
toast once when it starts (`RenderSystem::LightingWarningTracker`), again after it was
fixed and comes back, and when a scene that has it is opened.

**Debug view modes** (`ViewMode`, `view_mode.hpp`), per view: `IRenderer::SetViewMode`
after `BeginView`, which resets it to Lit. The value is `FrameConstants::viewMode`, and
it is what the editor state stores, so the numbers never change; new modes go at the
end.

| Mode | Value | Shows | Tonemap |
|---|---|---|---|
| Lit | 0 | The normal image | Yes |
| Base Colour | 1 | Albedo: texture × vertex colour × tint (was "Unlit") | No: exact colours, sRGB encode only |
| Lighting Only | 2 | The lighting on a white surface | Yes |
| Normals | 3 | World shading normals, normal maps included, `n * 0.5 + 0.5` | No |
| Roughness | 4 | Perceptual roughness (factor × texture) as grey | No |
| Metallic | 5 | Metallic (factor × texture) as grey | No |
| Ambient Occlusion | 6 | Occlusion (texture, by strength) as grey | No |
| Shadow Cascades | 7 | Which shadow cascade covers each pixel, darker in shadow ([Shadows](#shadows)) | No |

The grey modes write the linear form of the value, so after the sRGB encode the shade
on screen *is* the value (black 0, white 1). The sky is drawn in Lit and Lighting Only
only; the other modes keep the plain background. The Scene and Game view toolbars each
have a dropdown (the material channels and Shadow Cascades after separators), kept in
`.nox/editor_state.json`;
`nox_game.exe --view-mode <lit|base-color|lighting-only|normals|roughness|metallic|ao|shadow-cascades>`.
The old name `unlit` still parses as Base Colour.

### Environment maps and sky

One HDR image lights the scene (image-based lighting, IBL) and is drawn behind it, set
on `nox.Environment`'s **Environment Map**. A scene without one keeps the hemisphere
ambient and looks exactly as before.

| Decision | Choice | Why / rejected |
|---|---|---|
| Source | Radiance `.hdr` only, equirectangular (exactly 2:1), read with `stbi_loadf`. Image centre is −Z, +X is at u = 0.75. `AssetType::Environment`, with a `.meta` like textures. | `.exr` needs tinyexr; backlog. Poly Haven publishes every HDRI as CC0 `.hdr`. |
| Cooked format | `.noxenv` (`nox_env.hpp`): 160-byte header (magic, version, `AssetID`, face size, mip count, format, 27 SH floats), then the cube in `R11G11B10_FLOAT`, **face-major** (face × mipCount + mip: D3D12's subresource order, so the upload is one copy per subresource). Mips stop at 8×8. | `RGBA16F` rejected: twice the size (a 512 cube with mips: ~17 MB vs ~8.4 MB). `R9G9B9E5` is the fallback if the sky ever bands. |
| Prefiltering | In the cooker, on the CPU, multithreaded (`environment_cook.cpp`): equirect → cube for mip 0; mip m is GGX-prefiltered for roughness m / (mipCount − 1). Mip 0 is unfiltered and **doubles as the sky**. About 3 s for a 2k image at face size 512, cached like every cook. | Compute shaders at load time rejected: harder to test, a load-time cost in `nox_game.exe`. Revisit for runtime-changing environments. |
| Diffuse | **SH9** irradiance, projected and cosine-convolved (÷π) in the cooker, evaluated in the shader. Band weights (1, 0.86, 0.8) against ringing from a strong sun, so it never goes negative (`softenIrradiance`). | A Hanning window was tried and still went negative. An irradiance cube: one more texture for no visible gain. |
| Specular BRDF | A **BRDF LUT** (`GenerateBrdfLut` in `ibl_math.hpp`; 128², `R32G32_FLOAT`, N·V across, roughness down), built once at renderer `Init`, plus **multi-scatter compensation** `1 + F0 (1/Ess − 1)` with Ess = A + B, so rough metals keep their energy. Used only in the IBL path. | `EnvBrdfApprox` rejected for IBL: its energy loss on rough metals is what this fixes. |
| Rotation | `rotation` (degrees around +Y) turns the **lookup direction**, for the cube and the SH alike (`EnvironmentLookupDir`): instant, no recook, no SH rotation. | Rotating the SH on the CPU: more code for the same result. |
| One per view | `SceneLighting` carries the map's handle and settings; the renderer binds one environment per view. Not loaded (yet): `hasEnvironment` is 0 and the hemisphere lights that view, never a black scene. | |

**Settings** (`.meta`, per asset): `faceSize` (power of two, default 512), `sampleCount`
(prefilter samples per texel, default 256), `clampRadiance` (0 = off; caps very bright
texels such as the sun, against fireflies), `softenIrradiance`.

**Component fields** (`nox.Environment`): `environmentMap` (none = hemisphere),
`iblIntensity` (IBL diffuse + specular, default 1), `skyIntensity` (the visible sky only,
default 1), `rotation` (degrees), `showSky` (default on). Exposure applies to both.
Missing fields in older scenes take their defaults (the reflection rule), so
`.noxscene` stays at version 4.

**Loading:** `EnvironmentRegistry` ([Registries and hot reload](#registries-and-hot-reload));
`EnvironmentLoader` checks the header against the asset before upload.

**Renderer** (`d3d12_renderer_environment.cpp`):
- `UploadEnvironment`: a 6-slice `Texture2D` array with every mip and a `TEXTURECUBE`
  SRV at `ENVIRONMENT_SLOT_BASE + handle` (16 slots, `MAX_ENVIRONMENTS`); a null cube SRV
  at `ENVIRONMENT_NULL_SLOT` for views without one. `DestroyEnvironment` mid-frame is
  deferred like textures.
- The LUT at `BRDF_LUT_SLOT` (a null SRV first, so `t9` is valid even if it fails; a
  failed LUT turns IBL off, logged).
- `BindEnvironment`, once per view right after the shadow bindings: `EnvironmentConstants`
  (`environment_constants.hpp`, 176 bytes: SH as 9 `float4`, `hasEnvironment`, `maxLod`,
  intensity, rotation cos / sin) at `b3`, the cube at `t8`, the LUT at `t9`, sampled with
  `s2` (trilinear clamp; D3D12 cubes filter across faces, no seam fix-up).

**Shading** (`AmbientLightingIbl` in `lighting_common.hlsl`; CPU copy `ibl_math.hpp`,
tested — change both together): the split sum of the hemisphere path with three
ingredients swapped — diffuse from the SH at the normal; specular from the cube along
`SpecularDominantDir` at mip roughness × (mipCount − 1); the BRDF from the LUT with
multi-scatter. Occlusion and `SpecularOcclusion` as before, × `iblIntensity`. `PSMain`
takes it when `hasEnvironment` is set, else `AmbientLighting`.

**Sky pass** (`d3d12_renderer_sky.cpp`, `sky.hlsl`, `sky_constants.hpp`):

| Decision | Choice | Why / rejected |
|---|---|---|
| Where | Recorded in `TonemapCurrentView` after the mesh queue, before the tonemap, into the HDR target: exposure and ACES apply to it like everything else. Also in a view with no meshes. Timed as part of Shading. | |
| Which pixels | One full-screen triangle at depth 1, depth `LESS_EQUAL` against the cleared depth, no depth write: only pixels no mesh covered pass. | `EQUAL` (the roadmap's plan) works too, but `LESS_EQUAL` at exactly 1.0 is the same and needs no special case. |
| Direction | Per pixel from the inverse of **view without translation** × projection (`SkyDirection`, the shader's maths on the CPU, tested), so moving never moves the sky. Then the rotation, then mip 0 × `skyIntensity`. | |
| When | `showSky` on, the map loaded, and the view mode Lit or Lighting Only (`ShouldDrawSky`). Otherwise the clear colour, as before. | |
| Fallback | A sky pipeline that fails to build is logged once; IBL still lights the scene. | |

**Editor:** the field takes a drag of one Environment asset from the Content Browser
(globe icon) or the asset combo; the Inspector's line under `nox.Environment` says
whether the map is loading, loaded, missing (the hemisphere is used) or failed to load
(`environment_status.hpp`). The cook's errors (not 2:1, unreadable) are in the Console.

**Maps:** the demo uses a CC0 Poly Haven sky (`environments/environment.hdr`,
[Asset provenance](#asset-provenance)). The two generated test maps (an outdoor sky with
direction markers, a studio) were removed in the December 2026 cleanup.

### Shadows

The directional light casts **cascaded shadow maps** onto every mesh. Point lights and
the ambient are never shadowed. Only the lowest-`EntityID` directional light is used
([Lighting](#lighting)), so there is at most one shadowed light.

| Decision | Choice | Why / rejected |
|---|---|---|
| Technique | Cascaded shadow maps, 1–4 cascades (default 3), one shared `Texture2DArray` (`R32_TYPELESS`: D32 to render, R32 to sample), one slice per cascade, 2048² by default. | One map for the whole view rejected: blurry up close or far too short. Per-view maps rejected: the views render one after another, so they share it. |
| Splits | Practical split scheme, λ 0.7 (log / uniform blend), up to the shadow distance (60 m). Each cascade's last 10% blends into the next; the last fades out, so shadows never end in a line. | |
| Fit | A **bounding sphere** around each cascade's slice of the view frustum, in a light-aligned orthographic box, its centre **snapped to whole texels**. The box reaches `kCasterReach` (500 m) towards the light, so casters outside the view still land in it. | Fitting the box to the slice rejected: it changes size as the camera turns, and edges shimmer. The sphere wastes some resolution but never moves except in whole texels. |
| Casters outside the view | `DrawMesh` tests every mesh against the camera (visibility, what the culling stats count) **and** each cascade's caster volume (`CascadeCasterMask`). Outside the camera but in a caster volume: queued for the shadow pass only (`MeshDrawItem::visible` false, `shadowCascades` bits set; `ClassifyDraw`). | A separate caster query in `RenderSystem` rejected: the renderer already sees every draw. |
| Opting out | `nox.Mesh` → `castShadows` (on); `nox.DirectionalLight` → `castShadows` (on). | |
| The pass | `RenderPass::Shadows`, recorded at the start of each view's scene phase, before the depth prepass: every slice cleared, then each cascade's casters with the cascade's matrix as `gViewProj` (a copy of the view's `FrameConstants`). The map rests in `PIXEL_SHADER_RESOURCE`; the view's own list moves it to `DEPTH_WRITE` and back. | |
| Pipelines | `VSMain` with no colour target; Opaque without a pixel shader, Masked with `PSDepthMask` (cut-out shadows). **No culling**: a box's far wall fills the texels along its silhouette; with back faces culled, a texel-wide lit line showed between a box and its shadow. **Depth clip off**: casters between the light and a cascade are flattened onto its near plane ("pancaking"). All four shadow PSOs take their rasterizer state from `ShadowRasterizerState()` (`d3d12_renderer_internal.hpp`), which `test_shadow_pass.cpp` pins (cull none, depth clip off, the bias and its clamp), so the shadow-gap fix can't silently revert. | |
| Bias | Rasterizer slope-scaled bias **1.0, clamped at 1e-4** (about 5 cm of a cascade's ~500 m depth range): without the clamp, faces almost parallel to the light (a box's sides under a high sun) were pushed out of the map and the shadow started a gap away from the box. Plus the **receiver** offsets on the light, in texels of the cascade being read: depth bias (towards the light) and normal bias (along the geometric normal), both **1.0** by default, 0–10. | Constant rasterizer bias rejected: in a D32 map its size depends on depth. Texels keep the bias looking the same in every cascade. |
| Filtering | A static comparison sampler (`s1`: bilinear, `LESS_EQUAL`, white border = lit), so every tap is hardware 2×2 PCF; the kernel is 1, 3×3 or 5×5 taps (Hard / PCF 3×3 / PCF 5×5, default 3×3). | Wider soft shadows (PCSS) rejected for now. |
| Receiving | `cbuffer Shadow : register(b2)` (`ShadowConstants`, 352 bytes, `shadow_constants.hpp`), bound **once per view after its shadow pass**, so receivers read exactly the matrices the map was rendered with; the shadow map at `t6` (a null SRV without one). `ShadowFactor` in `mesh_shader.hlsl` multiplies the directional light only, in Lit and Lighting Only. | Growing `FrameConstants` rejected: the shadow pass would copy it per cascade, and a second `SetCamera` in a view could give receivers other matrices than the map. |
| Settings | `settings.Project.Rendering`: `shadows` (on), `shadowCascades`, `shadowResolution` (512–4096, a power of two), `shadowDistance`, `shadowSplitLambda`, `shadowFilter`; applied like the depth prepass (`ProjectSettings::ApplyRendering`, `RenderingSettingsSync`). `IRenderer::SetShadowSettings` clamps (`ShadowSettings::Clamped`). A new resolution or cascade count recreates the map at the next `BeginFrame` (after `WaitForGPU`: rare); shadows off frees it. | |

Skinned meshes cast animated shadows ([Skinning](#skinning)). **Not covered yet:**
point-light shadows are a backlog item. An environment map's sun is not shadowed: a
scene that wants a shadowed sun also has a directional light, and lowers `iblIntensity`
or uses an HDRI with the sun clamped (`clampRadiance`).

**Tools:**
- View mode **Shadow Cascades** (7): each pixel in its cascade's colour (red, green,
  blue, yellow), a quarter as bright where fully shadowed, grey with no cascade.
- Scene view **Show > Shadows > Cascades (Game Camera)** (not saved): the Game camera's
  cascades as boxes in the same colours, from `IRenderer::GetShadowCascadeBounds`,
  computed with the current settings.
- The **Shadows** row in the Performance panel; `nox_game.exe --shadows on|off`.

**Validation:** checked with a generated scene (boxes in contact and floating 5 cm,
thin poles out to 60 m for peter-panning, seams and the fade, an alpha-masked fence, a
ramp, a 200 m ground for acne); shimmer by panning slowly. The scene was removed in the
December 2026 cleanup.

**Code** (no D3D12, tested in `engine.tests`): `cascade_math.hpp/.cpp` (splits, the
light view, stable fit, caster volumes, selection, blend, fade), `shadow_constants.hpp`
(the `b2` layout, the lookup position; the shader's cascade choice is checked against
`cascade_math`), `shadow_debug.hpp` (cascade boxes), `mesh_draw_queue.hpp` (visible /
shadow-only items). D3D12: `d3d12_renderer_shadows.cpp`.

### Selection outline

A mask-and-edge technique with a constant pixel width at any distance:

1. **Mask pass:** reuses the mesh vertex shader (bit-identical depth, so no
   z-fighting) with `mesh_shader.hlsl`'s `PSMask`: one channel marks the visible parts
   (depth-tested), the other the whole silhouette. `PSMask` reads the same draw
   constants and base colour texture as the scene pass and clips an alpha-masked
   material's cut-out pixels, so the outline follows the cut-out shape.
2. **Edge pass:** a full-screen triangle; every pixel outside the silhouette searches a
   disc for it and draws the outline, dimmed where the selection is hidden.

The editor passes every selected entity's meshes in one `DrawOutline` call
(`SelectionOutline`, each entity once), with each mesh's material
(`IRenderer::DrawOutline`'s optional `materials`; without them every mesh is outlined
as opaque). The selection is therefore **one shape**: where two selected objects
overlap, there is no outline between them (as in Unity and Unreal). The Scene view
resolves the materials as `RenderSystem` does, so it needs the texture registry
(`SceneViewPanel::SetTextureRegistry`).

### Debug lines

`IRenderer::DrawDebugLines(points, count, color, depthTest)` draws a line list in one
colour, as an overlay.

- **Two PSOs** that differ only in `DebugLineDepthState(depthTest)`
  (`d3d12_renderer_internal.hpp`): depth off (always visible, e.g. colliders) or
  `LESS_EQUAL` like the mesh PSO; neither writes depth, so lines never hide each other.
- **Budget:** `MAX_DEBUG_LINE_VERTS` points per frame, shared by all views, in one
  persistently mapped upload buffer per frame in flight. `DebugLinePointsToDraw`
  (`debug_line_budget.hpp`) keeps whole segments only and cuts a call to what is left.
- Both are tested without a GPU in `test_debug_draw_lines.cpp`, with a before-`Init`
  call on the real renderer.

### Debug text

`IRenderer::DrawDebugText(anchor, text, color, depthTest)` draws one line of text at a
world-space point, inside the view, in every host (Scene view, Game view, `nox_game.exe`).

- **Font:** JetBrains Mono Regular (OFL), monospace so changing numbers don't jitter.
  It lives in `engine/renderer/resources/fonts/` with its licence, is copied next to
  `engine.renderer.dll` and found there by absolute path, and is packaged. Missing font:
  one warning, debug text is off, nothing else changes.
- **Atlas:** ASCII 32-126 baked with `stb_truetype` into one R8 texture at
  16 px × `SetDebugTextScale` (the editor passes its DPI scale, the runtime keeps 1).
  A new scale rebakes it, so text is only ever drawn at the size it was baked at and
  stays sharp. The atlas SRV has a fixed slot after the outline masks in the texture
  heap. Other characters draw as `?`; text is cut at 63 characters.
- **Layout** is pure CPU code (`debug_text.cpp`, tested in `engine.tests` without a GPU):
  centred on the anchor, every quad on whole pixels.
- **Drawing:** one instance per glyph plus one for its 1 px black shadow; the vertex
  shader projects the anchor, snaps it to a pixel and adds the glyph's pixel offset, so
  the size is constant at any distance and **every pixel has the anchor's depth**: a
  label is hidden or shown whole, never cut by a nearby surface. The anchor is pulled
  5 cm towards the camera so a label on a surface doesn't z-fight with it. Two PSOs like
  debug lines (depth off; depth test without write), alpha-blended, point sampling.
- **Budget:** `MAX_DEBUG_TEXT_GLYPHS` per frame, shared by all views; a label that
  doesn't fit is dropped whole.
- **Screen text:** `DrawScreenText(x, y, text, color)` draws top-left aligned text in
  pixels from the view's top-left, never depth tested. Same font, atlas, budget and
  shader: an identity view-projection makes the anchor its own NDC position, and
  `LayoutDebugText` takes `TextAlign::TopLeft`. `GetDebugTextLineHeight()` spaces lines.

### Draw call count

`IRenderer::GetDrawCallCount()` is every `Draw*Instanced` the renderer recorded in the
last finished frame (shadows, prepass, shading, sky, tonemap, outline, debug lines and
text, billboards); ImGui is not counted. `BeginFrame` moves the running count to the
last-frame count.

### Billboards

`IRenderer::DrawBillboards(texture, items, count, hiddenAlpha)` draws camera-facing
icons from one texture: the editor's light and camera icons
([Billboards and gizmos](#billboards-and-gizmos)). The renderer knows nothing about
what the texture holds; each `Billboard` (`shared/include/core/billboard.hpp`) is a
world position, a size in pixels, a UV rect and a tint.

- **Same technique as debug text:** one instance per item, a 4-vertex strip built in
  the vertex shader. The anchor is projected, snapped to a whole pixel and pulled 5 cm
  towards the camera; the square is added in pixels, so the size is constant at any
  distance and every pixel has the anchor's depth. An item behind the camera isn't drawn.
- **Two passes, neither writes depth:** the parts behind scene geometry first (depth
  `GREATER`, alpha × `hiddenAlpha`, skipped at 0), then the visible parts (`LESS_EQUAL`,
  full alpha). The same "hidden" look as the selection outline.
- Linear-clamp sampling (the drawn size need not match the baked cell), alpha-blended.
  The texture is the caller's (`UploadTexture`, linear for an icon atlas); an invalid or
  destroyed one draws nothing.
- **CPU half** in `billboard_layout.hpp` (no D3D12, tested in `engine.tests`): whole-pixel
  squares (an odd size puts the extra pixel right / below), size 1–512, skipped items
  (non-finite position, alpha 0), budget clamping.
- **Budget:** `MAX_BILLBOARDS` (4096) per frame, shared by all views; items past it are
  dropped. Its own pass in the GPU timings.
- The code is in `d3d12_renderer_billboards.cpp` ([Renderer code layout](#renderer-code-layout)).

### Debug drawing

`engine.debugdraw` owns everything debug-visual: shapes queued from anywhere during the
frame (lines, boxes, spheres, capsules, sweeps, frustums, labels, timed shapes) and the
physics collider overlay. It draws through `IRenderer::DrawDebugLines` and, for labels,
`IRenderer::DrawDebugText`; the physics module only exposes data (`GetDebugBodies`).
With several views, `Draw()` runs per view and `Advance(dt)` once per frame, so timed
shapes age once.

- Labels honour `DebugDrawOptions::depthTest` like every shape (default off: always
  visible); X-ray turns it off for labels too. Labels that belong to a place in the
  level (signs, gates, markers) pass `.depthTest = true`; read-outs that follow the
  player don't.
- The editor draws no labels of its own: what the views show is what the renderer drew.
  `GetLabels()` stays for tools that want to list them.
- The Scene view's light and camera gizmos don't go through this module: they call
  `DrawDebugLines` directly, so the Game view's Debug toggle never shows them.

### Debugging

In Debug builds the D3D12 debug layer is on, and shutdown ends with
`ReportLiveDeviceObjects` (CLion's Debug console). Every device object is released
before the device.

**GPU timing:** timestamp queries, read back in `BeginFrame` for the same frame slot, so
the CPU never waits on the GPU.
- Frame time (`GetLastGPUFrameTimeMs`): the first timestamp of the frame to the last.
- Per pass (`GetPassTimings`, the Performance panel's "GPU passes" table, in frame
  order `kRenderPassFrameOrder`): Shadows, Depth prepass, Shading (the sky included),
  Tonemap, Outline, Debug lines, Debug text, Billboards and Editor UI, summed over the
  views and averaged over 30 frames. Each view writes a timestamp whenever its pass
  changes ("marks", `gpu_timing.hpp`); a pass's time is the sum of its intervals, and an
  end mark keeps the gaps between views out. Lists handed to `SubmitCommandList` are
  already closed, so they are timed by two one-query lists around them. At most 64
  marks a frame; a pass mark always leaves room for its view's end mark. "Other" in the
  panel is what no pass covers: back-buffer clear, barriers, gaps between lists.
- With the depth prepass on, Shading is almost all lighting; compare it in Lit and Base
  Colour for the light loop's cost.

---

## 8. Runtime and packaging

### `nox_game.exe`

The standalone runtime plays the game with no editor code: no ImGui, no asset watcher,
no scripting DLL. CMake fails the configure if it links anything editor, ImGui or cooker.

**Boot:** project settings → `EngineHost` (window title, size and full screen from
project settings; no scripting) → `game.dll`, loaded directly → startup scene →
unresolved components resolved → assets requested → `PlaySession::Begin`. Each frame
draws through the scene's primary camera into a view and presents it. No primary
camera means a black window and one warning. Exit code 0, or 1 with the reason logged.

**Content root:** the folder holding `project.noxproject`, with `scenes/` and
`assets/<uuid>.*` under it. A post-build step lays this out in `bin/`, so
`nox_game.exe` runs straight from the build.

**Command line:** `--project <dir>`, `--scene <path>`, `--frames <n>` (exit 0 after n
frames, for CI), `--debug-draw`,
`--view-mode <lit|base-color|lighting-only|normals|roughness|metallic|ao|shadow-cascades>`,
`--depth-prepass <on|off>` and `--shadows <on|off>` (override the project settings; the
other shadow settings stay the project's), `--stats` (start with the stats overlay on),
`--plugins` (load the DLLs in `game_plugins/`), `--log-file` (write `logs/nox_game.log`).

**Stats overlay:** F3 toggles it (read straight from the keyboard while the window has
focus, no input action; never saved). Five lines, top left, drawn after the scene:
FPS and CPU frame time, GPU time, physics time and steps per frame, draw calls and
meshes drawn / submitted / culled, entities and bodies. `StatsOverlay`
(engine.systems, no GPU, no clock: tested on pushed frame times) averages times over
0.5 s with the slowest frame as "worst", changes the text 4 times a second, and shows
counts from the newest frame. Physics time comes from `PlaySession::LastPhysicsMs()` /
`LastPhysicsSteps()`, the fixed steps of the last frame. The editor keeps its
Performance panel instead.

### Demo (`demo_arena.noxscene`)

The v0.1.0 demo and the project's startup scene: an arena with PBR materials (the
`scifi_panel` set), the Poly Haven sky and a shadowed sun; the Quaternius player with
the third-person camera and the attack ([Melee attacks](#melee-attacks-gameattack));
Lantern set dressing, physics props and a training dummy. Every asset it uses is CC0
or project-original ([Asset provenance](#asset-provenance)).

It was accepted by a playtest of the **packaged release build**, run as a player would:
boot warnings, movement and camera, combat (one hit per swing, knockback, health),
visuals, performance (F3), ten minutes of play and a clean exit. Findings fixed on the
way: the cursor stays hidden and clipped while the window has focus
(`ProjectWindowSettings::lockCursor`), the package opens the project's startup scene,
and a material pointing at deleted textures (which led to missing references failing
the package). The sword is still a scaled cube.

### Packaging

Two packages, side by side under `build/<Config>/package/`: `game/` (a shippable game)
and `engine/` (the editor and tools, for someone trying Nox without building it;
[Engine package](#engine-package)). `nox package` builds the first, `nox package -Engine`
the second.

`engine.cooker --package <gameDir> <outDir> [--debug-draw] [--all-assets]` (target
`game.package`, output `package/game`) builds a folder that runs on another PC:

```
<outDir>/
  nox_game.exe, engine DLLs, game.dll, *.hlsl, font + licence
  project.noxproject
  scenes/...            every .noxscene, same relative path
  assets/<uuid>.*       only the referenced assets, cooked
  manifest.txt          what was cooked, and what pulled each file in
  .noxpackage           marker
```

**Only referenced assets ship** (`asset_references.hpp`, `CollectReferencedSources`):

| Decision | Choice | Why / rejected |
|---|---|---|
| Roots | Every scene under `game/assets` (all of them are packaged). | A per-build scene list in Project Settings is a follow-up, once there is more than the demo to choose from. |
| Finding references | Every JSON string in a scene that parses as a valid, non-zero UUID. Entity UUIDs (`entities[].uuid`) and fields that point at an entity (a camera target, a parent) are skipped. | Walking `AssetID` fields by reflection rejected: the packager doesn't load `game.dll`, so game components (clip fields, hitboxes) would be invisible to it. |
| Following references | `.noxmat` → its five texture slots; any sub-asset of a model (mesh, clip, skeleton, embedded texture or material) → the whole model file; a model → the `.noxmat` assets in its `materialRemap`. | A model is the cook unit ([Models (glTF)](#models-gltf)), so it is cooked whole. |
| Missing references | A UUID that is neither an asset nor an entity fails the package **before anything is written**, naming the scene, the entity and the field (`demos/demo_arena.noxscene: entity 'Wall' components.nox.Material.material: 5e66… is not an asset`), or the material that points at a missing texture. | A warning rejected: that's how a level with untextured walls shipped once. |
| Escape hatch | `--all-assets` (`PackageOptions::allAssets`) cooks everything and checks no references, for game code that loads an asset by a UUID no scene contains. | |

`CookAll` is split into `CollectCookSources` (resolve every `.meta`, reject duplicate
UUIDs) and `CookSources` (cook a given list); `--all` and packaging share both halves.

**Checked before anything is written:**
- Every scene is version 3 or newer, with no legacy materials table.
- No broken `.meta` and no duplicate UUID anywhere under the game's `assets/`.
- No missing reference (above).
- Every source file that would ship has a row in the provenance list
  ([Asset provenance](#asset-provenance)).

**Also in the package:** the project file, `nox_game.exe`, the engine DLLs and
`game.dll`, the shaders, and every `LICENSE-*.txt` at the bin root: the debug-text font's
licence, Nox's own `LICENSE` (copied as `LICENSE-Nox.txt`) and `THIRD_PARTY_NOTICES.md`
(as `LICENSE-ThirdPartyNotices.txt`, for code and fonts), and the game's own `ASSETS.md`
(as `LICENSE-Assets.txt`). The root `CMakeLists.txt` copies them at configure time, so
configuring fails if one of the first two is missing. **Never:** `engine.scripting.dll`, other executables,
`.pdb` / `.lib` / `.ilk`, sources, `.meta` files or editor resources.
`engine.debugdraw.dll` only with `--debug-draw`.

- The output folder must be missing, empty or a previous package (`.noxpackage`
  marker): packaging never deletes a folder it didn't create.
- Use the release preset for another PC; a Debug package needs the MSVC debug runtime.

### Engine package

`engine.cooker --package-engine <gameDir> <outDir>` (target `engine.package`, output
`package/engine`; `nox package -Engine`) builds the editor as a product: unzip, run
`editor.exe`, and the sample project opens.

```
<outDir>/
  editor.exe, nox_game.exe, engine.cooker.exe
  every engine DLL, game.dll, *.hlsl, fonts, LICENSE-*.txt
  resources/            editor resources
  assets/               empty; the editor cooks into it
  project/
    project.noxproject
    assets/**           the sample project's sources, .meta files and ASSETS.md
  .noxpackage           marker (engine)
```

- **Which binaries** (`IsEngineBinary`): the three executables, every DLL except the
  editor's hot-reload copies (`game_*.dll`), shaders, fonts and `LICENSE-*.txt`. Never
  `.pdb` / `.lib` / `.ilk`, tests or the soak / ASan executables.
- **Sources, not cooked assets:** the editor works on sources and cooks on demand, so the
  project ships as it is in the repo. The prebuilt `game.dll` is the sample's gameplay
  code; changing it still needs the source build.
- **Self-contained:** the package's own cooker packages `project/` as a game
  (`engine.cooker.exe --package project <out>`); a test checks exactly that.
- Fails if the editor isn't built, and, like the game package, never writes into a folder
  without its own marker.

**Finding the project** (`EditorPaths`, `editor/src/app/editor_paths.hpp`): the editor no
longer bakes repo paths in. At startup `EditorPaths::Resolve` picks the first of:

1. `--project <dir>` on the command line (fails with a message if it holds no
   `project.noxproject`);
2. `<exe dir>/project/project.noxproject`, the engine package's layout;
3. the compiled defaults `NOX_DEFAULT_PROJECT_DIR` (the game this build is for,
   [Separate games](#separate-games)) and `NOX_DEFAULT_STATE_ROOT`, for a build from source.

From the project dir it derives the asset source dir, the scene dir, the project file and
the editor state root, logs `Project: <dir> (<source>)`, and stores them behind
`EditorPaths::Current()`. The old `NOX_PROJECT_ROOT` / `NOX_ASSET_SOURCE_DIR` /
`NOX_SCENE_DIR` / `NOX_PROJECT_FILE` macros are gone. `Resolve` takes the file-exists check
as a function pointer, so its 7 tests run without touching the disk.

### Separate games

A game can live in a folder, and a repository, of its own. Nox builds it: a game has no
copy of the engine, and isn't a CMake project by itself. `game/` in this repo is the
sample, and works the same way.

```
MyGame/
  CMakeLists.txt        nox_add_game()
  project.noxproject
  src/                  gameplay code, with src/components/
  assets/               with scenes/ and ASSETS.md
```

| Decision | Choice | Why / rejected |
|---|---|---|
| How Nox finds it | The CMake setting `NOX_GAME_DIR` (`cmake/game_dir.cmake`), by default the sample | Engine and game stay one project in the IDE. Including Nox from the game with `add_subdirectory` breaks every `CMAKE_SOURCE_DIR` in Nox. A prebuilt SDK needs a rebuild after every engine change, because `game.dll` links `engine.core.objects`. |
| Its CMake | `nox_add_game()` (`cmake/nox_add_game.cmake`): every `.cpp` in `src/`, every folder with a header on the include path, the generated component includes, the links | A copy of that in every game would drift. |
| Build folder | One per game: `build/<game>-Debug`. CMake refuses to use one for another game | `bin` holds one `game.dll`, one `assets/` and one `scenes/`, so two games would mix. |
| Commands | `nox.ps1` works for the game whose folder it is started in, or for `-GameDir` | |
| `engine.package`, `engine.tests`, `engine.soak` | Only exist with the sample | The tests use the sample's code. An engine package copies `game.dll` and the project, so it would put somebody's own game in an engine release. |
| Editor state (`.nox/`) | In the game's folder; for the sample in the repo root | |
| Which Nox a game needs | The game's own README says so | A Git submodule records it by itself, but gives a second checkout and an extra step for every engine change. |
| Where code goes | In Nox if another game could use it, else in the game | |

`game.dll` must be built with the same compiler and configuration as the engine; building
both together takes care of that. A change to both takes two commits, the engine's first.

**Tested** by `nox test-game`: it copies the tiny game in `tests/separate_game` out of the
repo, packages it and runs it for 60 frames. The game logs one line when its component came
out of its own scene, and the command looks for that line.

### Asset provenance

`game/assets/ASSETS.md` lists every source asset with its origin (author and URL,
generator script, or "project-original") and its licence, one Markdown table row per
file. Scenes and `.meta` files aren't listed.

- **Enforced by packaging:** `ParseProvenanceList` reads the first backticked path of each
  table row (relative to `game/assets`, case-insensitive, `\` or `/`). A source that
  would be cooked without a row fails the package: `'models/x.glb' is not in ASSETS.md -
  add its origin and licence before it can ship`. A missing `ASSETS.md` fails too.
  Unused assets need no row to package, but the rule is still to add one with the asset.
- This is done by the packager rather than a separate CI script, so it holds on every
  machine that packages, with or without CI.
- **Third-party** assets in the demo: Lantern (Khronos glTF Sample Assets, CC0), the
  player from Quaternius's *Universal Animation Library* (CC0) and the Poly Haven sky *Kloofendal 48d Partly Cloudy (Pure Sky)* (CC0). Everything else is
  project-original and falls under Nox's own licence.
- Several generated assets (the blocky knight, the props, the `scifi_panel_*` textures)
  have no committed generator; the list says so. A regenerated asset gets its script
  committed with it.

---

## 9. Testing, CI and conventions

### Test targets

| Target | Purpose |
|---|---|
| `engine.tests` | Unit and integration tests, every push |
| `engine.soak` | Lifetime tests: thousands of cycles, handle counts (nightly) |
| `engine.asan` | Allocator tests under AddressSanitizer (nightly) |

Tests are grouped by what they test: `core/`, `modules/`, `resources/`, `assets/`,
`systems/`, `soak/`, plus `support/` for shared helpers. Tests link the OBJECT libraries
directly; tests of a module load its real DLL, the same way the hosts do.
`engine.tests` depends on every DLL it loads, so a stale DLL can't give garbage results.

**Test files are picked up automatically** (`file(GLOB ... CONFIGURE_DEPENDS)`, like the
editor's sources): every `.cpp` in the unit-test folders goes into `engine.tests` and
every `.cpp` in `soak/` into `engine.soak`, so a new test file needs no CMake edit. The
code under test that lives outside `tests/` (pure-logic editor files, CPU-only renderer
files) stays a hand-written list in `tests/CMakeLists.txt`: most editor files need
ImGui, ImGuizmo or D3D12, which the tests don't link. A new pure-logic file with tests
gets one line there (a header-only one needs none).

### Rules

- **Every new system gets tests** before the next phase starts.
- **Test names are ASCII and contain no `;`.** CTest splits names on `;`, so such a
  test silently runs nothing. `nox check` and CI enforce it.
- **No `printf` in tests.** A test whose preconditions aren't met (no audio device,
  no GPU) returns silently.
- **One shared renderer fake**, `RecordingRenderer` (`tests/support/stub_renderer.hpp`):
  an `IRenderer` change touches one test file. It records every `DrawMesh` with its
  `Material`, each `DrawOutline`'s count and materials, and every environment upload
  and destroy.
- **Shader maths has a CPU copy:** what the shaders compute (BRDF, ambient, IBL, normal
  mapping, falloff, tonemap, the sky direction) also lives in a header
  (`lighting_math.hpp`, `ibl_math.hpp`, `color_math.hpp`, `sky_constants.hpp`) that
  `engine.tests` pins down. Change both together.
- **Exact comparisons where it matters:** serializer round trips use `==` and check
  that save → load → save is byte-identical.
- **Soak tests check resources:** process handle counts stay within a margin. The GPU
  driver keeps a few handles per D3D12 device and command queue for the life of the
  process; the boot soak measures that cost on the machine it runs on and allows for it.
- **Exactly two broken test components:** `engine.tests`' `RegisterAllComponents` test
  expects the two components in `test_reflection.cpp` that are invalid on purpose. A
  test of an invalid description builds it directly (`ComponentMetaBuilder`,
  `FieldMeta`) instead of declaring another broken `NOX_COMPONENT`.
- **View space is left-handed, +Z forward** (D3D): with an identity view the camera
  looks down +Z. Entities and cameras look down their local −Z, which `camera_math.hpp`
  turns into view-space +Z. Tests that build a view by hand put "in front" at +Z.
- doctest's `MESSAGE` with an inline expression mangles it: build the text first.
- Run the local test harness with `_GLIBCXX_ASSERTIONS` (or MSVC's debug iterators):
  an out-of-range `operator[]` must fail loudly, not pass by accident.
- **Render state a fix depends on lives in a function**, not inline in the PSO
  setup (`ShadowRasterizerState`, `DebugLineDepthState` in `d3d12_renderer_internal.hpp`),
  so a test can pin it without a device.
- **A comment that says an edge case is handled has a test that exercises it**, and
  a comment naming a test file names one that exists.
- **MSVC needs `<initializer_list>`** for a range-for over a braced list
  (`for (float x : {1.f, 2.f})`); GCC pulls it in through other headers. Loop over a
  named array instead.

### Static analysis

The `analyze` preset runs MSVC `/analyze` on first-party code (third-party headers
skipped). The baseline is zero warnings, so any warning is new. A false positive gets
`#pragma warning(suppress: C6xxx) // reason` on its line, never a file-wide disable.

### Documentation

Public headers in `shared/include` are documented with Doxygen (`///`), and
`nox docs` must report zero warnings. New public API is documented in the same change
that adds it. The published site (`docs/`) holds only what belongs on it; this
document and the roadmap stay in `documentation/`.

### CI (GitHub Actions)

| Job | When | What |
|---|---|---|
| `build-and-test` | Every push and PR | Test-name check, Debug build (including editor, cooker, runtime), asset cook, CTest, packaging, a check that the package has no editor files, and a 120-frame run of `nox_game.exe --stats` from the package |
| `nightly-soak` | 02:00 UTC | Soak, ASan and a [separate game](#separate-games) |
| `static-analysis` | 02:00 UTC, or manual | `/analyze`; fails on any warning |

The workflows are in `.github/workflows` but are **not running at the moment**; the
packaging checks above run locally on every package, and `nox ci` runs the rest of the
push job plus the separate game.

All jobs report to Discord. A runner without a D3D12 device reports the runtime smoke
test as skipped, never as passed.

### Code conventions

- **Files and folders:** lowercase with underscores (`scene_manager.cpp`).
- **Classes and methods:** PascalCase (`SceneManager::CreateEntity`).
- **CMake targets:** lowercase with dots (`engine.scene`, `engine.systems.objects`).
- **Interfaces** start with `I` (`IRenderer`); **components** are named by their
  registered name (`nox.Transform`, `game.Health`); **settings** by `settings.Area.Name`.
- `/W4 /WX` on all first-party code. Own headers are included with quotes, never angle
  brackets (angle brackets mark third-party code and switch warnings off).
- Strings in PowerShell scripts are ASCII; Windows PowerShell 5.1 misreads UTF-8
  without a BOM.
- Tools in `tools/` that generate committed files are deterministic: running one again
  without changes produces byte-identical output.