#!/usr/bin/env python3
"""A game's recorded pipelines (dm/games/<title>/pso_manifest.tsv.gz: rows of nvn_pso_skey.h's pso_skey in hex, Metal's formats) as the list nvn_vk_draw.inc makes pipelines from before they are drawn with:
vk_pipes.py <manifest> <library.vks> <out.vkp>; add: see below. Leaves out rows whose shaders the library lacks, and those with a geometry shader: Metal runs the vertex shader before it on its own, so the row does not name it. A record is pipe_key with the shaders' keys in place of pointers."""
import gzip, os, struct, sys
if sys.argv[1] == 'add':   # add <list.vkp> <out.vkp> <pipes.bin.seen>..: a list with what devices had to make in play (VKP2 rows, 280 bytes) behind it, each once
    b = open(sys.argv[2], 'rb').read(); m, n, c, _ = struct.unpack_from('<4I', b); assert m == 0x31504b56; old = b[16:16 + 8 * c]; b = b[16 + 8 * c:16 + 8 * c + 264 * n]; rows = {}; cs = dict.fromkeys(old[i:i + 8] for i in range(0, len(old), 8))
    for f in sys.argv[4:]:
        q = open(f, 'rb').read(); assert struct.unpack_from('<I', q)[0] == 0x32504b56, f
        for i in range((len(q) - 16) // 280): rows[q[16 + 280 * i:296 + 280 * i]] = 1
        if os.path.exists(f + '.cs'): q = open(f + '.cs', 'rb').read(); cs.update(dict.fromkeys(q[i:i + 8] for i in range(0, len(q) // 8 * 8, 8)))   # its compute shaders
    open(sys.argv[3], 'wb').write(struct.pack('<4I', m, n, len(cs), 0) + b''.join(cs) + b + struct.pack('<4I', 0x32504b56, 0, 0, 0) + b''.join(rows)); print(f'{n} pipelines, {len(cs)} compute ({len(cs) - c} seen in play), {len(rows)} seen in play'); sys.exit()
MTL = {0: 0, 10: 9, 23: 74, 25: 76, 55: 100, 65: 83, 70: 37, 71: 43, 80: 44, 81: 50, 90: 64, 92: 122, 110: 91, 115: 97, 125: 109, 250: 124, 252: 126, 253: 127, 260: 130}   # MTLPixelFormat -> VkFormat
lib = open(sys.argv[2], 'rb').read(); have = {struct.unpack_from('<Q', lib, 16 + 48 * i)[0]: lib[16 + 48 * i + 24] for i in range(struct.unpack_from('<I', lib, 4)[0])}
out, lost, geo, cs = [], 0, 0, []
for l in gzip.open(sys.argv[1], 'rt'):
    if l.startswith('C\t'): cs.append(int(l[2:].split('_')[0], 16)); continue
    if not l.startswith('R\t'): continue
    b = bytes.fromhex(l[2:].strip()); b += bytes(512 - len(b)); u = lambda o: struct.unpack_from('<I', b, o)[0]; key = lambda o: int(b[o:o + 16] or b'0', 16) if b[o] else 0
    vs, fs = key(0), key(24); cf = [u(104 + 4 * i) for i in range(8)]
    if have.get(vs) == 2: geo += 1; continue
    if vs not in have or fs and fs not in have or any(f not in MTL for f in cf + [u(136), u(140)]): lost += 1; continue
    nrt = max([i + 1 for i in range(8) if cf[i]], default=0); div = sum(1 << i for i in range(16) if u(288 + 8 * i + 4))
    out.append(struct.pack('<QQ', vs, fs) + b[160:224] + b[224:288] + b[440:504] + struct.pack('<8i2i2I8B', *(MTL[f] for f in cf), MTL[u(136)], MTL[u(140)], u(152), div, nrt, u(144), 2, 0, 0, u(148), 0, u(156)))
open(sys.argv[3], 'wb').write(struct.pack('<4I', 0x31504b56, len(out), len(cs), 0) + struct.pack(f'<{len(cs)}Q', *cs) + b''.join(out)); print(f'{len(out)} pipelines, {len(cs)} compute, {lost} left out, {geo} with a geometry shader')
