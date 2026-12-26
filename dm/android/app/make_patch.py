#!/usr/bin/env python3
"""What the rewriter (dm/tools/patch_nso.py, DM_TARGET=android) changes in the game's code modules, as a patch the app applies to the player's own copy on the device (setup.c), so no PC is needed:
make_patch.py <ExeFS folder> <rewritten folder> <out code.patch>. The modules themselves are not in it: it lists the changed ranges and the added area, bound to one build by SHA-256.
Layout (little-endian): "P3RPATCH", u32 version 1, u32 modules, u32 files, u64 raw size, then one zlib stream: per module char[16] name, u8[32] SHA-256 of the unpacked module, u8[32] of the result,
u32 module size, u32 result size, u32 ranges, {u32 offset, u32 length}*, the ranges' bytes; per file u32 name length, u32 size, name, bytes (the loader's tables)."""
import hashlib, os, struct, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../tools'))
import nso
exefs, rw, out = sys.argv[1:4]; raw = bytearray(); names = ['main', 'subsdk0', 'sdk']; files = []
for n in names:
    base = bytes(nso.load(open(f'{exefs}/{n}', 'rb').read(), n).image); new = open(f'{rw}/{n}.patched.bin', 'rb').read(); b = base[:len(new)] + bytes(max(0, len(new) - len(base))); runs = []; P = 4096
    for p in range(0, len(new), P):
        if b[p:p + P] == new[p:p + P]: continue
        for o in range(p, min(p + P, len(new)), 4):
            if b[o:o + 4] != new[o:o + 4]:
                if runs and o - runs[-1][1] <= 8: runs[-1][1] = o + 4
                else: runs.append([o, o + 4])
    if runs: runs[-1][1] = min(runs[-1][1], len(new))
    raw += struct.pack('<16s32s32s3I', n.encode(), hashlib.sha256(base).digest(), hashlib.sha256(new).digest(), len(base), len(new), len(runs)) + b''.join(struct.pack('<2I', a, e - a) for a, e in runs) + b''.join(new[a:e] for a, e in runs)
    print(f'{n}: {len(base):,} -> {len(new):,} bytes, {len(runs):,} ranges, {sum(e - a for a, e in runs):,} bytes'); files += [f'{n}.{t}.tsv' for t in ('fixups', 'gates', 'sites', 'cuts', 'obs', 'changed')]
for f in files: d = open(f'{rw}/{f}', 'rb').read(); raw += struct.pack('<2I', len(f), len(d)) + f.encode() + d
z = zlib.compress(bytes(raw), 9); open(out, 'wb').write(b'P3RPATCH' + struct.pack('<3IQ', 1, len(names), len(files), len(raw)) + z); print(f'{out}: {len(z):,} bytes')
