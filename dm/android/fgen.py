#!/usr/bin/env python3
"""fgen_spv.h of fgen.comp, its eight steps: fgen.py (GLSLC names glslc). The header is kept beside it, so a build needs no shader compiler. --lean0 <file>: the steps as the Metal version has them, for fgtest.py."""
import os, struct, subprocess, sys
H = os.path.dirname(os.path.abspath(__file__)); out = os.path.join(H, 'fgen_spv.h')
def words(step, lean):
    r = subprocess.run([os.environ.get('GLSLC', 'glslc'), '--target-env=vulkan1.1', '-O', f'-DSTEP={step}', f'-DLEAN={lean}', os.path.join(H, 'fgen.comp'), '-o', '-'], capture_output=True)
    if r.returncode: sys.exit(r.stderr.decode())
    return struct.unpack(f'<{len(r.stdout) // 4}I', r.stdout)
def text(lean):
    t = f'// Made by fgen.py from fgen.comp, LEAN={lean}\n'
    for s in range(8): w = words(s, lean); t += f'static const uint32_t FGEN{s}[] = {{\n' + ''.join('    ' + ', '.join('0x%08x' % x for x in w[i:i + 16]) + ',\n' for i in range(0, len(w), 16)) + '};\n'
    return t + 'static const struct { const uint32_t *w; size_t n; } FGEN[8] = {' + ', '.join(f'{{FGEN{s}, sizeof FGEN{s}}}' for s in range(8)) + '};\n'
if __name__ == '__main__':
    if '--lean0' in sys.argv: open(sys.argv[sys.argv.index('--lean0') + 1], 'w', newline='\n').write(text(0)); sys.exit()
    t = text(1)
    if '--check' in sys.argv: sys.exit(0 if open(out).read() == t else 'fgen_spv.h is not what fgen.comp gives: run fgen.py')
    open(out, 'w', newline='\n').write(t); print(len(t), 'bytes')
