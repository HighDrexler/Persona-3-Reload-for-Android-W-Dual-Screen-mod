#!/usr/bin/env python3
"""The headers of the renderer's own small shaders, upscale_spv.h and turn_spv.h: upscale.py (GLSLC names glslc). They are kept beside their sources, so a build needs no shader compiler."""
import os, struct, subprocess, sys
H = os.path.dirname(os.path.abspath(__file__)); OUT = {'upscale_spv.h': {'upscale.frag': 'UPSCALE_SPV'}, 'turn_spv.h': {'turn.vert': 'TURN_VS', 'turn.frag': 'TURN_FS'}}
def words(src):
    r = subprocess.run([os.environ.get('GLSLC', 'glslc'), '--target-env=vulkan1.1', '-O', os.path.join(H, src), '-o', '-'], capture_output=True)
    if r.returncode: sys.exit(r.stderr.decode())
    return struct.unpack(f'<{len(r.stdout) // 4}I', r.stdout)
def text(src, name):
    w = words(src); return f'// Made by upscale.py from {src}\nstatic const uint32_t {name}[] = {{\n' + ''.join('    ' + ', '.join('0x%08x' % x for x in w[i:i + 16]) + ',\n' for i in range(0, len(w), 16)) + '};\n'
if __name__ == '__main__':
    for out, src in OUT.items():
        t = ''.join(text(s, n) for s, n in src.items()); p = os.path.join(H, out)
        if '--check' in sys.argv:
            if not os.path.isfile(p) or open(p).read() != t: sys.exit(f'{out} is not what its sources give: run upscale.py')
        else: open(p, 'w', newline='\n').write(t); print(out, len(t), 'bytes')
