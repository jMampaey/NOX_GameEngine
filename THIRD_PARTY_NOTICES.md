# Third-party notices

Nox itself is MIT-licensed (see `LICENSE`). It uses the third-party code, fonts and
assets below, each under its own licence. This file is shipped next to `nox_game.exe`
in every package.

> **Before each release:** check every copyright line below against the file vcpkg
> installs for that library (`vcpkg_installed/x64-windows/share/<port>/copyright`) and
> copy it exactly — the years change with new versions.

---

## Code shipped in the game

### Jolt Physics — MIT
https://github.com/jrouwe/JoltPhysics — physics (`engine.physics.dll`, `Jolt.dll`)

Copyright (c) 2021 Jorrit Rouwe

### EnTT — MIT
https://github.com/skypjack/entt — entity component system (`engine.scene.dll`)

Copyright (c) 2017-2025 Michele Caini, author of EnTT

### nlohmann/json — MIT
https://github.com/nlohmann/json — JSON for scenes, settings and materials

Copyright (c) 2013-2025 Niels Lohmann

### miniaudio — public domain (Unlicense) or MIT-0
https://github.com/mackron/miniaudio — audio (`engine.audio.dll`). No notice required; credited.

### stb (stb_image, stb_truetype) — public domain or MIT
https://github.com/nothings/stb — image loading, font baking. No notice required; credited.

Copyright (c) 2017 Sean Barrett

## Code used by the editor and tools only (not shipped in the game)

### Dear ImGui — MIT
https://github.com/ocornut/imgui — editor UI

Copyright (c) 2014-2025 Omar Cornut

### ImGuizmo — MIT
https://github.com/CedricGuillemet/ImGuizmo — editor gizmos

Copyright (c) 2016 Cedric Guillemet

### cgltf — MIT
https://github.com/jkuhlmann/cgltf — glTF import in the cooker

Copyright (c) 2018-2021 Johannes Kuhlmann

### MikkTSpace — zlib-style licence
https://github.com/mmikk/MikkTSpace — tangent generation in the cooker

Copyright (C) 2011 by Morten S. Mikkelsen. The licence notice in `mikktspace.h` /
`mikktspace.c` stays intact wherever the source is redistributed.

### doctest — MIT (tests only)
https://github.com/doctest/doctest

---

### MIT licence text

The libraries marked MIT above are distributed under this licence, with the copyright
line given for each:

```
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## Fonts

### JetBrains Mono — SIL Open Font License 1.1
https://github.com/JetBrains/JetBrainsMono — debug text and the stats overlay.
Shipped with its licence file, `LICENSE-JetBrainsMono.txt`.

### Lucide — ISC (some icons MIT)
https://lucide.dev — editor icons (editor only, not shipped in the game).
Its licence file sits next to `lucide.ttf` in `editor/resources/fonts/`.

---

## Assets in the game package

The full list, with every project-original asset, is `game/assets/ASSETS.md`;
packaging refuses any shipped asset that has no row there. Third-party assets in the
v0.1.0 package:

| Asset | Source | Licence |
|---|---|---|
| Lantern | Khronos glTF Sample Assets — https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/Lantern | CC0 1.0 |
| Universal Animation Library (Standard) — player character and animations | Quaternius — https://quaternius.itch.io/universal-animation-library | CC0 1.0 |
| Kloofendal 48d Partly Cloudy (Pure Sky) | Poly Haven — https://polyhaven.com/a/kloofendal_48d_partly_cloudy_puresky | CC0 1.0 |

CC0 needs no attribution; they are credited anyway.