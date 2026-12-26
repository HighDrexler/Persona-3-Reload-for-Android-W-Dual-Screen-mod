#!/usr/bin/env python3
"""libp3rshaders.so (the shaders and the second screen's art): shaders.csproj compiled ahead of time for Android by Microsoft's ilc and linked with the NDK, for build_app.py. build.py [<out folder>]
AOT: a folder with two packages of nuget.org unpacked: ilc/ = runtime.win-x64.Microsoft.DotNet.ILCompiler, rt/ = Microsoft.NETCore.App.Runtime.NativeAOT.linux-bionic-arm64, of one version."""
import os, subprocess, sys
from pathlib import Path
HERE = Path(__file__).resolve().parent; OUT = Path(sys.argv[1] if len(sys.argv) > 1 else os.environ.get('OUT', HERE.parents[2] / 'out')); AOT = Path(os.environ['AOT']); W = OUT / 'shaders'; W.mkdir(parents=True, exist_ok=True)
NDK = Path(os.environ['NDK']) / 'toolchains/llvm/prebuilt/windows-x86_64/bin'
RT = AOT / 'rt/runtimes/linux-bionic-arm64'; N = RT / 'native'
def run(*a):
    r = subprocess.run([str(x) for x in a], capture_output=True, encoding='utf-8', errors='replace')
    if r.returncode: sys.exit(f'{Path(str(a[0])).name}:\n{(r.stdout + r.stderr)[-6000:]}')
    return r.stdout + r.stderr
run('dotnet', 'build', HERE / 'shaders.csproj', '-c', 'Release', '--artifacts-path', W / 'net', '-v', 'q', '-nologo')
(W / 'ilc.rsp').write_text('\n'.join([str(W / 'net/bin/shaders/release/p3rshaders.dll'), f'-o:{W / "p3rshaders.o"}', f'-r:{RT / "lib/net10.0"}/*.dll', f'-r:{N}/*.dll', '--targetos:linux', '--targetarch:arm64', '-O', '--Ot', '--nativelib', '--generateunmanagedentrypoints:p3rshaders', '--generateunmanagedentrypoints:System.Private.CoreLib,HIDDEN',
    f'--exportsfile:{W / "exports.txt"}', '--export-unmanaged-entrypoints', '--instruction-set:armv8.2-a', '--dehydrate', '--methodbodyfolding:generic', '--parallelism:8', '--singlewarn',
    *(f'--initassembly:System.Private.{x}' for x in ('CoreLib', 'StackTraceMetadata', 'TypeLoader', 'Reflection.Execution')), '--directpinvoke:p3rimage', '--directpinvoke:libSystem.Native', '--directpinvoke:libSystem.IO.Compression.Native',
    *(f'--feature:{x}' for x in ('System.Globalization.Invariant=true', 'System.Diagnostics.Tracing.EventSource.IsSupported=false', 'System.Resources.UseSystemResourceKeys=true', 'System.Runtime.Serialization.EnableUnsafeBinaryFormatterSerialization=false')),
    # an app may not reserve 256 GB of addresses; one heap, collected by the thread that fills it
    '--runtimeknob:System.GC.Concurrent=false', '--runtimeknob:System.GC.Server=false', '--runtimeknob:System.GC.RegionRange=17179869184']) + '\n')
print(run(AOT / 'ilc/tools/ilc.exe', f'@{W / "ilc.rsp"}').strip()[-1500:])
libs = [N / f for f in ('libbootstrapperdll.o', 'libRuntime.WorkstationGC.a', 'libeventpipe-disabled.a', 'libstandalonegc-disabled.a', 'libaotminipal.a', 'libstdc++compat.a', 'libSystem.Native.a', 'libSystem.IO.Compression.Native.a', 'libbrotlienc.a', 'libbrotlidec.a', 'libbrotlicommon.a')]
run(NDK / 'clang.exe', '--target=aarch64-linux-android30', '-O2', '-w', '-fPIC', '-fno-exceptions', '-fno-rtti', '-ffunction-sections', '-c', HERE / 'image.cc', '-o', W / 'image.o')
run(NDK / 'clang.exe', '--target=aarch64-linux-android30', '-shared', '-o', W / 'libp3rshaders.so', W / 'p3rshaders.o', W / 'image.o', *libs, '-lz', '-llog', '-ldl', '-lm', '-nostdlib++', f'-Wl,--version-script={W / "exports.txt"}', '-Wl,--build-id=sha1', '-Wl,--as-needed', '-Wl,--gc-sections',
    '-Wl,--eh-frame-hdr', '-Wl,-z,relro', '-Wl,-z,now', '-Wl,-z,nostart-stop-gc', '-Wl,--discard-all', '-Wl,-z,max-page-size=16384', '-Wl,-soname,libp3rshaders.so', '-Wl,--no-undefined')
run(NDK / 'llvm-strip.exe', '--strip-unneeded', W / 'libp3rshaders.so'); print(f'{W / "libp3rshaders.so"}: {(W / "libp3rshaders.so").stat().st_size / 1e6:.1f} MB')
