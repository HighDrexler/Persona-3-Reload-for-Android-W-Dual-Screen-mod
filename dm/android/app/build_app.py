#!/usr/bin/env python3
"""The app: libp3r.so from build.py, libp3rsetup.so (setup.c), make_patch.py's code.patch from OUT and the screens in src/, packed and signed with the SDK's own tools (no Gradle, nothing downloaded): build_app.py [out.apk]
Holds no game files; code.patch lists what the rewriter changes in the game's code. SDK, JAVA_HOME: the Android SDK (platform 36, build-tools 36.0.0) and a JDK 17; OUT: build.py's folder, where the signing key of this PC's builds is made as well."""
import os, re, shutil, subprocess, sys, zipfile
from pathlib import Path
HERE = Path(__file__).resolve().parent
OUT = Path(os.environ.get('OUT', HERE.parents[2] / 'out')); SDK = Path(os.environ['SDK']); JDK = Path(os.environ['JAVA_HOME']); NDK = Path(os.environ['NDK'])
BT = SDK / 'build-tools/36.0.0'; JAR = SDK / 'platforms/android-36/android.jar'; W = OUT / 'app'; env = dict(os.environ, JAVA_HOME=str(JDK))
def run(*a):
    r = subprocess.run([str(x) for x in a], env=env, capture_output=True, encoding='utf-8', errors='replace')
    if r.returncode: sys.exit(f'{Path(str(a[0])).name}:\n{r.stdout}{r.stderr}')
java = lambda cls, jar, *a: run(JDK / 'bin/java.exe', '-cp', jar, cls, *a)
v = re.search(r'versionCode="(\d+)" android:versionName="(\d+)\.(\d+)\.(\d+)"', (HERE / 'AndroidManifest.xml').read_text(encoding='utf-8')); n = [int(x) for x in v.groups()] if v else sys.exit('AndroidManifest.xml: versionName is a.b.c')   # Update.java compares it with the releases' tags
n[0] == n[1] * 10000 + n[2] * 100 + n[3] or sys.exit(f'AndroidManifest.xml: version {n[1]}.{n[2]}.{n[3]} has the code {n[1] * 10000 + n[2] * 100 + n[3]}, not {n[0]}')
shutil.rmtree(W, ignore_errors=True); (W / 'classes').mkdir(parents=True)
run(BT / 'aapt2.exe', 'compile', '--dir', HERE / 'res', '-o', W / 'res.zip'); run(BT / 'aapt2.exe', 'link', '-o', W / 'a.apk', '-I', JAR, '--manifest', HERE / 'AndroidManifest.xml', W / 'res.zip')
run(JDK / 'bin/javac.exe', '-encoding', 'UTF-8', '-source', '11', '-target', '11', '-Xlint:-options', '-cp', JAR, '-d', W / 'classes', *HERE.rglob('src/**/*.java'))
java('com.android.tools.r8.D8', BT / 'lib/d8.jar', '--release', '--min-api', '30', '--lib', JAR, '--output', W, *(W / 'classes').rglob('*.class'))
BIN = NDK / 'toolchains/llvm/prebuilt/windows-x86_64/bin'; patch = OUT / 'code.patch'; more = [(OUT / 'shaders.idx', 'assets/shaders.idx'), (OUT / 'art.idx', 'assets/art.idx'), (OUT / 'pipelines.vkp', 'assets/pipelines.vkp'), (OUT / 'pads.bin', 'assets/pads.bin'), (OUT / 'shaders/libp3rshaders.so', 'lib/arm64-v8a/libp3rshaders.so')] + [(OUT / 'gpu' / n, 'assets/gpu/' + n) for n in ('libp3r_gpu.so', 'libhook_impl.so', 'libmain_hook.so', 'LICENSE_libadrenotools.txt')]   # gpu/build_gpu.sh: custom GPU drivers (Drivers.java)   # shader_index.py, companion/art_index.py, vk_pipes.py, pads/make_pads.py, shaders/build.py
for f in [patch, *(f for f, _ in more)]: f.is_file() or sys.exit(f'{f} is missing: make_patch.py, shader_index.py, companion/art_index.py, vk_pipes.py, pads/make_pads.py and shaders/build.py make these')
run(BIN / 'clang.exe', '--target=aarch64-linux-android30', '-O2', '-std=gnu2x', '-Wall', '-Wno-unused-function', '-fPIC', '-shared', '-s', '-Wl,-z,max-page-size=16384', f'-ffile-prefix-map={HERE.parent.parent}{os.sep}=', '-DNDEBUG', '-D_GNU_SOURCE', '-Wno-unused-parameter', '-I', HERE.parent.parent / 'third_party/vulkan-headers/include', HERE / 'setup.c', '-lz', '-o', W / 'libp3rsetup.so')
run(BIN / 'llvm-strip.exe', '--strip-unneeded', '-o', W / 'libp3r.so', OUT / 'libp3r.so')
with zipfile.ZipFile(W / 'a.apk', 'a') as z: z.write(W / 'classes.dex', 'classes.dex', zipfile.ZIP_DEFLATED); z.write(patch, 'assets/code.patch', zipfile.ZIP_STORED); [z.write(f, n, zipfile.ZIP_DEFLATED if n == 'assets/pads.bin' else zipfile.ZIP_STORED) for f, n in more]; [z.write(W / l, 'lib/arm64-v8a/' + l, zipfile.ZIP_STORED) for l in ('libp3r.so', 'libp3rsetup.so')]
key = OUT / 'dev.keystore'; apk = Path(sys.argv[1]) if len(sys.argv) > 1 else OUT / 'p3r.apk'
if not key.exists(): run(JDK / 'bin/keytool.exe', '-genkeypair', '-keystore', key, '-storepass', 'android', '-keypass', 'android', '-alias', 'dev', '-keyalg', 'RSA', '-keysize', '2048', '-validity', '10000', '-dname', 'CN=dev build')
run(BT / 'zipalign.exe', '-f', '-P', '16', '4', W / 'a.apk', W / 'b.apk'); java('com.android.apksigner.ApkSignerTool', BT / 'lib/apksigner.jar', 'sign', '--ks', key, '--ks-pass', 'pass:android', '--key-pass', 'pass:android', '--out', apk, W / 'b.apk')
java('com.android.apksigner.ApkSignerTool', BT / 'lib/apksigner.jar', 'verify', apk); print(f'{apk}: {apk.stat().st_size / 1e6:.1f} MB')
