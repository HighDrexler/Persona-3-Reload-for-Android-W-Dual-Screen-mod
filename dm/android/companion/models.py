#!/usr/bin/env python3
"""The Personas in 3D, for extract.py: what the game's own status screen shows (BP_UIPsNNNN -> the actor -> its skeletal mesh, textures and idle animation), as model/<code>.bin and, for each of its materials, model/<code>_<n><c|s|m>.jpg: colour, shadow tint, masks.

Cooked Unreal 4.27. The mesh: one LOD, inline, 16-bit indices, four or eight weights a vertex. The animation: FUECompressedAnimData with per-track compression, the same in all of them; every track's
length is checked against the next one's offset. The pose is baked: for each frame and each bone the mesh uses, the matrix from rest to pose, so the device only blends two frames.

model/<code>.bin, little-endian: "P3M1", i32 vertices, indices, parts, bones, frames, f32 seconds, f32[6] bounds over the animation, f32 move and turn scale; parts (i32 first index, count, kind, material); vertices
(f32 x y z, i8 normal x y z 0, f32 u v, u8 bone[4], u8 weight[4]); u16 indices; matrices i16[frames][bones][12], rows, /32767 times the scale (move for the fourth column). Kinds: 0 solid, 1 metal, 2 light, 3 glass."""
import io, os, re, struct
import numpy as np


def tags(p):   # past a package's tagged properties
    while p.name() != 'None':
        t = p.name(); size, _ = p.u('<2i')
        if t == 'StructProperty': p.name(); p.o += 16
        elif t == 'BoolProperty': p.u('<B')
        elif t in ('ByteProperty', 'EnumProperty', 'ArrayProperty', 'SetProperty'): p.name()
        elif t == 'MapProperty': p.name(); p.name()
        if p.u('<B'): p.o += 16
        p.o += size


def array(p, f): n = p.u('<i'); r = np.frombuffer(p.b, f, n, p.o); p.o += r.nbytes; return r
def bulk(p): e, n = p.u('<2i'); d = p.b[p.o:p.o + e * n]; p.o += e * n; return e, d
def skeleton(p): info = [(p.name(), p.u('<i')) for _ in range(p.u('<i'))]; pose = [p.u('<10f') for _ in range(p.u('<i'))]; [(p.name(), p.u('<i')) for _ in range(p.u('<i'))]; return info, pose


def mesh(p):
    p.o = p.exports[-1]; tags(p); p.o += 4 + 2 + 28
    mats = [(p.u('<i'), p.name(), p.u('<i'), p.u('<2i4f'))[1] for _ in range(p.u('<i'))]; info, pose = skeleton(p); cooked, lods = p.u('<2i'); p.o += 2; out, inline = p.u('<2i'); array(p, '<u2')
    if cooked != 1 or out or not inline: raise ValueError(f'an unknown mesh layout ({cooked} {lods} {out} {inline})')
    secs = []
    for _ in range(p.u('<i')):
        p.o += 2; mat, first, tris = p.u('<H2I'); p.o += 4 + 1 + 4; base, cloth = p.u('<Ii'); bones = array(p, '<u2'); n, inf = p.u('<2i'); p.o += 2 + 16 + 4; array(p, '<u4'); k = p.u('<i'); p.o += 8 * k; off = p.u('<i')
        if cloth: raise ValueError('cloth')
        if not off: secs.append((mat, first, tris, base, n, bones))
    array(p, '<u2'); p.o += 4 + 2 + 1; e, d = bulk(p); idx = np.frombuffer(d, f'<u{e}').astype(np.int64); p.o += 8; pos = np.frombuffer(bulk(p)[1], '<f4').reshape(-1, 3)
    p.o += 2; ntc, nv, full, hi = p.u('<4i'); tan = np.frombuffer(bulk(p)[1], np.int8).reshape(nv, -1); uv = np.frombuffer(bulk(p)[1], '<f4' if full else '<f2').reshape(nv, ntc, 2)[:, 0].astype('<f4')
    p.o += 2; var, inf, _, _, wide = p.u('<5i'); w = np.frombuffer(bulk(p)[1], np.uint8).reshape(nv, -1)
    if hi or var or wide or w.shape[1] != 2 * inf: raise ValueError('an unknown vertex layout')
    return mats, info, pose, secs, idx, pos, tan[:, 4:7], uv, w[:, :inf], w[:, inf:]


def track(d, o, frames, turn):   # -> key times in frames, values, end
    h = struct.unpack_from('<I', d, o)[0]; n, fl, kf = h & 0xffffff, h >> 24 & 15, h >> 28; o += 4; on = [i for i in range(3) if (fl & 7 or 7) >> i & 1]; k = len(on); v = np.zeros((n, 3))
    if kf == 1: v[:, on] = np.frombuffer(d, '<f4', n * k, o).reshape(n, k); o += 4 * n * k
    elif kf == 2: q = np.frombuffer(d, '<u2', n * k, o).reshape(n, k).astype(float); v[:, on] = (q - 32767) / 32767 if turn else q - 255; o += 2 * n * k
    elif kf == 3:
        b = np.frombuffer(d, '<f4', 2 * k, o).reshape(k, 2); o += 8 * k; u = np.frombuffer(d, '<u4', n, o); o += 4 * n
        c = [(u >> 21, 1023), (u >> 10 & 2047, 1023), (u & 1023, 511)] if turn else [(u & 1023, 511), (u >> 10 & 2047, 1023), (u >> 21, 1023)]
        for i, j in enumerate(on): v[:, j] = (c[j][0].astype(float) - c[j][1]) / c[j][1] * b[i, 1] + b[i, 0]
    elif kf != 6: raise ValueError(f'key format {kf}')
    t = np.linspace(0, frames - 1, n) if n > 1 else np.zeros(1)
    if fl & 8: o = o + 3 & ~3; f = np.dtype('u1' if frames <= 256 else '<u2'); t = np.frombuffer(d, f, n, o).astype(float); o += n * f.itemsize
    return t, v, o + 3 & ~3


def animation(p):   # -> frames, seconds, [(skeleton bone, move, turn, size)], each (times, values) or None
    pr = p.asset(); p.o += 4 + 16 + 2 + 4 + 4; bones = [p.u('<i') for _ in range(p.u('<i'))]; [p.name() for _ in range(p.u('<i'))]; nb, at = p.u('<2i')
    if at: raise ValueError('an unknown animation layout')
    d = p.b[p.o:p.o + nb]; p.o += nb; codec = p.fstr(); p.fstr(); n = p.u('<i'); p.o += n; nf, fmt, size, nt, ns, strip = p.u('<iIiiii'); off = struct.unpack_from(f'<{nt + ns}i', d); base = 4 * (nt + ns)
    if fmt != 0x06060602 or 'PerTrack' not in codec: raise ValueError(f'codec {codec}')
    ends, out = [], []
    for i, bone in enumerate(bones):
        r = [bone]
        for o, turn in ((off[2 * i], False), (off[2 * i + 1], True), (off[nt + i * strip] if ns else -1, False)):
            if o < 0: r.append(None); continue
            t, v, e = track(d, base + o, nf, turn); ends.append((o, e - base)); r.append((t, v))
        out.append(r)
    ends.sort()
    if any(a[1] != b[0] for a, b in zip(ends, ends[1:])) or ends[-1][1] != size: raise ValueError('the tracks do not fill the data')
    return nf, pr['SequenceLength'], out


def keys(tr, f, turn):   # a track's value on every frame
    t, v = tr
    if turn: v = np.concatenate([v, np.sqrt(np.maximum(0, 1 - (v * v).sum(1)))[:, None]], 1)
    if len(t) == 1: return np.repeat(v, len(f), 0)
    i = np.clip(np.searchsorted(t, f, 'right') - 1, 0, len(t) - 2); a = ((f - t[i]) / (t[i + 1] - t[i]))[:, None].clip(0, 1); x, y = v[i], v[i + 1]
    if turn: y = np.where((x * y).sum(1, keepdims=True) < 0, -y, y); r = x + (y - x) * a; return r / np.linalg.norm(r, axis=1, keepdims=True)
    return x + (y - x) * a


def local(q, t, s):   # [frames, 4], [frames, 3], [frames, 3] -> 4x4
    x, y, z, w = q.T; m = np.zeros((len(q), 4, 4)); m[:, 3, 3] = 1; m[:, :3, 3] = t
    m[:, 0, 0] = 1 - 2 * (y * y + z * z); m[:, 0, 1] = 2 * (x * y - z * w); m[:, 0, 2] = 2 * (x * z + y * w); m[:, 1, 0] = 2 * (x * y + z * w); m[:, 1, 1] = 1 - 2 * (x * x + z * z); m[:, 1, 2] = 2 * (y * z - x * w)
    m[:, 2, 0] = 2 * (x * z - y * w); m[:, 2, 1] = 2 * (y * z + x * w); m[:, 2, 2] = 1 - 2 * (x * x + y * y); m[:, :3, :3] *= s[:, None, :]; return m


def chain(info, loc): g = []; [g.append(loc[i] if par < 0 else g[par] @ loc[i]) for i, (_, par) in enumerate(info)]; return g


def kind(mat): return 1 if 'SiMe' in mat else 2 if 'SiBaAd' in mat else 3 if 'SiGl' in mat else 0


def bake(sk, skel, idle):
    """The three packages -> the .bin, every material's name."""
    mats, info, pose, secs, idx, pos, nor, uv, bi, bw = mesh(sk); skel.o = skel.exports[-1]; tags(skel); skel.o += 4; sinfo, _ = skeleton(skel); where = {n: i for i, (n, _) in enumerate(info)}
    nf, sec, tracks = animation(idle); fr = np.arange(nf, dtype=float); one = np.ones(1); rest = [tuple(np.array([x]) for x in (r[:4], r[4:7], r[7:])) for r in pose]; loc = [local(*(np.repeat(x, nf, 0) for x in r)) for r in rest]
    for bone, mv, tn, sz in tracks:
        i = where.get(sinfo[bone][0])
        if i is None: continue
        q, t, s = (np.repeat(x, nf, 0) for x in rest[i]); loc[i] = local(keys(tn, fr, True) if tn else q, keys(mv, fr, False) if mv else t, keys(sz, fr, False) if sz else s)
    inv = [np.linalg.inv(m[0]) for m in chain(info, [local(*r) for r in rest])]; skin = [g @ i for g, i in zip(chain(info, loc), inv)]
    bone = np.zeros_like(bi, dtype=np.int64)
    for _, _, _, base, n, bm in secs: bone[base:base + n] = bm[np.minimum(bi[base:base + n], len(bm) - 1)]
    if bw.shape[1] > 4: o = np.argsort(-bw.astype(int), 1, kind='stable')[:, :4]; bone, bw = np.take_along_axis(bone, o, 1), np.take_along_axis(bw, o, 1)
    weight = bw / np.maximum(1, bw.sum(1, keepdims=True, dtype=np.int64)); used = np.unique(bone[bw > 0]); place = np.zeros(len(info), np.int64); place[used] = np.arange(len(used)); bone = np.where(bw > 0, place[bone], 0); m = np.stack([skin[b] for b in used], 1)[:, :, :3]
    if len(used) > 255: raise ValueError(f'{len(used)} bones')
    h = np.concatenate([pos, np.ones((len(pos), 1), np.float32)], 1); drawn = np.unique(np.concatenate([idx[s[1]:s[1] + 3 * s[2]] for s in secs]))
    at = np.stack([np.einsum('vk,vkij,vj->vi', weight, m[f][bone], h) for f in range(0, nf, 6)]); seen = at[:, :, 2].max(0) > -400   # a second form waits far below the floor (Anat)
    drawn = drawn[seen[drawn]]; lo, hi = at[:, drawn].min((0, 1)), at[:, drawn].max((0, 1)); faces = [(s[0], (t := idx[s[1]:s[1] + 3 * s[2]].reshape(-1, 3))[seen[t].any(1)].ravel()) for s in secs]
    move, turn = max(1e-6, float(np.abs(m[..., 3]).max())), max(1e-6, float(np.abs(m[..., :3]).max())); q = np.concatenate([m[..., :3] / turn, m[..., 3:] / move], -1)
    vert = np.zeros(len(pos), [('p', '<f4', 3), ('n', 'i1', 4), ('t', '<f4', 2), ('b', 'u1', 4), ('w', 'u1', 4)]); vert['p'] = pos; vert['n'][:, :3] = nor; vert['t'] = uv; vert['b'] = bone; w8 = np.rint(weight * 255).astype(int); w8[np.arange(len(w8)), w8.argmax(1)] += 255 - w8.sum(1); vert['w'] = w8; at = 0
    parts = sorted(((kind(mats[s]), s, t) for s, t in faces), key=lambda x: x[0]); order = np.concatenate([t for _, _, t in parts]).astype('<u2'); o = io.BytesIO(); at = 0
    o.write(b'P3M1' + struct.pack('<5i', len(pos), len(order), len(parts), len(used), nf) + struct.pack('<f6f2f', sec, *lo, *hi, move, turn))
    for k, s, t in parts: o.write(struct.pack('<4i', at, len(t), k, s)); at += len(t)
    o.write(vert.tobytes() + order.tobytes() + np.rint(q * 32767).astype('<i2').tobytes()); return o.getvalue(), mats


def pack(g, Package, texture, put):
    """All of it, through put(name, bytes); returns the table's rows (Persona, code)."""
    ids = models(g, Package); good = set()
    for code in sorted(set(ids.values())):
        d = f'Characters/Persona/{code}/'; one = lambda rx: Package(g.read(g.find(d + rx)[0])); sk = one(rf'Models/SK_{code}\.uasset$')
        try: b, mats = bake(sk, one(rf'SKEL_{code}\.uasset$'), one(r'AnmBattle/.*BTL0001_BASE_Idle\.uasset$'))
        except ValueError as e: print(f'{code}: {e}; its Personas stay flat'); continue
        for k, m in enumerate(mats):   # slot M_00_SiBaMkPs_00 -> MI_<code>_00_SiBaMkPs -> its pictures
            n = re.match(r'M_(\d+)_([A-Za-z]+)', m); mi = sorted((f for f in g.find(rf'{d}Models/MI_.*_{n[1]}_Si[A-Za-z]+\.uasset$')), key=lambda f: -len(os.path.commonprefix([f.rsplit('_', 1)[1].lower(), n[2].lower() + '.uasset']))) if n else []; names = Package(g.read(mi[0])).names if mi else []
            for t, s, big in (('c', 'Col', 1024), ('s', 'ShC', 512), ('m', 'MkA', 512)):
                f = [x for x in names if re.search(rf'/T_Ps\w+_{s}$', x)]
                if not f: continue
                im = texture(g, g.find(f[0].split('/Game/')[-1] + r'\.uasset$')[0]).convert('RGB'); im.thumbnail((big, big)); o = io.BytesIO(); im.save(o, 'JPEG', quality=92, subsampling=0); put(f'model/{code}_{k}{t}.jpg', o.getvalue())
        put(f'model/{code}.bin', b); good.add(code)
    return [(i, c) for i, c in sorted(ids.items()) if c in good]


def models(g, Package):
    """{Persona id: model code} from the status screen's actors; a code's number may be in the name's index, so it comes from the class name."""
    r = {}
    for f in g.find(r'Blueprints/UI/Personas/BP_UIPs\d+\.uasset$'):
        c = {m[1] for n in Package(g.read(f)).names if (m := re.fullmatch(r'BP_(Ps\d{4}_\d{3})_C', n))}
        if len(c) == 1: r[int(re.search(r'UIPs(\d+)', f)[1])] = c.pop()
    return r
