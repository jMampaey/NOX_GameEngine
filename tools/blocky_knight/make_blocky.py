"""Generates blocky_knight.gltf: a skinned box humanoid with Idle, Run and Attack clips.
Y up, +Z forward (the character's left is +X), metres, ~1.8 m tall. Every box is bound
rigidly (weight 1) to one joint. Run: python make_blocky.py [out.gltf]; build() returns the file's text (the
animation validation generator uses it)."""
import json, math, struct, base64, sys


def build():

    # name, parent, local translation (rest rotation is identity everywhere)
    J = [
        ("Hips",       -1, (0, 0.95, 0)),
        ("Spine",       0, (0, 0.12, 0)),
        ("Chest",       1, (0, 0.22, 0)),
        ("Head",        2, (0, 0.28, 0)),
        ("UpperArm_L",  2, (0.22, 0.20, 0)),
        ("LowerArm_L",  4, (0, -0.28, 0)),
        ("Hand_L",      5, (0, -0.25, 0)),
        ("UpperArm_R",  2, (-0.22, 0.20, 0)),
        ("LowerArm_R",  7, (0, -0.28, 0)),
        ("Hand_R",      8, (0, -0.25, 0)),
        ("UpperLeg_L",  0, (0.10, -0.04, 0)),
        ("LowerLeg_L", 10, (0, -0.43, 0)),
        ("Foot_L",     11, (0, -0.42, 0)),
        ("UpperLeg_R",  0, (-0.10, -0.04, 0)),
        ("LowerLeg_R", 13, (0, -0.43, 0)),
        ("Foot_R",     14, (0, -0.42, 0)),
    ]
    idx = {n: i for i, (n, _, _) in enumerate(J)}
    world = []
    for n, p, t in J:
        world.append(tuple(a + b for a, b in zip(world[p], t)) if p >= 0 else t)

    # Boxes in each joint's local space: (joint, min, max)
    B = [
        ("Hips",       (-0.17, -0.08, -0.11), (0.17, 0.12, 0.11)),
        ("Spine",      (-0.16, 0.0, -0.10),   (0.16, 0.22, 0.10)),
        ("Chest",      (-0.21, 0.0, -0.12),   (0.21, 0.26, 0.12)),
        ("Head",       (-0.12, 0.02, -0.12),  (0.12, 0.28, 0.13)),
        ("UpperArm_L", (-0.055, -0.28, -0.055), (0.055, 0.03, 0.055)),
        ("LowerArm_L", (-0.05, -0.25, -0.05), (0.05, 0.0, 0.05)),
        ("Hand_L",     (-0.045, -0.11, -0.04), (0.045, 0.0, 0.05)),
        ("UpperArm_R", (-0.055, -0.28, -0.055), (0.055, 0.03, 0.055)),
        ("LowerArm_R", (-0.05, -0.25, -0.05), (0.05, 0.0, 0.05)),
        ("Hand_R",     (-0.045, -0.11, -0.04), (0.045, 0.0, 0.05)),
        ("UpperLeg_L", (-0.075, -0.43, -0.075), (0.075, 0.02, 0.075)),
        ("LowerLeg_L", (-0.065, -0.42, -0.065), (0.065, 0.0, 0.065)),
        ("Foot_L",     (-0.065, -0.08, -0.08), (0.065, 0.0, 0.17)),
        ("UpperLeg_R", (-0.075, -0.43, -0.075), (0.075, 0.02, 0.075)),
        ("LowerLeg_R", (-0.065, -0.42, -0.065), (0.065, 0.0, 0.065)),
        ("Foot_R",     (-0.065, -0.08, -0.08), (0.065, 0.0, 0.17)),
    ]

    pos, nrm, jnt, wgt, ind = [], [], [], [], []
    faces = [((1,0,0),[(1,0,0),(1,1,0),(1,1,1),(1,0,1)]), ((-1,0,0),[(0,0,1),(0,1,1),(0,1,0),(0,0,0)]),
             ((0,1,0),[(0,1,1),(1,1,1),(1,1,0),(0,1,0)]), ((0,-1,0),[(0,0,0),(1,0,0),(1,0,1),(0,0,1)]),
             ((0,0,1),[(1,0,1),(1,1,1),(0,1,1),(0,0,1)]), ((0,0,-1),[(0,0,0),(0,1,0),(1,1,0),(1,0,0)])]
    for name, lo, hi in B:
        j = idx[name]; w = world[j]
        for n, corners in faces:
            base = len(pos)
            for c in corners:
                pos.append(tuple(w[a] + (hi[a] if c[a] else lo[a]) for a in range(3)))
                nrm.append(n); jnt.append((j, 0, 0, 0)); wgt.append((1.0, 0.0, 0.0, 0.0))
            # winding: counter-clockwise seen from outside
            a, b, c2, d = base, base + 1, base + 2, base + 3
            e1 = [pos[b][k] - pos[a][k] for k in range(3)]; e2 = [pos[c2][k] - pos[a][k] for k in range(3)]
            cr = (e1[1]*e2[2]-e1[2]*e2[1], e1[2]*e2[0]-e1[0]*e2[2], e1[0]*e2[1]-e1[1]*e2[0])
            if sum(cr[k]*n[k] for k in range(3)) > 0: ind += [a, b, c2, a, c2, d]
            else: ind += [a, c2, b, a, d, c2]

    def quat(axis, deg):
        h = math.radians(deg) / 2; s = math.sin(h)
        return (axis[0]*s, axis[1]*s, axis[2]*s, math.cos(h))
    X, Y, Z = (1, 0, 0), (0, 1, 0), (0, 0, 1)

    def mul(a, b):  # quaternion a*b
        ax, ay, az, aw = a; bx, by, bz, bw = b
        return (aw*bx+ax*bw+ay*bz-az*by, aw*by-ax*bz+ay*bw+az*bx, aw*bz+ax*by-ay*bx+az*bw, aw*bw-ax*bx-ay*by-az*bz)

    # Clips: {joint: [(time, quat)]} and hip translation keys. Negative X angle swings a limb forward.
    def rot(keys, axis=X): return [(t, quat(axis, a)) for t, a in keys]
    clips = {
        "Idle": ({
                     "Spine": rot([(0, 0), (1, 2), (2, 0)]),
                     "Chest": rot([(0, 0), (1, -2), (2, 0)]),
                     "Head":  rot([(0, 0), (1, 2), (2, 0)]),
                     "UpperArm_L": rot([(0, 4), (1, 6), (2, 4)], Z),
                     "UpperArm_R": rot([(0, -4), (1, -6), (2, -4)], Z),
                     "LowerArm_L": rot([(0, -8), (1, -12), (2, -8)]),
                     "LowerArm_R": rot([(0, -8), (1, -12), (2, -8)]),
                 }, [(0, 0.95), (1, 0.94), (2, 0.95)]),
        "Run": ({
                    "Spine": rot([(0, 8), (0.4, 8), (0.8, 8)]),
                    "Chest": [(t, mul(quat(X, 6), quat(Y, a))) for t, a in [(0, 8), (0.2, 0), (0.4, -8), (0.6, 0), (0.8, 8)]],
                    "UpperLeg_L": rot([(0, -40), (0.2, 0), (0.4, 35), (0.6, 0), (0.8, -40)]),
                    "LowerLeg_L": rot([(0, 15), (0.2, 20), (0.4, 70), (0.6, 60), (0.8, 15)]),
                    "Foot_L":     rot([(0, -10), (0.4, 15), (0.8, -10)]),
                    "UpperLeg_R": rot([(0, 35), (0.2, 0), (0.4, -40), (0.6, 0), (0.8, 35)]),
                    "LowerLeg_R": rot([(0, 70), (0.2, 60), (0.4, 15), (0.6, 20), (0.8, 70)]),
                    "Foot_R":     rot([(0, 15), (0.4, -10), (0.8, 15)]),
                    "UpperArm_L": rot([(0, 35), (0.2, 0), (0.4, -40), (0.6, 0), (0.8, 35)]),
                    "UpperArm_R": rot([(0, -40), (0.2, 0), (0.4, 35), (0.6, 0), (0.8, -40)]),
                    "LowerArm_L": rot([(0, -70), (0.8, -70)]),
                    "LowerArm_R": rot([(0, -70), (0.8, -70)]),
                }, [(0, 0.90), (0.1, 0.95), (0.2, 0.92), (0.3, 0.90), (0.4, 0.90), (0.5, 0.95), (0.6, 0.92), (0.7, 0.90), (0.8, 0.90)]),
        # Wind-up until 0.35 s, the swing connects at ~0.45 s, recovered by 1.0 s
        "Attack": ({
                       "Chest": rot([(0, 0), (0.35, 25), (0.5, -30), (0.7, -25), (1.0, 0)], Y),
                       "Spine": rot([(0, 0), (0.35, -5), (0.5, 15), (0.7, 12), (1.0, 0)]),
                       "UpperArm_R": [(t, mul(quat(Z, z), quat(X, x))) for t, x, z in
                                      [(0, 0, 0), (0.35, -160, -20), (0.45, -95, -10), (0.5, -60, 0), (0.7, -45, 0), (1.0, 0, 0)]],
                       "LowerArm_R": rot([(0, -10), (0.35, -60), (0.5, -5), (0.7, -10), (1.0, -10)]),
                       "Hand_R":     rot([(0, 0), (0.35, -20), (0.5, 20), (1.0, 0)]),
                       "UpperArm_L": rot([(0, 0), (0.35, 20), (0.5, -30), (1.0, 0)]),
                       "UpperLeg_L": rot([(0, 0), (0.35, -15), (0.5, -30), (0.7, -30), (1.0, 0)]),
                       "LowerLeg_L": rot([(0, 0), (0.35, 20), (0.5, 25), (0.7, 25), (1.0, 0)]),
                       "UpperLeg_R": rot([(0, 0), (0.35, 10), (0.5, 20), (0.7, 20), (1.0, 0)]),
                       "LowerLeg_R": rot([(0, 0), (0.5, 15), (1.0, 0)]),
                   }, [(0, 0.95), (0.35, 0.93), (0.5, 0.88), (0.7, 0.88), (1.0, 0.95)]),
    }

    bin_ = bytearray(); views = []; accs = []
    def add(fmt, rows, typ, ctype, target=None, minmax=False):
        off = len(bin_)
        for r in rows: bin_.extend(struct.pack("<" + fmt, *(r if isinstance(r, (tuple, list)) else (r,))))
        while len(bin_) % 4: bin_.append(0)
        v = {"buffer": 0, "byteOffset": off, "byteLength": len(bin_) - off}
        if target: v["target"] = target
        views.append(v)
        a = {"bufferView": len(views) - 1, "componentType": ctype, "count": len(rows), "type": typ}
        if minmax:
            n = len(rows[0]) if isinstance(rows[0], (tuple, list)) else 1
            cols = [[(r[k] if n > 1 else r) for r in rows] for k in range(n)]
            a["min"] = [min(c) for c in cols]; a["max"] = [max(c) for c in cols]
        accs.append(a); return len(accs) - 1

    F, US, UB = 5126, 5123, 5121
    aPos = add("3f", pos, "VEC3", F, 34962, True)
    aNrm = add("3f", nrm, "VEC3", F, 34962)
    aJnt = add("4B", jnt, "VEC4", UB, 34962)
    aWgt = add("4f", wgt, "VEC4", F, 34962)
    aInd = add("H", ind, "SCALAR", US, 34963)
    ibm = []
    for w in world:
        m = [1,0,0,0, 0,1,0,0, 0,0,1,0, -w[0],-w[1],-w[2],1]
        ibm.append(m)
    aIbm = add("16f", ibm, "MAT4", F)

    animations = []
    for cname, (rots, hips) in clips.items():
        samplers, channels = [], []
        for jname, keys in rots.items():
            aT = add("f", [k[0] for k in keys], "SCALAR", F, None, True)
            aR = add("4f", [k[1] for k in keys], "VEC4", F)
            channels.append({"sampler": len(samplers), "target": {"node": idx[jname], "path": "rotation"}})
            samplers.append({"input": aT, "output": aR, "interpolation": "LINEAR"})
        aT = add("f", [k[0] for k in hips], "SCALAR", F, None, True)
        aH = add("3f", [(0, y, 0) for _, y in hips], "VEC3", F)
        channels.append({"sampler": len(samplers), "target": {"node": 0, "path": "translation"}})
        samplers.append({"input": aT, "output": aH, "interpolation": "LINEAR"})
        animations.append({"name": cname, "channels": channels, "samplers": samplers})

    nodes = []
    for i, (n, p, t) in enumerate(J):
        node = {"name": n, "translation": list(t)}
        kids = [k for k, (_, pp, _) in enumerate(J) if pp == i]
        if kids: node["children"] = kids
        nodes.append(node)
    body = len(nodes)
    nodes.append({"name": "Body", "mesh": 0, "skin": 0})

    gltf = {
        "asset": {"version": "2.0", "generator": "make_blocky.py (Nox)"},
        "scene": 0, "scenes": [{"name": "BlockyKnight", "nodes": [body, 0]}],
        "nodes": nodes,
        "meshes": [{"name": "BlockyKnight", "primitives": [{"attributes": {"POSITION": aPos, "NORMAL": aNrm,
                                                                           "JOINTS_0": aJnt, "WEIGHTS_0": aWgt}, "indices": aInd, "material": 0}]}],
        "materials": [{"name": "Knight", "pbrMetallicRoughness": {"baseColorFactor": [0.55, 0.58, 0.65, 1], "metallicFactor": 0.3, "roughnessFactor": 0.6}}],
        "skins": [{"name": "Rig", "joints": list(range(len(J))), "skeleton": 0, "inverseBindMatrices": aIbm}],
        "animations": animations,
        "buffers": [{"byteLength": len(bin_), "uri": "data:application/octet-stream;base64," + base64.b64encode(bin_).decode()}],
        "bufferViews": views, "accessors": accs,
    }
    return json.dumps(gltf, separators=(",", ":"))


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "blocky_knight.gltf"
    text = build()
    with open(out, "w", newline="\n") as f:
        f.write(text)
    print(out, len(text), "bytes")