#!/usr/bin/env python3
"""Where each of the game's shaders lies in its containers, for the setup on the device (shaders/): shader_index.py <RomFS folder or image> <ExeFS/main> <main.patched.bin> <shader_map.tsv> <out shaders.idx>
From shader_split.py's map, so the device neither reads the containers' tables nor searches 21 GB. Places and sizes only, nothing of the game; tied to the version the map was made from. Layout, all little-endian: 'P3RSHIDX',
u32 files, chunks, shaders, bytes unpacked, the places in main of the halves of the paks' key; per file u16 name length, name; then zlib of the rest: per chunk u8 file, u32 block size, u32 the chunk's first byte in its first block, u32 blocks,
per block u32 number, u64 place, u32 stored, u32 raw, u8 method (1 Oodle, 4 zlib, else stored; 2 encrypted as well); per shader u64 key, u32 chunk, u32 place in the chunk, u32 stored, u32 raw, u8 stage (vs ps gs cs), u8 codec (0 stored, 1 LZ4, 2 Oodle)"""
import collections, os, struct, sys, zlib
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path[:0] = [os.path.join(HERE, '../gfx/tools'), os.path.join(HERE, '../tools')]
import uepak
from shader_split import oodle, oodle_stop
METHOD = {'': 0, 'Oodle': 1, 'Zlib': 4}; STAGES = {'vertex': 0, 'pixel': 1, 'geometry': 2, 'compute': 3}

class Blocks:
    """A chunk of a container, or a file in a pak, as its blocks"""
    def __init__(self, f, size, first, blocks, key=None): self.key, self.f, self.size, self.first, self.blocks, self.have, self.used = key, f, size, first, blocks, {}, set()
    def block(self, k, files):
        if k not in self.have:
            at, n, raw, m = self.blocks[k]; h = files[self.f]; h.seek(at); d = h.read(n + 15 & ~15 if m & 2 else n); d = uepak.aes_decrypt(self.key, d)[:n] if m & 2 else d; self.have[k] = oodle(d, raw) if m & 1 else zlib.decompress(d) if m & 4 else d[:raw]
        return self.have[k]
    def read(self, at, n, files):
        a = at + self.first; out = b''
        while len(out) < n: k = (a + len(out)) // self.size; self.used.add(k); out += self.block(k, files)[(a + len(out)) % self.size:][:n - len(out)]
        return out

def toc_chunk(t, i, f, key):   # chunk i of an IoStore container whose .ucas is file f
    assert t.parts == 1, t.path; enc = 2 if t.encrypted else 0; off, ln = t.ranges[i]; a = off // t.block_size; b = t.blocks[a:(off + ln - 1) // t.block_size + 1]
    return Blocks(f, t.block_size, off % t.block_size, [(*x[:3], METHOD[t.methods[x[3] - 1] if x[3] else ''] | enc) for x in b], key)
def pak_file(pk, n, f, key):
    e = pk.entry(n); m = METHOD[e['method']] | (2 if e['encrypted'] else 0)
    if not e['method']: return Blocks(f, 65536, 0, [(e['off'] + pk.stored_header + o, min(65536, e['raw'] - o), min(65536, e['raw'] - o), m) for o in range(0, e['raw'], 65536)], key)
    z = e['raw'] if len(e['blocks']) == 1 else e['block_size']; return Blocks(f, z, 0, [(e['off'] + s, n, min(z, e['raw'] - i * z), m) for i, (s, n) in enumerate(e['blocks'])], key)
def halves(key, nso, patched):   # the key is kept out of the index: only where its two halves lie in the player's own main
    img = uepak.nso_image(nso)[0]; half = img.find(key[:16]), img.find(key[16:]); mod = open(patched, 'rb').read(); assert all(x > 0 and mod[x:x + 16] == key[16 * i:16 * i + 16] for i, x in enumerate(half)); return half
def write(out, names, chunks, count, tail, half):
    body = bytearray()
    for b in chunks:
        body += struct.pack('<B3I', b.f, b.size, b.first, len(b.used))
        for k in sorted(b.used): at, n, raw, m = b.blocks[k]; body += struct.pack('<IQIIB', k, at, n, raw, m)
    body += tail
    with open(out, 'wb') as o: o.write(b'P3RSHIDX' + struct.pack('<6I', len(names), len(chunks), count, len(body), *half) + b''.join(struct.pack('<H', len(n.encode())) + n.encode() for n in names) + zlib.compress(bytes(body), 9))
    return f'{sum(b.blocks[k][1] for b in chunks for k in b.used) / 1e6:.0f} MB to read; {os.path.getsize(out) / 1e3:.0f} KB'

def main(root, nso, patched, tsv, out):
    want = collections.defaultdict(lambda: collections.defaultdict(list))
    for ln in open(tsv, encoding='utf-8'):
        f = ln.rstrip('\n').split('\t')
        if len(f) < 5 or f[2] not in STAGES: continue
        c, rest = f[4].split('#', 1); path, at = rest.rsplit('#UE', 1); want[c][path].append((int(at, 16), f[3], STAGES[f[2]]))
    names, files, chunks, shaders = [], [], [], []
    def file(p):
        if p not in names: names.append(p); files.append(open_(p))
        return names.index(p)
    from shader_split import open as vopen
    keys, half = uepak.Keys([nso]), (0, 0)
    open_ = lambda p: vopen(root + p, 'rb')
    for c, paths in sorted(want.items()):
        k = keys(root + c.replace('.utoc', '.pak'))
        half = halves(k, nso, patched)
        if c.endswith('.utoc'): t = uepak.Toc(root + c, k); f = file(c[:-5] + '.ucas'); by = {n: i for i, n in t.names().items()}; by.update({x.hex(): i for i, x in enumerate(t.ids)}); blocks = lambda path: toc_chunk(t, by[path], f, k)
        else: pk = uepak.Pak(root + c, k); f = file(c); blocks = lambda path: pak_file(pk, next(n for n in pk.files if (pk.mount + n).replace('../', '') == path), f, k)
        for path, rows in sorted(paths.items()):
            b = blocks(path)
            for at, key, st in sorted(rows):
                n = struct.unpack('<I', b.read(at - 4, 4, files))[0]; head = b.read(at, 8, files); raw = struct.unpack('<I', b.read(at + n, 4, files))[0]
                codec = 0 if head[:4] == b'LSLG' else 2 if uepak.OODLE_BLOCK.match(head) else 1
                if not codec: raw = n
                b.read(at, n, files); assert n <= raw < 1 << 26, (path, at, n, raw); shaders.append((int(key, 16), len(chunks), at, n, raw, st, codec))
            b.have = {}; chunks.append(b)
    size = write(out, names, chunks, len(shaders), b''.join(struct.pack('<Q4I2B', *s) for s in shaders), half)
    oodle_stop(); c = collections.Counter(s[6] for s in shaders)
    print(f'{len(shaders)} shaders in {len(chunks)} chunks of {names}; stored {c[0]}, LZ4 {c[1]}, Oodle {c[2]}; {size}')

if __name__ == '__main__': main(*sys.argv[1:6])
