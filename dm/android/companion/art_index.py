#!/usr/bin/env python3
"""Where the files extract.py reads lie in the game's containers, for the same work on the device (shaders/Art.cs): art_index.py <RomFS image> <ExeFS/main> <main.patched.bin> <out companion.pack> <out art.idx>
Runs extract.py and notes what it reads. shader_index.py's layout with no shaders; after the chunks, for each: u32 length, u16 name length, name. Paths, places and sizes, nothing of the game's contents."""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path[:0] = [HERE, os.path.join(HERE, '..')]
import extract, shader_index as si

class Noted(extract.Game):
    def __init__(self, romfs, main): super().__init__(romfs, main); self.noted = {}
    def read(self, path): t, c, f = self.files[path.lower()]; self.noted.setdefault(f, (t, c)); return super().read(path)
    def pak(self, n, path): r = super().pak(n, path); self.noted.setdefault(f'pak{n}:{path}', (self.paks[n], path)); return r

def main(root, nso, patched, pack, out):
    g = Noted(root, nso); extract.build(g, pack); names, chunks, tail = [], [], b''
    def file(p):
        p = p[len(root):].replace('\\', '/'); names.append(p) if p not in names else None; return names.index(p)
    for name, (t, c) in sorted(g.noted.items()):
        if name.startswith('pak'): b = si.pak_file(t, c, file(t.path), g.key); n = t.entry(c)['raw']
        else: b = si.toc_chunk(t, c, file(t.path[:-5] + '.ucas'), g.key); n = t.ranges[c][1]
        b.used = set(range(len(b.blocks))); chunks.append(b); tail += struct.pack('<IH', n, len(name.encode())) + name.encode()
    print(len(chunks), 'files in', names, si.write(out, names, chunks, 0, tail, si.halves(g.key, nso, patched)))
if __name__ == '__main__': main(*sys.argv[1:6])
