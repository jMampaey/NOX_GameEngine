# Asset provenance

Every source asset under `game/assets`: where it came from and its licence.
**Packaging checks this list:** a file that would be cooked into a package without
a row here fails the package (`tools/cooker/src/package.cpp`, `ParseProvenanceList`).
Add the row in the same change as the asset.

The path is the first `backticked` text of a row, relative to `game/assets`.
Scenes and `.meta` files are not listed: they hold no third-party content.

*Project-original* assets are made for Nox and fall under Nox's own licence
(MIT: `LICENSE` in the repository, `LICENSE-Nox.txt` in a package).

This list ships with the game, as `LICENSE-Assets.txt`.

## Third-party

| Path | Origin | Licence |
|---|---|---|
| `models/Lantern.glb` | Khronos glTF Sample Assets, *Lantern* — https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/Lantern | CC0 1.0 |
| `models/UAL1_Standard.glb` | Quaternius, *Universal Animation Library* (Standard) — character with in-place animations, the demo's player — https://quaternius.itch.io/universal-animation-library | CC0 1.0 |
| `environments/environment.hdr` | Poly Haven, *Kloofendal 48d Partly Cloudy (Pure Sky)* — https://polyhaven.com/a/kloofendal_48d_partly_cloudy_puresky | CC0 1.0 |

## Project-original

| Path | Origin | Licence |
|---|---|---|
| `models/blocky_knight.gltf` | Generated for Nox (skinned, animated test character, still used by `character_test`); generator not committed | Project-original |
| `animation_validation/props.gltf` | Generated for Nox (animation validation props); generator not committed | Project-original |
| `objects/cube.obj` | Hand-written / generated unit cube | Project-original |
| `textures/checkerboard.png` | Generated checker pattern | Project-original |
| `textures/grid.png` | Generated grid pattern | Project-original |
| `textures/scifi_panel_basecolor.png` | Procedurally generated for the PBR validation work; generator not committed | Project-original |
| `textures/scifi_panel_normal.png` | As above | Project-original |
| `textures/scifi_panel_orm.png` | As above | Project-original |
| `textures/scifi_panel_emissive.png` | As above | Project-original |
| `materials/Checker.noxmat` | Made in the Nox editor | Project-original |
| `materials/Grid.noxmat` | Made in the Nox editor | Project-original |
| `materials/pbr_validation/emissive.noxmat` | PBR validation set | Project-original |
| `materials/pbr_validation/floor.noxmat` | PBR validation set | Project-original |
| `materials/pbr_validation/m100_r025.noxmat` | PBR validation set (metallic 1, roughness 0.25) | Project-original |
| `materials/pbr_validation/scifi_panel.noxmat` | PBR validation set, uses the `scifi_panel_*` textures | Project-original |