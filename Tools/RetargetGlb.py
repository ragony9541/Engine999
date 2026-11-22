"""Copies skeletal animation clips from one glTF binary (.glb) rig onto another, for example the Engine999
Mannequin's Idle / Walk / Run / Jump onto a VRoid character, then convert the result with E999Converter.

    python Tools/RetargetGlb.py source.glb target.glb out.glb [--map mannequin-vrm | --map map.json]
                                [--fps 30] [--root-offset 0 -0.78 0] [--match-facing]
                                [--pose J_Bip_L_UpperArm z -70 ...]

How it works: both rigs should stand in a similar rest pose (T-pose with T-pose, A with A). For every frame the
source bone's change from its rest pose, measured in world space, is applied to the mapped target bone's own
world-space rest pose, so bone axes and roll may differ between the rigs. The facing difference (one rig looking
down +Z, the other -Z) is found from the left/right upper arm positions and removed. Bones without a mapping keep
their rest pose; translation of the hips is not copied (in-place clips). --root-offset moves the whole target
(the new root node holds it) so the model origin can sit at the hips, where a character capsule is centred;
--match-facing turns the target to face the way the source rig faces (so movement scripts written for it fit).
The bone map is a JSON object {"source bone": "target bone", ...}; it must contain "left_arm" / "right_arm"
entries naming the source and target upper arms as [source, target] pairs for the facing check.
"""
import argparse, json, math, struct, sys

PRESETS = {
    'mannequin-vrm': {
        'Pelvis': 'J_Bip_C_Hips', 'Spine': 'J_Bip_C_Spine', 'Head': 'J_Bip_C_Head',
        'Shoulder_L': 'J_Bip_L_UpperArm', 'Elbow_L': 'J_Bip_L_LowerArm', 'Hand_L': 'J_Bip_L_Hand',
        'Shoulder_R': 'J_Bip_R_UpperArm', 'Elbow_R': 'J_Bip_R_LowerArm', 'Hand_R': 'J_Bip_R_Hand',
        'Hip_L': 'J_Bip_L_UpperLeg', 'Knee_L': 'J_Bip_L_LowerLeg', 'Foot_L': 'J_Bip_L_Foot',
        'Hip_R': 'J_Bip_R_UpperLeg', 'Knee_R': 'J_Bip_R_LowerLeg', 'Foot_R': 'J_Bip_R_Foot',
        'left_arm': ['Shoulder_L', 'J_Bip_L_UpperArm'], 'right_arm': ['Shoulder_R', 'J_Bip_R_UpperArm'],
    },
}

# --- quaternion helpers (x, y, z, w) ---
def qmul(a, b):
    ax, ay, az, aw = a; bx, by, bz, bw = b
    return (aw*bx + ax*bw + ay*bz - az*by, aw*by - ax*bz + ay*bw + az*bx, aw*bz + ax*by - ay*bx + az*bw, aw*bw - ax*bx - ay*by - az*bz)
def qinv(q): return (-q[0], -q[1], -q[2], q[3])
def qnorm(q):
    n = math.sqrt(sum(v*v for v in q)) or 1.0
    return tuple(v/n for v in q)
def qrot(q, v):
    p = qmul(qmul(q, (v[0], v[1], v[2], 0.0)), qinv(q)); return (p[0], p[1], p[2])
def slerp(a, b, t):
    d = sum(x*y for x, y in zip(a, b))
    if d < 0: b = tuple(-v for v in b); d = -d
    if d > 0.9995: return qnorm(tuple(x + (y - x)*t for x, y in zip(a, b)))
    th = math.acos(d); s = math.sin(th)
    return tuple((math.sin((1-t)*th)*x + math.sin(t*th)*y)/s for x, y in zip(a, b))

class Glb:
    def __init__(self, path):
        data = open(path, 'rb').read()
        if data[:4] != b'glTF': raise SystemExit(f'{path}: not a .glb file')
        n = struct.unpack_from('<I', data, 12)[0]
        self.doc = json.loads(data[20:20+n]); rest = data[20+n:]
        self.bin = bytearray(rest[8:8+struct.unpack_from('<I', rest, 0)[0]]) if len(rest) >= 8 else bytearray()
        self.nodes = self.doc['nodes']; self.parent = {}
        for i, node in enumerate(self.nodes):
            for c in node.get('children', []): self.parent[c] = i
        self.index = {node.get('name'): i for i, node in enumerate(self.nodes)}
    def accessor(self, i):
        a = self.doc['accessors'][i]; v = self.doc['bufferViews'][a['bufferView']]
        k = {'SCALAR': 1, 'VEC3': 3, 'VEC4': 4}[a['type']]; off = v.get('byteOffset', 0) + a.get('byteOffset', 0); stride = v.get('byteStride', 4*k)
        if a['componentType'] != 5126: raise SystemExit('Only float animation data is supported')
        return [struct.unpack_from(f'<{k}f', self.bin, off + stride*j) for j in range(a['count'])]
    def rest_rot(self, i): return tuple(self.nodes[i].get('rotation', (0, 0, 0, 1)))
    def rest_pos(self, i): return tuple(self.nodes[i].get('translation', (0, 0, 0)))
    def order(self):
        """Nodes parents-first."""
        seen, out = set(), []
        def visit(i):
            if i in seen: return
            if i in self.parent: visit(self.parent[i])
            seen.add(i); out.append(i)
        for i in range(len(self.nodes)): visit(i)
        return out
    def globals(self, local_rot):
        """World rotation and position of every node from local rotations (rest translations)."""
        rot, pos = {}, {}
        for i in self.order():
            r = local_rot.get(i, self.rest_rot(i)); t = self.rest_pos(i)
            if i in self.parent:
                p = self.parent[i]; rot[i] = qnorm(qmul(rot[p], r)); o = qrot(rot[p], t); pos[i] = tuple(pos[p][k] + o[k] for k in range(3))
            else: rot[i] = qnorm(r); pos[i] = t
        return rot, pos
    def add(self, values, kind, minmax=False):
        while len(self.bin) % 4: self.bin.append(0)
        off = len(self.bin)
        for v in values: self.bin.extend(struct.pack(f'<{len(v)}f', *v))
        self.doc.setdefault('bufferViews', []).append({'buffer': 0, 'byteOffset': off, 'byteLength': len(self.bin) - off})
        acc = {'bufferView': len(self.doc['bufferViews']) - 1, 'componentType': 5126, 'count': len(values), 'type': kind}
        if minmax: acc['min'] = [min(v[0] for v in values)]; acc['max'] = [max(v[0] for v in values)]
        self.doc['accessors'].append(acc); return len(self.doc['accessors']) - 1
    def save(self, path):
        while len(self.bin) % 4: self.bin.append(0)
        self.doc['buffers'] = [{'byteLength': len(self.bin)}]
        text = json.dumps(self.doc, separators=(',', ':')).encode()
        while len(text) % 4: text += b' '
        with open(path, 'wb') as f:
            f.write(struct.pack('<III', 0x46546C67, 2, 12 + 8 + len(text) + 8 + len(self.bin)))
            f.write(struct.pack('<II', len(text), 0x4E4F534A)); f.write(text)
            f.write(struct.pack('<II', len(self.bin), 0x004E4942)); f.write(self.bin)

def sample(glb, channel, sampler, t):
    times = [v[0] for v in glb.accessor(sampler['input'])]; values = glb.accessor(sampler['output'])
    if t <= times[0]: return values[0]
    if t >= times[-1]: return values[-1]
    for k in range(len(times) - 1):
        if times[k] <= t <= times[k+1]:
            if sampler.get('interpolation', 'LINEAR') == 'STEP': return values[k]
            return slerp(values[k], values[k+1], (t - times[k]) / max(times[k+1] - times[k], 1e-9))
    return values[-1]

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('source'); ap.add_argument('target'); ap.add_argument('out')
    ap.add_argument('--map', default='mannequin-vrm'); ap.add_argument('--fps', type=float, default=30)
    ap.add_argument('--root-offset', type=float, nargs=3, default=None)
    ap.add_argument('--pose', nargs=3, action='append', metavar=('BONE', 'AXIS', 'DEGREES'), help='turn a mapped target bone about a world axis (x/y/z) for every clip; repeatable')
    ap.add_argument('--match-facing', action='store_true', help='turn the target so it faces the way the source rig faces')
    a = ap.parse_args()
    mapping = dict(PRESETS[a.map]) if a.map in PRESETS else json.load(open(a.map, encoding='utf-8'))
    left, right = mapping.pop('left_arm'), mapping.pop('right_arm')
    src, dst = Glb(a.source), Glb(a.target)
    for s, t in mapping.items():
        if s not in src.index: raise SystemExit(f'Source bone missing: {s}')
        if t not in dst.index: raise SystemExit(f'Target bone missing: {t}')
    src_rest_rot, src_rest_pos = src.globals({}); dst_rest_rot, dst_rest_pos = dst.globals({})
    # Facing: yaw that turns the source's right-to-left shoulder line onto the target's.
    sv = [src_rest_pos[src.index[left[0]]][k] - src_rest_pos[src.index[right[0]]][k] for k in range(3)]
    tv = [dst_rest_pos[dst.index[left[1]]][k] - dst_rest_pos[dst.index[right[1]]][k] for k in range(3)]
    yaw = math.atan2(sv[2], sv[0]) - math.atan2(tv[2], tv[0])
    Y = (0.0, math.sin(yaw/2), 0.0, math.cos(yaw/2))
    # Pose corrections (--pose BONE AXIS DEGREES): turn a mapped target bone, and everything below it, about a
    # world axis before the motion is applied, e.g. arms down when the source clips keep a T-pose's arms raised.
    offsets = {}
    for bone, axis, deg in a.pose or []:
        if bone not in dst.index or dst.index[bone] not in {dst.index[t] for t in mapping.values()}: raise SystemExit(f'--pose bone must be a mapped target bone: {bone}')
        v = {'x': (1, 0, 0), 'y': (0, 1, 0), 'z': (0, 0, 1)}[axis.lower()]; h = math.radians(float(deg)) / 2
        offsets[dst.index[bone]] = (v[0]*math.sin(h), v[1]*math.sin(h), v[2]*math.sin(h), math.cos(h))
    if offsets:
        adjusted = {}
        for i in dst.order():
            w = qnorm(qmul(adjusted[dst.parent[i]], dst.rest_rot(i))) if i in dst.parent else qnorm(dst.rest_rot(i))
            adjusted[i] = qnorm(qmul(offsets[i], w)) if i in offsets else w
        dst_rest_rot = adjusted
    pairs = [(src.index[s], dst.index[t]) for s, t in mapping.items()]
    mapped = {t: s for s, t in pairs}
    dst.doc['animations'] = []
    for anim in src.doc.get('animations', []):
        channels = [c for c in anim['channels'] if c['target']['path'] == 'rotation']
        if not channels: continue
        end = max(src.accessor(anim['samplers'][c['sampler']]['input'])[-1][0] for c in channels)
        frames = max(2, int(round(end * a.fps)) + 1); times = [(end * k / (frames - 1),) for k in range(frames)]
        tracks = {t: [] for _, t in pairs}
        for (time,) in times:
            local = {c['target']['node']: tuple(sample(src, c, anim['samplers'][c['sampler']], time)) for c in channels}
            g_rot, _ = src.globals(local)
            out_rot = {}
            for i in dst.order():
                parent = out_rot.get(dst.parent[i], (0, 0, 0, 1)) if i in dst.parent else (0, 0, 0, 1)
                if i in mapped:
                    s = mapped[i]; delta = qmul(g_rot[s], qinv(src_rest_rot[s])); delta = qmul(qmul(Y, delta), qinv(Y))
                    world = qnorm(qmul(delta, dst_rest_rot[i])); loc = qnorm(qmul(qinv(parent), world))
                    if tracks[i] and sum(x*y for x, y in zip(tracks[i][-1], loc)) < 0: loc = tuple(-v for v in loc)
                    tracks[i].append(loc); out_rot[i] = world
                else: out_rot[i] = qnorm(qmul(parent, dst.rest_rot(i)))
        t_acc = dst.add(times, 'SCALAR', minmax=True)
        samplers, chans = [], []
        for node, values in tracks.items():
            samplers.append({'input': t_acc, 'output': dst.add(values, 'VEC4'), 'interpolation': 'LINEAR'})
            chans.append({'sampler': len(samplers) - 1, 'target': {'node': node, 'path': 'rotation'}})
        dst.doc['animations'].append({'name': anim.get('name', f'Clip{len(dst.doc["animations"])}'), 'samplers': samplers, 'channels': chans})
        print(f"{anim.get('name')}: {frames} frames, {len(chans)} bones")
    if a.root_offset or a.match_facing:
        scene = dst.doc['scenes'][dst.doc.get('scene', 0)]; root = {'name': 'RetargetRoot', 'children': list(scene['nodes'])}
        if a.root_offset: root['translation'] = list(a.root_offset)
        if a.match_facing and abs(math.sin(yaw/2)) > 1e-6: root['rotation'] = [0.0, math.sin(-yaw/2), 0.0, math.cos(-yaw/2)]
        dst.nodes.append(root); scene['nodes'] = [len(dst.nodes) - 1]
    dst.save(a.out)

if __name__ == '__main__':
    main()
