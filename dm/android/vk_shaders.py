#!/usr/bin/env python3
"""The game's shaders as SPIR-V for nvn_vk.c: shader_split.py's packages -> the translator (xlate/, Vulkan jobs) -> one library file.

  vk_shaders.py translate <split dir> <work dir> [--seen shader_seen.tsv] [-j N]   <work dir>/spv/<key>.spv and .res.json (a key already there is kept)
  vk_shaders.py pack <work dir> <library>                                         the library nvn_vk.c reads (vk_shaders.h); VAL = spirv-val checks every module
  vk_shaders.py stats <work dir>                                                  what the translated shaders need from the device and the renderer
XLATE = the translator (dm/android/xlate built to an executable). <split dir> holds pkg/ and shader_facts.tsv and, like everything made from it, stays out of the repository."""
import argparse, array, collections, concurrent.futures as cf, glob, json, os, re, struct, subprocess, sys, tempfile, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, '../gfx/tools'))
import dmsh_ampere as ampere
SB_ALIGN = 64   # the Adreno 740's minStorageBufferOffsetAlignment

def records(pkg):
    for path in sorted(glob.glob(os.path.join(pkg, '*.bin'))):
        stage = os.path.basename(path)[:2]; d = open(path, 'rb').read(); o = 0
        while o < len(d):
            assert d[o:o + 8] == b'BTCDBTCD', (path, o)
            nctl, ncode = struct.unpack_from('<2I', d, o + 0x28); c = o + 0x38
            yield d[o + 8:o + 16].hex(), stage, d[c:c + ncode], d[c + ncode:c + ncode + nctl]
            o = c + ncode + nctl

def job(key, stage, code, ctl, facts, w):
    """dmsh_build.py job_for, for an NVN2 vertex, pixel, geometry or compute shader"""
    if not ampere.is_nvn2(ctl): raise ValueError('not an NVN2 record')
    c1 = ampere.c1_segment(ctl, code); code = code[:ampere.inst_len(ctl)]
    if c1: open(os.path.join(w, '../spv', key + '.c1'), 'wb').write(c1)
    p = os.path.join(w, key + '.bin'); open(p, 'wb').write(code)
    j = {'key': key, 'stage': stage, 'code': p, 'c1': c1.hex(), 'arch': 'sm86', 'vulkan': {'sb_align': SB_ALIGN}, 'debug': False, 'reduced': True, 'tex': {}, 'img': {}, 'attr': {}, 'fout': {}}
    if stage == 'cs':
        push = [4 * n for n in ctl[0xa9:0xb1]]
        j['nvn2_cs'] = [*ctl[0xb1:0xb4], struct.unpack_from('<H', ctl, 0xba)[0], push[0], *ctl[0xb4:0xb6], *push[1:]]
    if stage == 'ps' and ampere.early_fragment_tests(ctl): j['early_fragment_tests'] = True
    j.update(facts.get(key, {}))
    return j

def image_types(j, out):
    f = os.path.join(out, j['key'] + '.res.json')
    if not os.path.exists(f): return False
    r = json.load(open(f)); t = {(i['cbuf_slot'], i['handle']): i['type'] for i in r['images'] if i['array'] == 1 and i['cbuf_slot'] >= 3}
    j['handles'] = {f'{c}:{h}': {0x103: '2darray', 4: '3d'}[t[c, h]] for c, h in ((x['cbuf_slot'], x['handle']) for x in r['textures'] if x['type'] == 3) if t.get((c, h)) in (0x103, 4)}
    return bool(j['handles'])

def translate(a):
    facts = {}
    for ln in open(os.path.join(a.split, 'shader_facts.tsv'), encoding='utf-8'):
        if ln.strip() and ln[0] != '#': k, v = ln.rstrip('\n').split('\t', 1); facts[k] = json.loads(v)
    want = {ln.split('\t')[0] for ln in open(a.seen) if ln[:1] not in ('#', 'k', '\n')} if a.seen else None
    out, w = os.path.join(a.work, 'spv'), os.path.join(a.work, 'code'); os.makedirs(out, exist_ok=True); os.makedirs(w, exist_ok=True)
    jobs, skipped, found = [], collections.Counter(), 0
    for key, stage, code, ctl in records(os.path.join(a.split, 'pkg')):
        if want is not None and key not in want: continue
        found += 1
        if os.path.exists(os.path.join(out, key + '.res.json')): skipped['done before'] += 1; continue
        if stage not in ('vs', 'ps', 'gs', 'cs'): skipped['stage ' + stage] += 1; continue
        try: jobs.append(job(key, stage, code, ctl, facts, w))
        except ValueError as e: skipped[str(e)] += 1
    print(f'{found} shaders' + (f' of {len(want)} asked for' if want is not None else '') + f', {len(jobs)} to translate; skipped {dict(skipped)}', flush=True)
    parts = [jobs[i:i + 256] for i in range(0, len(jobs), 256)]
    def run(n):
        f = os.path.join(a.work, f'jobs{n}.json'); json.dump(parts[n], open(f, 'w'))
        r = subprocess.run([os.environ['XLATE'], f, out], capture_output=True, text=True, encoding='utf-8', errors='replace'); os.remove(f)
        again = [j for j in parts[n] if image_types(j, out)]   # a size query on a handle in a uniform buffer was taken as 2D, and the shader writes an image of another type by that handle
        if again:
            json.dump(again, open(f, 'w')); r2 = subprocess.run([os.environ['XLATE'], f, out], capture_output=True, text=True, encoding='utf-8', errors='replace'); os.remove(f); r.stderr += r2.stderr
        for j in parts[n]: os.remove(j['code'])
        return r.stdout.strip().splitlines()[-1:], r.stderr
    with cf.ThreadPoolExecutor(a.j) as ex:
        errs = []
        for n, (last, err) in enumerate(ex.map(run, range(len(parts)))): errs += err.splitlines(); print(f'{n + 1}/{len(parts)} {" ".join(last)}', flush=True)
    open(os.path.join(a.work, 'errors.txt'), 'w', encoding='utf-8').write('\n'.join(errs))
    print(f'{len(errs)} error lines' + (': ' + errs[0] if errs else ''))

def words(spv):
    i = 5
    while i < len(spv): n = spv[i] >> 16; yield spv[i] & 0xffff, spv[i + 1:i + n]; i += max(n, 1)

def stats(a):
    caps, exts, binds, notes, sizes = collections.Counter(), collections.Counter(), collections.Counter(), collections.Counter(), []
    for f in glob.glob(os.path.join(a.work, 'spv', '*.spv')):
        d = open(f, 'rb').read(); sizes.append(len(d)); st = None; s = struct.unpack(f'<{len(d) // 4}I', d)
        r = json.load(open(f[:-4] + '.res.json')); st = r['stage']
        for op, w in words(s):
            if op == 17: caps[st, w[0]] += 1
            elif op == 10: exts[b''.join(struct.pack('<I', x) for x in w).split(b'\0')[0].decode()] += 1
            elif op == 54: break
        for b in r['cbufs']: binds[st, 'cbuf', b['slot']] += 1
        for b in r['sbufs']: binds[st, 'sbuf', b['cb_slot'], hex(b['cb_offset'] * 4) if b['cb_slot'] == 0 else ''] += 1
        for k in ('textures', 'images'):
            for t in r[k]: binds[st, k, 'cb', t['cbuf_slot'] & 0xffff if t['cbuf_slot'] >= 0 else -1, 'handle type', t['handle'] >> 28, 'type', t['type'], 'array' if t['array'] > 1 else '', 'separate' if t['separate'] else ''] += 1
        for n in r['notes']: notes[' '.join(x for x in n.split() if not any(c.isdigit() for c in x))[:110]] += 1
    print(len(sizes), 'shaders,', sum(sizes) >> 20, 'MB, largest', max(sizes))
    for name, c in ('capabilities', caps), ('extensions', exts), ('bindings', binds), ('notes', notes):
        print('--', name); [print(f'{n:7} ', *(k if isinstance(k, tuple) else (k,))) for k, n in c.most_common(90)]

UBO, C0, C1, C2, PUSH, SSBO, UBO_PTR, SSBO_UBO, SSBO_PUSH, GMAP, GLOG, TEX, TBUF, IMG, IBUF, SUPPORT, TEXQ = range(1, 18)
DIM = {3: 0, 0x103: 1, 4: 2, 5: 3, 0x105: 4, 2: 5, 0x203: 6, 1: 7, 0x101: 8}   # SamplerType without its shadow bit -> VKS_2D ...
POOL_IMG = {0: 8, 1: 9, 2: 10, 5: 11}
SSBO_BASE = {'vs': 0x110, 'gs': 0x410, 'ps': 0x510, 'cs': 0x310}; STAGES = ('vs', 'ps', 'gs', 'cs')
BUF_SLOTS = 8   # buffer textures per graphics stage: the vertex shader's words of the push constants, then the pixel shader's
DROP_OPS = {3, 4, 5, 6, 7, 8, 317, 330}   # OpSource* OpName OpMemberName OpString OpLine OpNoLine OpModuleProcessed

def bindings(r):
    """-> the records of vk_shaders.h, {binding: set 2's binding} of the pool arrays, {binding: new binding} of the others (an array takes as many numbers as it has elements: they are numbered afresh)"""
    out, pool, st, num = [], {}, r['stage'], {}
    def add(binding, kind, flags=0, dim=0, ty=0, bank=(0, 0), reg=0, off=(0, 0)): out.append(struct.pack('<H8B2HH', num.setdefault(binding, len(num)), kind, flags, dim, ty, *bank, reg, 0, *off, 0))
    for b in r['cbufs']:
        n = b['slot']
        if n in (0, 1, 2, 24): add(b['binding'], {0: C0, 1: C1, 2: C2, 24: PUSH}[n])
        elif 3 <= n <= 16: add(b['binding'], UBO, reg=n - 3)
        else: raise ValueError(f'constant bank {n}')
    for b in r['sbufs']:
        bank, off, w = b['cb_slot'], b['cb_offset'] * 4, b['flags'] & 1
        if bank == 0xff: add(b['binding'], GLOG if b['cb_offset'] else GMAP, w)
        elif bank == 0 and SSBO_BASE[st] <= off < SSBO_BASE[st] + 256 and not off & 15: add(b['binding'], SSBO, w, reg=(off - SSBO_BASE[st]) // 16)
        elif bank == 0 and st == 'cs' and 0x210 <= off < 0x310 and not off & 15: add(b['binding'], UBO_PTR, w, reg=(off - 0x210) // 16)
        elif bank == 24: add(b['binding'], SSBO_PUSH, w, off=(off, 0))
        elif 3 <= bank <= 16: add(b['binding'], SSBO_UBO, w, reg=bank - 3, off=(off, 0))
        else: raise ValueError(f'storage buffer address at c[{bank}] {off:#x}')
    for k in ('textures', 'images'):
        for t in r[k]:
            img, h, cb, ty = k == 'images', t['handle'], t['cbuf_slot'], t['type']
            if ty == 0 and t['array'] == 1: raise ValueError('a sampler of its own')
            dim = DIM.get(ty & 0x3ff) if ty else None
            if ty and dim is None: raise ValueError(f'texture type {ty:#x}')
            if t['array'] > 1:
                if h >> 28 != 4 or img and dim not in POOL_IMG: raise ValueError(f'handle array {h:#x} of {t["array"]}')
                pool[t['binding']] = 7 if not ty else POOL_IMG[dim] if img else dim; continue
            b0 = cb & 0xffff if cb >= 0 else 2; b1 = (cb >> 16) - 1 if cb >= 0 and cb >> 16 else b0; ht = h >> 28
            if ht > 3: raise ValueError(f'handle type {ht}')
            add(t['binding'], (IBUF if img else TBUF) if dim == 5 else IMG if img else TEX, (t['flags'] & 1 if img else 0) | (2 if ty & 0x400 else 0), dim, ht, (b0, b1), off=((h & 0x3fff) * 4, (h >> 14 & 0x3fff) * (1 if ht == 3 else 4)))
    if len(num) != len(out): raise ValueError('two resources on one binding')
    return out, pool, num

EXT = array.array('I', b'SPV_EXT_descriptor_indexing\0'); EXT.insert(0, len(EXT) + 1 << 16 | 10)

def entry_point(w, gone):
    k = 2   # the execution model, the function, its name, then the interface
    while w[k] >> 24: k += 1
    return w[:k + 1] + array.array('I', [x for x in w[k + 1:] if x not in gone])

def per_vertex(ins, head):
    """The translator's gl_PerVertex declares 8 clip distances and a cull distance whether written or not: more than a driver must take, and work for each vertex. Keep what the shader touches"""
    member = {}; con = {}; ptr = {}; struct_of = {}
    for op, w in ins:
        if op == 72 and w[2] == 11: member[w[0], w[1]] = w[3]
        elif op == 43: con[w[1]] = w[2]
    blocks = {t for (t, m), b in member.items() if b == 0}
    for op, w in ins:
        if op == 28 and w[1] in blocks: struct_of[w[0]] = w[1], 1
        elif op == 32 and (w[2] in blocks or w[2] in struct_of): ptr[w[0]] = struct_of.get(w[2], (w[2], 0))
    var = {w[1]: ptr[w[0]] for op, w in ins if op == 59 and w[0] in ptr}; most = {t: {} for t in blocks}; keep = set()
    for op, w in ins:
        if op in (65, 66) and w[2] in var:
            t, k = var[w[2]]; ix = [con.get(x) for x in w[3 + k:]]
            if not ix or ix[0] is None: keep.add(t); continue
            most[t][ix[0]] = max(most[t].get(ix[0], 0), 8 if len(ix) > 1 and ix[1] is None else ix[1] + 1 if len(ix) > 1 else 8)
        elif op in (57, 61, 62, 63, 64): keep.update(var[x][0] for x in (w[2:3] if op == 61 else w[:2] if op < 64 and op != 57 else w[2:]) if x in var)   # the whole block at once: leave it
    for t in blocks - keep:
        n = 4
        while n > 1 and n - 1 not in most[t]: n -= 1
        for i, (op, w) in enumerate(ins):
            if op == 30 and w[0] == t:
                if len(w) != 5: break
                m = w[1:n + 1]; clip = most[t].get(2, 0); extra = []
                if n > 2 and clip < 8:   # member 2, the clip distances: as many as are written
                    f32 = next(x[1] for o, x in ins if o == 28 and x[0] == w[3]); u32 = next(x[0] for o, x in ins if o == 43 and x[1] == next(y[2] for p, y in ins if p == 28 and y[0] == w[3]))
                    c, a = head[3], head[3] + 1; head[3] += 2; m[2] = a; extra = [(43, array.array('I', [u32, c, max(clip, 1)])), (28, array.array('I', [a, f32, c]))]
                ins[i] = op, array.array('I', [t]) + m; ins[i:i] = extra; break
        else: continue
        ins[:] = [(op, w) for op, w in ins if not (op in (6, 72) and w[0] == t and w[1] >= n and not len(w) == 0)]

def buffers(ins, head):
    """Unreal keeps normals, texture coordinates, bones and more in buffer textures. The console reads a buffer with the instruction that reads a 1D texture, so without an answer for the slot the translator
    made each such read a 2D one, (x & 16383, x >> 14). Nothing else makes that pattern: here it becomes a read of a texel buffer at x, plus the elements between the 64-byte boundary the view starts at
    and the buffer's own start. Those come from the push constants, a word per slot (BUF_PUSH by stage), or for a buffer picked by its handle from a table in set 2 -> {variable: slot}, pool bindings, new variables"""
    D, T, names, at_fn = {}, {}, {}, None; stage = next(w[0] for op, w in ins if op == 15)
    for i, (op, w) in enumerate(ins):
        if op == 43: D[w[1]] = op, w[2]
        elif op in (61, 65, 66, 80, 86, 100, 124, 194, 199): D[w[1]] = (op, *w[2:]); T[w[1]] = w[0]
        elif op == 54 and at_fn is None: at_fn = i
        elif op in (19, 21, 22, 25, 27, 28, 29, 32): names[w[0]] = op, *w[1:]
        elif op == 59: names[w[1]] = op, w[0], w[2]
    cast = lambda x: cast(D[x][1]) if D.get(x, (0,))[0] == 124 else x
    def index(c):
        c = D.get(c, (0,))
        if c[0] != 80 or len(c) != 3: return None
        x, y = D.get(cast(c[1]), (0,)), D.get(cast(c[2]), (0,))
        return (x[1], T[cast(c[1])]) if x[0] == 199 and y[0] == 194 and D.get(x[2]) == (43, 16383) and D.get(y[2]) == (43, 14) and cast(x[1]) == cast(y[1]) else None
    def image(x):   # the load it comes from
        while D.get(x, (0,))[0] in (86, 100): x = D[x][1]
        return D[x][1] if D.get(x, (0,))[0] == 61 else None
    reads, others, pooled = {}, set(), False
    for i, (op, w) in enumerate(ins):
        if op == 95 and (n := index(w[3])) and (v := image(w[2])) is not None: reads[i] = v, *n
        elif 87 <= op <= 98 or 103 <= op <= 107: others.add(image(w[2]))
    for i, (v, *_) in list(reads.items()):
        if v in others and D.get(v, (0,))[0] != 65 or D.get(v, (0,))[0] not in (0, 65): del reads[i]
    if not reads: return {}, set(), set()
    def fresh(): head[3] += 1; return head[3] - 1
    A = lambda *x: array.array('I', x); u32 = next(i for i, t in names.items() if t == (21, 32, 0)); f32 = next(i for i, t in names.items() if t[:2] == (22, 32)); decl, deco, slot, own = [], [], {}, set(); con = {}
    def const(n):
        if n not in con: con[n] = fresh(); decl.append((43, A(u32, con[n], n)))
        return con[n]
    img = next((i for i, t in names.items() if t == (25, f32, 5, 0, 0, 0, 1, 0)), None)
    if img is None: img = fresh(); decl.append((25, A(img, f32, 5, 0, 0, 0, 1, 0)))
    pimg = fresh(); decl.append((32, A(pimg, 0, img)))
    single = sorted({v for v, *_ in reads.values() if v not in D})
    if len(single) > BUF_SLOTS: raise ValueError(f'{len(single)} buffer textures in one shader')
    if single:
        st, pst, push, pu = fresh(), fresh(), fresh(), fresh(); decl += [(30, A(st, *[u32] * len(single))), (32, A(pst, 9, st)), (59, A(pst, push, 9)), (32, A(pu, 9, u32))]; deco.append((71, A(st, 2)))
        for n, v in enumerate(single): slot[v] = n; deco.append((72, A(st, n, 35, 4 * n + (4 * BUF_SLOTS if stage == 4 else 0)))); const(n)
    if any(v in D for v, *_ in reads.values()):
        arr, parr, tab, ra, rs, prs, bias, pbu = (fresh() for _ in range(8)); own = {tab, bias}; pooled = True
        decl += [(29, A(arr, img)), (32, A(parr, 0, arr)), (59, A(parr, tab, 0)), (29, A(ra, u32)), (30, A(rs, ra)), (32, A(prs, 12, rs)), (59, A(prs, bias, 12)), (32, A(pbu, 12, u32))]; const(0)
        deco += [(71, A(tab, 34, 2)), (71, A(tab, 33, 12)), (71, A(bias, 34, 2)), (71, A(bias, 33, 13)), (71, A(ra, 6, 4)), (71, A(rs, 2)), (72, A(rs, 0, 35, 0)), (72, A(rs, 0, 24))]
    out, moved = [], []
    for i, (op, w) in enumerate(ins):
        if i == at_fn: out += decl + moved
        if op == 59 and w[1] in slot: moved.append((59, A(pimg, w[1], 0))); continue
        if op == 61 and w[2] in slot: w = A(img, *w[1:])
        if op == 100 and image(w[2]) in slot: continue
        if i in reads:
            v, x, ty = reads[i]; p, b, n = fresh(), fresh(), fresh()
            if v in slot: out += [(65, A(pu, p, push, con[slot[v]])), (61, A(u32, b, p)), (128, A(ty, n, x, b))]; view = w[2]
            else: at = D[v][2]; q, view = fresh(), fresh(); out += [(65, A(pbu, p, bias, con[0], at)), (61, A(u32, b, p)), (128, A(ty, n, x, b)), (65, A(pimg, q, tab, at)), (61, A(img, view, q))]
            while view in D and D[view][0] == 100: view = D[view][1]
            w = A(w[0], w[1], view, n)
        out.append((op, w))
    i = next(i for i, (op, w) in enumerate(out) if 19 <= op <= 59); out[i:i] = deco; i = next(i for i, (op, w) in enumerate(out) if op != 17); out[i:i] = [] if any(op == 17 and w[0] == 46 for op, w in out) else [(17, A(46))]
    ins[:] = out; return slot, {12, 13} if pooled else set(), own

def images(ins, head):
    """The same for the buffers a compute shader writes through the pool (binding 11: Unreal's particles, their counts, the amounts of indirect draws): an Adreno's view starts at a multiple of 64 bytes, the
    console's at one of 16, so every element is counted from the view's start: + the table in set 2, by the handle's number. And an Adreno reads a view of integers through an image of floats as half floats made
    whole (a count of 300 came back as 932577280, and that many sprites hang the GPU): floats' images stay at binding 11, whose views the host makes floats, integers' (atomics) go to 14, whose views stay
    integers -> pool bindings, new variables, the integers' variables. A library with this says 1 in its head's last word"""
    ty, arr, pt, var, ints, chain, ld, T = {}, {}, {}, {}, set(), {}, {}, {}
    for op, w in ins:
        if op == 25 and w[2] == 5 and w[6] == 2: ty[w[0]] = w[1]
        elif op in (28, 29) and w[1] in ty: arr[w[0]] = ty[w[1]]
        elif op == 32 and w[2] in arr: pt[w[0]] = arr[w[2]]
        elif op == 59 and w[0] in pt: var[w[1]] = pt[w[0]]
        elif op == 21 and w[1] == 32: ints.add(w[0])
        elif op in (65, 66) and w[2] in var: chain[w[1]] = w[3]
        elif op == 61 and w[2] in chain: ld[w[1]] = chain[w[2]]
        elif op == 83 and w[2] in ld: ld[w[1]] = ld[w[2]]
        if len(w) > 1 and w[0] in ints: T[w[1]] = w[0]
    if not var: return set(), set(), set()
    whole = {v for v, t in var.items() if t in ints}
    def fresh(): head[3] += 1; return head[3] - 1
    A = lambda *x: array.array('I', x); u32 = next((w[0] for op, w in ins if op == 21 and w[1] == 32 and not w[2]), None); decl = []
    if u32 is None: u32 = fresh(); decl.append((21, A(u32, 32, 0)))
    c0, ra, rs, prs, bias, pbu = (fresh() for _ in range(6)); decl += [(43, A(u32, c0, 0)), (29, A(ra, u32)), (30, A(rs, ra)), (32, A(prs, 12, rs)), (59, A(prs, bias, 12)), (32, A(pbu, 12, u32))]
    deco = [(71, A(bias, 34, 2)), (71, A(bias, 33, 13)), (71, A(ra, 6, 4)), (71, A(rs, 2)), (72, A(rs, 0, 35, 0)), (72, A(rs, 0, 24))]; out, at_fn, n = [], True, 0
    for op, w in ins:
        if op == 54 and at_fn: out += decl; at_fn = False
        k = {98: 3, 99: 1, 60: 3}.get(op); at = None if k is None else (chain if op == 60 else ld).get(w[k - 1])
        if op in (103, 104, 106, 107) and w[2] in ld: raise ValueError('the size of a written buffer texture')
        if at is not None:
            p, b, x = fresh(), fresh(), fresh(); out += [(65, A(pbu, p, bias, c0, at)), (61, A(u32, b, p)), (128, A(T[w[k]], x, w[k], b))]; w = A(*w[:k], x, *w[k + 1:]); n += 1
        out.append((op, w))
    if n < sum(1 for op, w in ins if op == 60 and w[2] in chain or op == 98 and w[2] in ld or op == 99 and w[0] in ld): raise ValueError('a written buffer texture left as it was')
    i = next(i for i, (op, w) in enumerate(out) if 19 <= op <= 59); out[i:i] = deco; ins[:] = [(op, A(w[0], 33, 14) if op == 71 and w[1] == 33 and w[0] in whole else w) for op, w in out]; return {11, 13} | ({14} if whole else set()), {bias}, whole

WAVE = {(12, 38): 354, (12, 41): 357, (197,): 360, (128,): 349}   # UMin, UMax, or, sum -> the group instruction
def waves(ins, head):
    """The console's compiler makes a minimum, maximum, or, or sum over a subgroup of 32 reads, a lane each: r = bit k of the ballot ? op(r, lane k's value) : r. An Adreno walks its lanes for every one of them (Unreal's
    depth range of a tile: 150 ms a frame). Here such a chain becomes one reduction over clusters of 32 lanes, and what only fed it goes"""
    if sum(op == 345 for op, w in ins) < 32: return
    con, D, sts, lds = {}, {}, collections.defaultdict(list), collections.Counter(); at = {}
    for i, (op, w) in enumerate(ins):
        if op == 43: con[w[1]] = w[2]
        elif op == 62: sts[w[0]].append(w[1])
        elif op in (12, 61, 65, 81, 83, 124, 128, 169, 171, 194, 197, 199, 339, 345): D[w[1]] = (op, *w[2:]); at[w[1]] = i
    def see(x):
        while (o := D.get(x)) and (o[0] in (83, 124) or o[0] == 61 and len(sts[o[1]]) == 1 and o[1] not in D): x = o[1] if o[0] != 61 else sts[o[1]][0]
        return x
    def bit(x):   # -> the ballot and the lane a condition asks about
        o = D.get(see(x), (0,))
        if o[0] != 171 or con.get(o[2]) != 0: return None
        a = D.get(see(o[1]), (0,))
        if a[0] != 199 or con.get(a[2]) != 1: return None
        s = D.get(see(a[1]), (0,)); k, v = (con.get(s[2]), s[1]) if s[0] == 194 else (0, a[1]); b = see(v); c = D.get(b, (0,))
        return (b, k) if c[0] == 81 and c[2] == 0 and D.get(c[1], (0,))[0] == 339 else None
    def lane(x): o = D.get(see(x), (0,)); return (see(o[2]), con.get(o[3]), see(x)) if o[0] == 345 else None
    def parts(x): o = D.get(see(x), (0,)); return ((12, o[2]), o[3], o[4]) if o[0] == 12 and len(o) == 5 else ((o[0],), o[1], o[2]) if o[0] in (128, 197) else None
    done = {}
    for r, o in list(D.items()):
        if o[0] != 169 or (b := bit(o[1])) is None or b[1] != 31: continue
        x, k, p, last, how = r, 31, None, None, None
        while k >= 0:
            s = D.get(see(x), (0,)); c = bit(s[1]) if s[0] == 169 else None
            if c != (b[0], k): break
            if not k: t, acc = s[2], None
            else:
                q = parts(s[2])
                if not q or q[0] not in WAVE or how and q[0] != how: break
                how, acc, t = q
                if see(acc) != see(s[3]): break
            l = lane(t)
            if not l or l[1] != k or p is not None and l[0] != p: break
            p = l[0]
            if k == 31: last = l[2], t
            if not k and con.get(see(s[3])) != (0xffffffff if how == (12, 38) else 0): break
            x, k = acc, k - 1
        if k < 0: done[r] = last, how
    if not done: return
    T = {w[1]: w[0] for op, w in ins if op in (12, 61, 81, 83, 124, 128, 169, 194, 197, 199, 345)}; A = lambda *x: array.array('I', x); u32 = next(w[0] for op, w in ins if op == 21 and tuple(w[1:]) == (32, 0))
    def fresh(): head[3] += 1; return head[3] - 1
    c32 = next((w[1] for op, w in ins if op == 43 and w[0] == u32 and w[2] == 32), None); new = None if c32 else fresh(); c32 = c32 or new; heads = {}
    for r, ((s31, t), how) in done.items(): assert heads.setdefault(s31, how) == how
    out = []
    for i, (op, w) in enumerate(ins):
        if op == 54 and new: out.append((43, A(u32, new, 32))); new = None
        if op == 345 and w[1] in heads:
            u, g = w[3], fresh()
            if w[0] != u32: u = fresh(); out.append((124, A(u32, u, w[3])))
            out.append((WAVE[heads[w[1]]], A(u32, g, w[2], 3, u, c32))); out.append((124 if w[0] != u32 else 83, A(w[0], w[1], g))); continue
        if op == 169 and w[1] in done: t = done[w[1]][0][1]; op, w = (83 if T[t] == w[0] else 124), A(w[0], w[1], t)
        out.append((op, w))
    local = {w[1] for op, w in out if op == 59 and w[2] == 7}; pure = {12, 61, 65, 80, 81, 83, 124, 126, 127, 128, 130, 168, 169, 170, 171, 194, 195, 196, 197, 198, 199, 200, 339, 345}   # what only fed the chains
    while True:
        use = collections.Counter(); loaded = set()
        for op, w in out:
            if op in (5, 6, 10, 11, 14, 15, 16, 17, 43, 71, 72) or 19 <= op <= 33: continue   # literals, not names
            if op == 62: use[w[1]] += 1; loaded |= {w[0]} - local; use[w[0]] += w[0] not in local; continue
            if op == 59: use.update(w[3:]); continue
            use.update([w[2], *w[4:]] if op == 12 else w[2:3] if op == 81 else [w[2], *w[4:]] if 349 <= op <= 361 else w[2:] if op in pure else w[1:] if op in (245, 246, 248) else w)
        keep = [(op, w) for op, w in out if not (op in pure and not use[w[1]] or op == 62 and w[0] in local and not use[w[0]] or op == 59 and w[1] in local and not use[w[1]])]
        if len(keep) == len(out): break
        out = keep
    have = {w[1] for op, w in out if op in pure or op == 59}; gone = {w[1] for op, w in ins if op in pure or op == 59} - have; out = [(op, w) for op, w in out if not (op in (5, 71) and w[0] in gone)]
    ins[:] = [(17, A(67))] + out

def module(d, stage, pool, num):
    """The SPIR-V without debug names and unused capabilities, the pool arrays in set 2 -> bytes, vertex inputs, colour outputs"""
    s = array.array('I'); s.frombytes(d); ins, dec, ptr, loc, var, names, extra = [], {}, {}, {}, {}, {}, []; i = 5; used = set()
    while i < len(s): n = s[i] >> 16; ins.append((s[i] & 0xffff, s[i + 1:i + n])); i += n
    per_vertex(ins, s); waves(ins, s) if stage == 'cs' else None; slot, pools, own = buffers(ins, s); whole = set()
    if stage == 'cs': more, bias, whole = images(ins, s); pools = pools | more; own = own | bias
    uses = set()
    for op, w in ins:
        used.add(op)
        if op not in (5, 15, 59, 71): uses.update(w)
        if op == 5: names[w[0]] = w[1:].tobytes().split(b'\0')[0].decode()
        if op == 71 and w[0] in own: continue
        if op == 71 and w[1] in (33, 34): dec[w[0], w[1]] = w[2]
        elif op == 71 and w[1] == 30: loc[w[0]] = w[2]
        elif op == 32: ptr[w[0]] = w[2]
        elif op == 59: var[w[1]] = (w[0], w[2])
    arrays, move, new, gone, dead = set(), {}, {}, set(), set()
    for v, (pt, cls) in var.items():
        b = dec.get((v, 33))
        if b is not None and v not in uses: gone.add(v); dead.add(b); continue   # declared and never read: the support buffer, as a rule
        if cls == 0 and (b in pool or v in whole): move[v] = 14 if v in whole else pool[b]; arrays.add(ptr[pt])
        elif b is not None and b not in num:
            m = re.fullmatch(r'[vfgc]p_c(\d+)', names.get(v, ''))   # a bank the reflection left out
            if names.get(v) == 'support_buffer': rec = SUPPORT, 0
            elif names.get(v) == 'nvn_texture_query': rec = TEXQ, 0
            elif m and int(m[1]) in (0, 1, 2, 24): rec = {0: C0, 1: C1, 2: C2, 24: PUSH}[int(m[1])], 0
            elif m and 3 <= int(m[1]) <= 16: rec = UBO, int(m[1]) - 3
            else: raise ValueError(f'binding {b} ({names.get(v)}) has no record')
            num[b] = new[v] = len(num); extra.append(struct.pack('<H8B2HH', new[v], rec[0], 0, 0, 0, 0, 0, rec[1], 0, 0, 0, 0))
        elif b is not None: new[v] = num[b]
    clip = any(op == 72 and w[2] == 11 and w[3] == 3 for op, w in ins); wide = any(op == 22 and w[1] == 64 for op, w in ins)
    drop = {65, 63, 64, 62} if not any(333 <= o <= 366 for o in used) else set()
    if not wide: drop = drop | {10}   # Float64
    caps = [5302] if arrays else []   # RuntimeDescriptorArray
    if clip: caps.append(32)   # ClipDistance: written by every scene shader, never declared by the translator
    if any(op == 71 and w[1] == 11 and 36 <= w[2] <= 41 for op, w in ins) and 64 in drop: caps.append(61)   # GroupNonUniform: the subgroup's size and indices
    if any(op == 25 and w[6] == 2 and w[7] == 0 for op, w in ins): caps += [c for o, c in ((98, 55), (99, 56)) if o in used]   # images without a format: read, written
    out = array.array('I', s[:5]); caps_done = not caps; ext_done = False
    for op, w in ins:
        if op in DROP_OPS or op == 17 and w[0] in drop: continue
        if op == 59 and w[1] in gone or op == 71 and w[0] in gone: continue
        if op == 15: w = entry_point(w, gone)
        if op == 17 and not caps_done: caps_done = True; [out.extend([2 << 16 | 17, c]) for c in caps]
        if op != 17 and arrays and not ext_done: out.extend(EXT); ext_done = True
        if op == 28 and w[0] in arrays: op, w = 29, w[:2]
        if op == 71 and w[0] in move and w[1] in (33, 34): w = array.array('I', [w[0], w[1], move[w[0]] if w[1] == 33 else 2])
        if op == 71 and w[0] in new and w[1] == 33: w = array.array('I', [w[0], 33, new[w[0]]])
        if op == 71 and w[0] in new and w[1] == 34: w = array.array('I', [w[0], 34, stage == 'ps'])   # the translator puts its own constants in set 0 for every stage
        out.append(len(w) + 1 << 16 | op); out.extend(w)
    bits = lambda cls: sum({1 << l for v, l in loc.items() if v in var and var[v][1] == cls and l < 32})
    return out.tobytes(), extra, {num[b] for b in dead if b in num}, {p for b, p in pool.items() if b not in dead} | pools, {new[v]: n for v, n in slot.items()}, bits(1) if stage == 'vs' else 0, bits(3) if stage == 'ps' else 0

def as_buffer(x, bufs):   # a slot buffers() changed: the same handle, read as a texel buffer, its start in push constant word pad - 1
    n = struct.unpack_from('<H', x)[0]; return x if n not in bufs else x[:2] + bytes([TBUF, x[3], 5]) + x[5:9] + bytes([bufs[n] + 1]) + x[10:]

def pack_one(f):
    r = json.load(open(f)); key = r['key']
    try:
        b, pool, num = bindings(r); code, extra, dead, pool, bufs, attrs, outs = module(open(f[:-9] + '.spv', 'rb').read(), r['stage'], pool, num)
        b = [as_buffer(x, bufs) for x in b if struct.unpack_from('<H', x)[0] not in dead] + extra
        if os.environ.get('VAL'):
            fd, t = tempfile.mkstemp('.spv'); os.write(fd, code); os.close(fd); v = subprocess.run([os.environ['VAL'], '--target-env', 'vulkan1.3', t], capture_output=True, text=True); os.remove(t)
            if v.returncode: raise ValueError('spirv-val: ' + v.stderr.strip().splitlines()[0])
    except (ValueError, KeyError) as e: return key, f'{r["stage"]}: {e}'
    return key, (STAGES.index(r['stage']), b, open(f[:-9] + '.c1', 'rb').read() if os.path.exists(f[:-9] + '.c1') else b'', zlib.compress(code, 6), len(code), sum(1 << x for x in pool), attrs, outs)

def pack(a):
    fs = sorted(glob.glob(os.path.join(a.work, 'spv', '*.res.json'))); bad, many, good = collections.Counter(), collections.Counter(), []
    with cf.ProcessPoolExecutor(a.j) as ex:
        for key, v in ex.map(pack_one, fs, chunksize=16):
            if isinstance(v, str): bad[v] += 1; kind = re.sub(r'line \d+|%?\d+|\'[^\']*\'', '', v); many[kind] += 1; print(f'[RED] {key} {v}') if many[kind] <= 2 else None
            else: good.append((int(key, 16), v))
    good.sort(); ENT = '<Q4I2BH3I4x4x'; body, ents, at = [], [], 16 + struct.calcsize(ENT) * len(good)
    for key, (st, b, c1, z, n, pool, attrs, outs) in good:
        refl = b''.join(b) + c1; refl += bytes(-len(refl) % 8); pad = bytes(-len(z) % 8)
        ents.append(struct.pack(ENT, key, at, at + len(refl), len(z), n, st, len(b), len(c1), pool, attrs, outs)); body += [refl, z, pad]; at += len(refl) + len(z) + len(pad)
    with open(a.lib + '.part', 'wb') as o: o.write(struct.pack('<4I', 0x31534b56, len(good), SB_ALIGN, 1)); o.writelines(ents); o.writelines(body)
    os.replace(a.lib + '.part', a.lib); print(f'{len(good)} of {len(fs)} shaders packed, {at / 1e6:.1f} MB ({sum(v[4] for _, v in good) / 1e6:.0f} MB of SPIR-V); left out {sum(bad.values())}')

def upgrade(a):
    """A library packed before images(): its 540 compute shaders that write buffer textures get it, everything else is copied"""
    f = open(a.old, 'rb'); m, n, al, v = struct.unpack('<4I', f.read(16)); ENT = '<Q4I2BH3I4x4x'; S = struct.calcsize(ENT); E = [struct.unpack_from(ENT, x) for x in [f.read(S) for _ in range(n)]]; assert m == 0x31534b56 and v == 0, 'not a library of version 0'
    at = 16 + S * n; o = open(a.lib + '.part', 'wb'); o.seek(at); ents, done, bad = [], 0, 0
    for key, ra, ca, z, sz, st, nb, c1, pool, attrs, outs in E:
        f.seek(ra); refl = f.read(ca - ra); code = f.read(z)
        if st == 3 and pool >> 11 & 1:
            s = array.array('I'); s.frombytes(zlib.decompress(code)); ins, i = [], 5
            while i < len(s): k = s[i] >> 16; ins.append((s[i] & 0xffff, s[i + 1:i + k])); i += k
            more = images(ins, s)[0]; out = s[:5]
            for op, w in ins: out.append(len(w) + 1 << 16 | op); out.extend(w)
            b = out.tobytes(); pool |= sum(1 << x for x in more); code, sz = zlib.compress(b, 6), len(b); z = len(code); done += bool(more)
            if os.environ.get('VAL'):
                fd, t = tempfile.mkstemp('.spv'); os.write(fd, b); os.close(fd); r = subprocess.run([os.environ['VAL'], '--target-env', 'vulkan1.3', t], capture_output=True, text=True); os.remove(t)
                if r.returncode: bad += 1; print(f'[RED] {key:016x} spirv-val: ' + r.stderr.strip().splitlines()[0]) if bad < 5 else None
        pad = bytes(-z % 8); o.write(refl); o.write(code); o.write(pad); ents.append(struct.pack(ENT, key, at, at + len(refl), z, sz, st, nb, c1, pool, attrs, outs)); at += len(refl) + z + len(pad)
    o.seek(0); o.write(struct.pack('<4I', m, n, al, 1)); o.writelines(ents); o.close(); print(f'{done} of {n} shaders changed, {bad} not valid, {at / 1e6:.1f} MB')
    if bad: sys.exit(1)
    os.replace(a.lib + '.part', a.lib)

p = argparse.ArgumentParser(); s = p.add_subparsers(dest='cmd', required=True)
t = s.add_parser('translate'); t.add_argument('split'); t.add_argument('work'); t.add_argument('--seen'); t.add_argument('-j', type=int, default=4); t.set_defaults(f=translate)
t = s.add_parser('pack'); t.add_argument('work'); t.add_argument('lib'); t.add_argument('-j', type=int, default=4); t.set_defaults(f=pack)
t = s.add_parser('upgrade'); t.add_argument('old'); t.add_argument('lib'); t.set_defaults(f=upgrade)
t = s.add_parser('stats'); t.add_argument('work'); t.set_defaults(f=stats)
if __name__ == '__main__': a = p.parse_args(); a.f(a)
