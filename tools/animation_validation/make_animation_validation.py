"""Generates the skeletal animation validation scene (roadmap: Skeletal animation, step 7).

Writes, relative to the repository root:
  game/assets/animation_validation/blocky_knight.gltf   the test character (tools/blocky_knight)
  game/assets/animation_validation/blocky_knight.gltf.meta
  game/assets/animation_validation/props.gltf            ground slab and sword blade
  game/assets/animation_validation/props.gltf.meta
  game/assets/scenes/animation_validation.noxscene

Every UUID is derived from a path (uuid5), and the model .meta files list the
sub-assets the import will find, under those UUIDs. The scanner keeps a
sub-asset's UUID by key, so the scene's references stay valid after the first
import. The knight's Attack clip gets its "Hit" notify at 0.45 s.

The scene:
  - Player: the playable knight (nox.CharacterController, game.PlayerAnimation,
    a sword on Hand_R) and a follow camera. Move, run, jump and attack.
  - A row of knights behind it, each showing one thing: the bind pose (no
    nox.Animator), Idle, Run, Attack looping, Attack at quarter speed, and
    one with a sword socket that plays Run.
  - A sun with shadows and a static ground with a collider.

Standard library only. Running it again without changes gives identical files.
Run: python tools/animation_validation/make_animation_validation.py
"""
import json, math, struct, base64, sys, uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "blocky_knight"))
import make_blocky  # noqa: E402

NS = uuid.UUID("6f0c1f57-3b1e-4b8a-9d7e-2a5c9e1b4d33")  # this tool's namespace
ASSETS = "animation_validation"


def uid(name):
    return str(uuid.uuid5(NS, name))


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("wrote", path.relative_to(ROOT))


# ── props.gltf: two boxes with their own materials ──────────────────────────
def box(lo, hi):
    pos, nrm, ind = [], [], []
    faces = [((1, 0, 0), [(1, 0, 0), (1, 1, 0), (1, 1, 1), (1, 0, 1)]),
             ((-1, 0, 0), [(0, 0, 1), (0, 1, 1), (0, 1, 0), (0, 0, 0)]),
             ((0, 1, 0), [(0, 1, 1), (1, 1, 1), (1, 1, 0), (0, 1, 0)]),
             ((0, -1, 0), [(0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)]),
             ((0, 0, 1), [(1, 0, 1), (1, 1, 1), (0, 1, 1), (0, 0, 1)]),
             ((0, 0, -1), [(0, 0, 0), (0, 1, 0), (1, 1, 0), (1, 0, 0)])]
    for n, corners in faces:
        base = len(pos)
        for c in corners:
            pos.append(tuple(hi[a] if c[a] else lo[a] for a in range(3)))
            nrm.append(n)
        a, b, c2, d = base, base + 1, base + 2, base + 3
        e1 = [pos[b][k] - pos[a][k] for k in range(3)]
        e2 = [pos[c2][k] - pos[a][k] for k in range(3)]
        cr = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        ind += [a, b, c2, a, c2, d] if sum(cr[k] * n[k] for k in range(3)) > 0 else [a, c2, b, a, d, c2]
    return pos, nrm, ind


def props_gltf():
    # Ground: 40 x 40 m, top at y = 0. Blade: along the hand's -Y (down the
    # arm at rest) with a small cross guard, held from y = 0 (the hand joint).
    meshes = [("Ground", "Ground", [((-20, -0.5, -20), (20, 0, 20))]),
              ("Blade", "Steel", [((-0.02, -1.05, -0.04), (0.02, -0.12, 0.04)),     # blade
                                  ((-0.10, -0.12, -0.03), (0.10, -0.09, 0.03)),     # guard
                                  ((-0.025, -0.09, -0.025), (0.025, 0.02, 0.025))])]  # grip
    materials = {"Ground": [0.42, 0.44, 0.40, 1], "Steel": [0.8, 0.82, 0.86, 1]}
    bin_ = bytearray()
    views, accs, gl_meshes, nodes = [], [], [], []

    def add(fmt, rows, typ, ctype, target, minmax=False):
        off = len(bin_)
        for r in rows:
            bin_.extend(struct.pack("<" + fmt, *(r if isinstance(r, tuple) else (r,))))
        while len(bin_) % 4:
            bin_.append(0)
        views.append({"buffer": 0, "byteOffset": off, "byteLength": len(bin_) - off, "target": target})
        acc = {"bufferView": len(views) - 1, "componentType": ctype, "count": len(rows), "type": typ}
        if minmax:
            acc["min"] = [min(r[k] for r in rows) for k in range(3)]
            acc["max"] = [max(r[k] for r in rows) for k in range(3)]
        accs.append(acc)
        return len(accs) - 1

    mat_names = list(materials)
    for name, mat, boxes in meshes:
        pos, nrm, ind = [], [], []
        for lo, hi in boxes:
            p, n, i = box(lo, hi)
            ind += [len(pos) + k for k in i]
            pos += p
            nrm += n
        prim = {"attributes": {"POSITION": add("3f", pos, "VEC3", 5126, 34962, True),
                               "NORMAL": add("3f", nrm, "VEC3", 5126, 34962)},
                "indices": add("H", ind, "SCALAR", 5123, 34963), "material": mat_names.index(mat)}
        gl_meshes.append({"name": name, "primitives": [prim]})
        nodes.append({"name": name, "mesh": len(gl_meshes) - 1})
    gltf = {
        "asset": {"version": "2.0", "generator": "make_animation_validation.py (Nox)"},
        "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": gl_meshes,
        "materials": [{"name": m, "pbrMetallicRoughness": {"baseColorFactor": c,
                                                           "metallicFactor": 0.9 if m == "Steel" else 0.0,
                                                           "roughnessFactor": 0.35 if m == "Steel" else 0.9}}
                      for m, c in materials.items()],
        "buffers": [{"byteLength": len(bin_),
                     "uri": "data:application/octet-stream;base64," + base64.b64encode(bin_).decode()}],
        "bufferViews": views, "accessors": accs,
    }
    return json.dumps(gltf, separators=(",", ":"))


# ── Model .meta files: the sub-assets the import will find ─────────────────
def sub(model, key, kind):
    return {"key": key, "uuid": uid(f"{ASSETS}/{model}|{key}"), "type": kind}


def model_meta(model, entries, clips=None):
    meta = {"uuid": uid(f"{ASSETS}/{model}"), "type": "model", "scale": 1.0, "tangents": "auto",
            "importMaterials": True, "subAssets": entries, "importVersion": 2}
    if clips:
        meta["clips"] = clips
    meta["metaVersion"] = 1
    return json.dumps(meta, indent=2) + "\n"


KNIGHT, PROPS = "blocky_knight.gltf", "props.gltf"
knight_subs = [sub(KNIGHT, "mesh:BlockyKnight", "mesh"), sub(KNIGHT, "material:Knight", "material"),
               sub(KNIGHT, "skeleton:Rig", "skeleton"), sub(KNIGHT, "anim:Idle", "animation"),
               sub(KNIGHT, "anim:Run", "animation"), sub(KNIGHT, "anim:Attack", "animation")]
props_subs = [sub(PROPS, "mesh:Ground", "mesh"), sub(PROPS, "mesh:Blade", "mesh"),
              sub(PROPS, "material:Ground", "material"), sub(PROPS, "material:Steel", "material")]
ID = {e["key"]: e["uuid"] for e in knight_subs + props_subs}

# ── The scene ───────────────────────────────────────────────────────────────
entities = []


def entity(name, parent=None, position=(0, 0, 0), rotation=(0, 0, 0), **components):
    index = len(entities)
    parent_index = -1 if parent is None else parent
    order = sum(1 for e in entities if e["parent"] == parent_index)
    comps = {"nox.Transform": {"position": list(map(float, position)), "rotation": list(map(float, rotation)),
                               "scale": [1.0, 1.0, 1.0]}}
    comps.update({k.replace("__", "."): v for k, v in components.items()})
    entities.append({"name": name, "uuid": uid(f"scenes/animation_validation/{name}/{index}"),
                     "parent": parent_index, "order": order, "components": comps})
    return index


def animator(clip, speed=1.0, loop=True):
    return {"clip": ID[clip], "speed": speed, "loop": loop, "crossfade": 0.2}


def knight_mesh():
    return {"mesh": ID["mesh:BlockyKnight"], "castShadows": True}


def sword(parent):
    return entity("Sword", parent, position=(0, -0.06, 0.02), nox__Mesh={"mesh": ID["mesh:Blade"], "castShadows": True},
                  nox__JointAttachment={"joint": "Hand_R", "position": [0.0, -0.06, 0.02],
                                        "rotation": [-90.0, 0.0, 0.0]})


entity("Sun", rotation=(-50, 35, 0), nox__DirectionalLight={})
entity("Environment", nox__Environment={})
entity("Ground", position=(0, 0, 0), nox__Mesh={"mesh": ID["mesh:Ground"], "castShadows": True},
       nox__RigidBody={"shape": "Box", "motion": "Static", "halfExtents": [20.0, 0.25, 20.0], "layer": "Auto"})

# The model faces +Z; the game turns the Player so that -Z points where it walks
player = entity("Player", position=(0, 0, 4), nox__CharacterController={})
body = entity("Body", player, rotation=(0, 180, 0), nox__Mesh=knight_mesh(), nox__Animator=animator("anim:Idle"),
              game__PlayerAnimation={"idle": ID["anim:Idle"], "run": ID["anim:Run"], "attack": ID["anim:Attack"],
                                     "runThreshold": 0.5, "attackMoveScale": 0.3})
sword(body)
entity("Camera", position=(0, 2.5, 9), nox__Camera={"primary": True},
       nox__ThirdPersonCamera={"target": entities[player]["uuid"]})

# The row: each knight shows one thing, facing the player's start (+Z)
row = [("Bind pose", None, 1.0, True), ("Idle", "anim:Idle", 1.0, True), ("Run", "anim:Run", 1.0, True),
       ("Attack", "anim:Attack", 1.0, True), ("Attack x0.25", "anim:Attack", 0.25, True),
       ("Run with sword", "anim:Run", 1.0, True)]
for i, (name, clip, speed, loop) in enumerate(row):
    x = (i - (len(row) - 1) / 2) * 2.5
    comps = {"nox__Mesh": knight_mesh()}
    if clip:
        comps["nox__Animator"] = animator(clip, speed, loop)
    knight = entity(name, position=(x, 0, -2), **comps)
    if name == "Run with sword":
        sword(knight)

scene = {"format": "noxscene", "version": 4, "entities": entities}

if __name__ == "__main__":
    folder = ROOT / "game" / "assets" / ASSETS
    write(folder / KNIGHT, make_blocky.build())
    write(folder / (KNIGHT + ".meta"),
          model_meta(KNIGHT, knight_subs, {"anim:Attack": {"notifies": [{"time": 0.45, "name": "Hit"}]}}))
    write(folder / PROPS, props_gltf())
    write(folder / (PROPS + ".meta"), model_meta(PROPS, props_subs))
    write(ROOT / "game" / "assets" / "scenes" / "animation_validation.noxscene", json.dumps(scene, indent=2) + "\n")