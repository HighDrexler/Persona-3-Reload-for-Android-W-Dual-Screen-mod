#!/bin/bash
# build_gpu.sh [out]: libp3r_gpu.so, libhook_impl.so, libmain_hook.so (stripped) into <out> (default out/gpu). NDK; cmake and ninja on the path
CMAKE=${CMAKE:-cmake}; NINJA=${NINJA:-$(command -v ninja)}; ROOT=$(cd "$(dirname "$0")/../../.." && pwd -W); OUT=${1:-${OUT:-$ROOT/out}/gpu}; B=$ROOT/out/gpu_build
SRC=$(cd "$(dirname "$0")" && pwd -W); LLVM=$NDK/toolchains/llvm/prebuilt/windows-x86_64/bin
nice -n 10 "$CMAKE" -G Ninja -S "$SRC" -B $B -DCMAKE_MAKE_PROGRAM=$NINJA -DCMAKE_TOOLCHAIN_FILE=$(cygpath -w $NDK)/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF >/dev/null || exit 1
nice -n 10 "$CMAKE" --build $B -j 2 >/dev/null || exit 1
mkdir -p $OUT; cp "$SRC/libadrenotools/LICENSE" $OUT/LICENSE_libadrenotools.txt; $LLVM/llvm-strip.exe --strip-unneeded $B/libp3r_gpu.so -o $OUT/libp3r_gpu.so && $LLVM/llvm-strip.exe --strip-unneeded $B/libadrenotools/src/hook/libhook_impl.so -o $OUT/libhook_impl.so && $LLVM/llvm-strip.exe --strip-unneeded $B/libadrenotools/src/hook/libmain_hook.so -o $OUT/libmain_hook.so && ls -la $OUT
