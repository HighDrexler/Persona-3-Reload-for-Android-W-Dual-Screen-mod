#!/usr/bin/env python3
# Builds the Android host: compiles the portable sources of dm/host and dm/gfx with the compatibility layer (compat/), then links. Incremental: an object is rebuilt when its source, a header it read or the flags changed.
# The sources carry Apple's assembler syntax and Mach-O section names, in .S files, in __asm__ strings and in DM_REGISTER; each file is preprocessed first, the text translated (elf()), then compiled.
# To build everything (Windows; NDK r29, Android SDK 36, JDK 17, .NET 10, Python 3.12 with capstone 5, numpy, Pillow and lz4), from your own copy of the game, v262144. NDK, SDK, JAVA_HOME and AOT name the tools' folders, OUT the result's (default out/), DM_GAME=040091C0232EE000 the game:
#   dm/games/game.py header 040091C0232EE000 dm/android/gen/game_profile.h; dm/tools/gen_arm32_bridges.py dm/android/gen/arm32_bridges_gen.h; dm/android/build.py
#   DM_TARGET=android dm/tools/patch_nso.py <ExeFS/module> <rewritten> <module>, for main, subsdk0 and sdk; dm/android/app/make_patch.py <ExeFS> <rewritten> out/code.patch
#   shader_index.py, companion/art_index.py, vk_pipes.py, pads/make_pads.py, shaders/build.py and gpu/build_gpu.sh (each says how at its top); then dm/android/app/build_app.py
# Usage: build.py [-j N] [--only NAME...] [--errors N] [--no-link]      NDK=<android-ndk folder>
import argparse, concurrent.futures as cf, hashlib, os, re, subprocess, sys
from pathlib import Path
HERE = Path(__file__).resolve().parent; DM = HERE.parent; OUT = Path(os.environ.get('OUT', DM.parent / 'out')); GAME = '040091C0232EE000'
NDK = Path(os.environ['NDK']) / 'toolchains/llvm/prebuilt/windows-x86_64/bin'
CC = [str(NDK / 'clang.exe'), '--target=aarch64-linux-android30']
INC = [f'-I{HERE / "compat"}', f'-I{DM / "host"}', f'-I{DM / "gfx/nvn/include"}', f'-I{HERE / "gen"}', f'-I{DM / "third_party/vulkan-headers/include"}', f'-I{DM / "third_party/libvpx"}', f'-I{DM / "third_party/dav1d/include"}', f'-I{DM / "third_party/opus/include"}', f'-I{DM / "third_party/stb_vorbis"}']
FLAGS = [f'-ffile-prefix-map={DM.parent}{os.sep}=', '-O2', '-g', '-fPIC', '-fblocks', '-march=armv8.2-a+lse', '-ffixed-x18', '-fno-omit-frame-pointer', '-Wall', '-Wno-unused-function', '-Wno-unknown-pragmas', '-Wno-deprecated-declarations', '-Werror=implicit-function-declaration', '-include', str(HERE / 'compat/apple_compat.h')]
# Left out of the host for now, with what stands in for each in stubs_android.c: Apple frameworks with no counterpart yet
SKIP = set((HERE / 'skip.txt').read_text().split()) if (HERE / 'skip.txt').exists() else set()

def sources():
    s = [p for p in sorted((DM / 'host').glob('*.c')) + sorted((DM / 'gfx').glob('*.c')) + sorted((DM / 'gfx/nvn').glob('*.c')) + sorted((DM / 'gfx/tex').glob('*.c'))]
    s += [DM / 'host/entry.S', DM / 'host/arm32_entry.S', DM / 'gfx/nvn/nvn_entry.S', DM / 'gfx/nvn/nvn_thunks.S'] + sorted(HERE.glob('*.c')) + sorted((HERE / 'compat').glob('*.c'))
    return [p for p in s if p.name not in SKIP]

SYM = r'_([A-Za-z_][A-Za-z0-9_]*)'
def elf_asm(t):
    t = re.sub(SYM + r'@PAGEOFF\b', r':lo12:\1', t); t = re.sub(SYM + r'@PAGE\b', r'\1', t)
    t = re.sub(SYM + r'@GOTPAGEOFF\b', r':got_lo12:\1', t); t = re.sub(SYM + r'@GOTPAGE\b', r':got:\1', t)
    t = re.sub(r'\.private_extern\s+' + SYM, r'.hidden \1', t)
    t = re.sub(r'\.zerofill\s+__DATA,\s*__bss,\s*' + SYM + r',\s*(\d+),\s*(\d+)', r'.pushsection .bss; .p2align \3; \1: .skip \2; .popsection', t)
    t = re.sub(r'(\.globl|\.weak|\.hidden|\bbl|\bb|\bb\.\w+|\.quad|\.xword)(\s+)' + SYM + r'\b', r'\1\2\3', t)
    t = re.sub(r'(^|\\n|"|;|\n)(\s*)' + SYM + r':', r'\1\2\3:', t)
    t = re.sub(r'\.cstring\b', '.section .rodata.dmstr,"a",@progbits', t); t = re.sub(r'(\bLn\d+\b)', r'.\1', t)
    return re.sub(r'\.subsections_via_symbols|\.alt_entry +\w+|\.linker_option +\\"[^"]*\\"', '', t)
def elf(text, asm):
    if asm: return elf_asm(text)
    def fix(m): return elf_asm(m.group(0))
    out, i = [], 0   # each __asm__( ... ) up to its closing parenthesis, strings skipped
    for m in re.finditer(r'\b(__asm__|asm|__asm)\b[^(;{}]*\(', text):
        if m.start() < i: continue
        j, d = m.end(), 1
        while d:
            c = text[j]
            if c == '"':
                j += 1
                while text[j] != '"': j += 2 if text[j] == '\\' else 1
            elif c == '(': d += 1
            elif c == ')': d -= 1
            j += 1
        a = re.sub(r'\n# \d+ "[^"]*"[ \d]*(?=\n)', '', text[m.start():j]); a = re.sub(r'(?<!\\)"\s*"', '', a)   # its string pieces joined, so that a name built by the preprocessor is whole
        out += [text[i:m.start()], elf_asm(a)]; i = j
    text = ''.join(out + [text[i:]])
    return re.sub(r'section\("__(?:DATA|TEXT)," *"?(\w+)"\)', r'section("\1")', re.sub(r'section\("__(?:DATA|TEXT),(\w+)"\)', r'section("\1")', text))

# Third-party decoders, built as they are, with their own flags
TP = DM / 'third_party'
LIBS = {'opus': ['-fvisibility=hidden', *'-DOPUS_BUILD -DUSE_ALLOCA -DHAVE_LRINTF -DHAVE_LRINT -DOPUS_ARM_MAY_HAVE_NEON_INTR -DOPUS_ARM_PRESUME_NEON_INTR -DOPUS_ARM_PRESUME_AARCH64_NEON_INTR'.split(), *(f'-I{TP / "opus" / d}' for d in ('', 'include', 'celt', 'silk', 'src'))],
        'libvpx': [f'-I{TP / "libvpx"}', f'-I{TP / "libvpx/config"}']}
def lib_objects(j):
    out = []
    def one(a):
        lib, c = a; o = OUT / 'obj' / lib / (c.relative_to(TP / lib).as_posix().replace('/', '_') + '.o')
        if o.exists() and o.stat().st_mtime >= c.stat().st_mtime: return o, ''
        r = subprocess.run(CC + [FLAGS[0], '-O2', '-fPIC', '-w', *LIBS[lib], '-c', str(c), '-o', str(o)], capture_output=True, encoding='utf-8', errors='replace'); return o, f'{c.name}: {r.stderr[:600]}' if r.returncode else ''
    work = [(l, c) for l in LIBS for c in sorted((TP / l).rglob('*.c'))]
    for l in LIBS: (OUT / 'obj' / l).mkdir(parents=True, exist_ok=True)
    with cf.ThreadPoolExecutor(j) as ex:
        for o, e in ex.map(one, work):
            if e: print('== third party', e)
            else: out.append(str(o))
    return out

# Stand-ins for what is not ported yet (gen/standins.c): each reports its first call and returns 0, which every caller takes as "nothing" or "not available". Weak, so a real function replaces its own.
QUIET = {'objc_autoreleasePoolPush', 'objc_autoreleasePoolPop'}
def standins(names):
    t = '// Generated by build.py: names the host uses that have no Android version yet\n#include <stdint.h>\nvoid dm_standin(const char *name);\n'
    for n in names: t += f'__attribute__((weak)) uint64_t {n}(void) {{ ' + ('' if n in QUIET else f'static char told; if (!told) {{ told = 1; dm_standin("{n}"); }} ') + '__asm__ volatile("movi v0.2d, #0"); return 0; }\n'
    p = OUT / 'standins.c'; o = OUT / 'obj/standins.o'; p.write_text(t); subprocess.run(CC + ['-O1', '-fPIC', '-c', str(p), '-o', str(o)], check=True); return str(o)

# rec.proftext: how often each piece of the recording code runs in one frame of the game (tools/pgo.sh makes it with the PC's benchmark; only what ran is in it). It decides what lies together and what is inlined, never
# what is computed. A function changed since then is compiled without. PGO=0: without any of it
PGO_SRC = {'nvn_vk.c', 'nvn_deswizzle.c', 'nvn_tex.c', 'nvn_dirty.c', 'perf.c'}
def pgo(src, mid):
    t = HERE / 'rec.proftext'
    if src.name not in PGO_SRC or os.environ.get('PGO') == '0' or not t.exists(): return []
    p = mid.with_suffix('.proftext'); d = mid.with_suffix('.profdata'); p.write_text(re.sub(rf'(?m)^{re.escape(src.name)}:', mid.name + ':', t.read_text(encoding='utf-8')), encoding='utf-8', newline='\n')   # a static function's name has its file's in front
    subprocess.run([str(NDK / 'llvm-profdata.exe'), 'merge', str(p), '-o', str(d)], check=True); return [f'-fprofile-instr-use={d}', '-Wno-profile-instr-unprofiled']

def compile_one(src):
    rel = src.relative_to(DM).as_posix().replace('/', '_'); o = OUT / 'obj' / (rel + '.o'); dep = o.with_suffix('.d'); key = o.with_suffix('.key'); asm = src.suffix == '.S'
    sig = hashlib.sha1(repr((CC, INC, FLAGS, Path(__file__).read_text(encoding='utf-8'), (HERE / 'rec.proftext').read_text(encoding='utf-8') if src.name in PGO_SRC and os.environ.get('PGO') != '0' and (HERE / 'rec.proftext').exists() else '')).encode()).hexdigest()
    if o.exists() and key.exists() and key.read_text() == sig and dep.exists():
        deps = [d for d in re.sub(r'\\\r?\n', ' ', dep.read_text()).split(': ', 1)[1].split() if d]
        try:
            if all(os.path.getmtime(d) <= o.stat().st_mtime for d in deps): return src, 0, '', False
        except OSError: pass
    r = subprocess.run(CC + FLAGS + (['-Dmain=dm_main'] if src.name == 'main.c' else []) + INC + ['-E', '-MD', '-MF', str(dep), '-MT', 'o', str(src)], capture_output=True, encoding='utf-8', errors='surrogateescape')
    if r.returncode: return src, 1, r.stderr, True
    mid = o.with_suffix('.s' if asm else '.i'); mid.write_text(elf(r.stdout, asm), encoding='utf-8', errors='surrogateescape', newline='\n')
    f = [x for x in FLAGS if x not in ('-include', str(HERE / 'compat/apple_compat.h'))]
    r2 = subprocess.run(CC + (['-c'] if asm else f + pgo(src, mid) + ['-ferror-limit=200', '-x', 'cpp-output', '-c']) + (['-march=armv8.2-a+lse'] if asm else []) + [str(mid), '-o', str(o)], capture_output=True, encoding='utf-8', errors='replace')
    if not r2.returncode: key.write_text(sig)
    elif o.exists(): o.unlink()
    return src, r2.returncode, r2.stderr, True

WARN = []
def main():
    ap = argparse.ArgumentParser(); ap.add_argument('-j', type=int, default=6); ap.add_argument('--only', nargs='*'); ap.add_argument('--errors', type=int, default=8); ap.add_argument('--no-link', action='store_true'); a = ap.parse_args()
    (OUT / 'obj').mkdir(parents=True, exist_ok=True); src = [s for s in sources() if not a.only or s.name in a.only]; bad = 0; built = 0
    with cf.ThreadPoolExecutor(a.j) as ex:
        for s, rc, err, did in ex.map(compile_one, src):
            built += did; WARN.extend(l for l in err.splitlines() if 'warning:' in l)
            if rc:
                bad += 1; e = [l for l in err.splitlines() if 'error:' in l]; print(f'== {s.name}: {len(e)} errors'); [print('   ' + l[-230:]) for l in e[:a.errors]]
    (OUT / 'warnings.txt').write_text('\n'.join(WARN), encoding='utf-8', errors='replace') if WARN else None
    print(f'{len(src) - bad} of {len(src)} compiled ({built} now), {bad} failed')
    for l in WARN:   # two differ on Android whatever the profile's age, both of the start (vk_start, blk_make)
        if (m := re.search(r'out of date.* (\d+) ha(?:s|ve) mismatched', l)) and int(m[1]) > 2: print('rec.proftext is older than the code, so the functions that changed are compiled without it (tools/pgo.sh makes it again): ' + l[l.index('warning:') + 9:][:200])
    if bad or a.no_link or a.only: sys.exit(bad > 0)
    objs = [str(OUT / 'obj' / (s.relative_to(DM).as_posix().replace('/', '_') + '.o')) for s in src]; rsp = OUT / 'link.rsp'; rsp.write_text('\n'.join(o.replace('\\', '/') for o in objs))
    libs = lib_objects(a.j); rsp.write_text('\n'.join(o.replace('\\', '/') for o in objs + libs))
    def link(extra): return subprocess.run(CC + ['-o', str(OUT / 'dmhost'), f'@{rsp}', *extra, '-pie', '-rdynamic', '-Wl,--no-undefined', '-Wl,--error-limit=0', '-Wl,-z,nostart-stop-gc', '-ldl', '-lm', '-lz', '-llog', '-landroid', '-laaudio', '-lmediandk'], capture_output=True, encoding='utf-8', errors='replace')
    r = link([]); und = sorted(set(re.findall(r'undefined (?:hidden )?symbol: (\S+)', r.stderr)))
    if und: print(f'{len(und)} names stand in: ' + ' '.join(n for n in und if not n.startswith('mtl_')) + f' and {sum(n.startswith("mtl_") for n in und)} mtl_*'); r = link([standins(und)])
    for l in r.stderr.splitlines():
        if 'error' in l: print(l[:250])
    if not r.returncode:   # the app's library: the same objects, dm_main in place of main
        so = subprocess.run(CC + ['-shared', '-o', str(OUT / 'libp3r.so'), f'@{rsp}', *([str(OUT / 'obj/standins.o')] if und else []), '-Wl,-soname,libp3r.so', '-Wl,-Bsymbolic', '-Wl,--no-undefined', '-Wl,-z,nostart-stop-gc', '-Wl,-z,max-page-size=16384', '-ldl', '-lm', '-lz', '-llog', '-landroid', '-laaudio', '-lmediandk'], capture_output=True, encoding='utf-8', errors='replace')
        [print(l[:250]) for l in so.stderr.splitlines() if 'error' in l]; print('libp3r.so ' + ('FAILED' if so.returncode else 'ok'))
    print('link ' + ('FAILED' if r.returncode else f'ok: {OUT / "dmhost"}')); sys.exit(r.returncode)
if __name__ == '__main__': main()
