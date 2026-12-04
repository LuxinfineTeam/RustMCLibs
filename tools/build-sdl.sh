#!/usr/bin/env bash
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
ndk=${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}
: "${ndk:?Set ANDROID_NDK_HOME to an installed Android NDK}"
out="$root/build/sdl-release"
for abi in x86_64 arm64-v8a; do
    build="$root/build/sdl-$abi"
    cmake -S "$root" -B "$build" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-26 \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$out" -DRUSTMC_BUILD_SDL3=ON
    cmake --build "$build" --parallel "${RUSTMC_BUILD_JOBS:-4}"
    cmake --install "$build"
done
