#!/usr/bin/env bash
# Build vendored GL4ES and locally supplied OpenAL Soft and optional FreeType.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
# Accept the previous invocation, but always use the GL4ES source module.
if [[ -f "${1:-}/src/glx/hardext.c" ]]; then
    echo "Using modules/gl4es instead of the legacy GL4ES argument." >&2
    shift
fi
if (( $# < 2 || $# > 3 )); then
    echo "Usage: $0 /path/to/openal-soft output-dir [/path/to/freetype]" >&2
    exit 2
fi
al=$(realpath "$1")
out=$(realpath -m "$2")
ft=${3:-}
if [[ -n $ft ]]; then ft=$(realpath "$ft"); fi
[[ -f "$al/CMakeLists.txt" ]] || { echo "Invalid OpenAL source: $al" >&2; exit 1; }
[[ -z $ft || -f "$ft/CMakeLists.txt" ]] || { echo "Invalid FreeType source: $ft" >&2; exit 1; }
ndk=${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}
jobs=${RUSTMC_BUILD_JOBS:-2}
mkdir -p "$out"
work=$(mktemp -d "$out/build-compat.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
"$root/tools/build-gl4es-ndk.sh" "$out"
for abi in x86_64 arm64-v8a; do
    dest="$out/$abi"
    mkdir -p "$dest"
    cfg=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake"
        "-DANDROID_ABI=$abi" -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static)
    b="$work/openal-$abi"
    cmake -S "$al" -B "$b" "${cfg[@]}" '-DCMAKE_CXX_FLAGS=-include cstdlib' \
        -DALSOFT_EXAMPLES=OFF -DALSOFT_UTILS=OFF -DALSOFT_TESTS=OFF \
        -DALSOFT_BACKEND_OBOE=OFF -DALSOFT_REQUIRE_OPENSL=ON -DALSOFT_INSTALL=OFF
    cmake --build "$b" --parallel "$jobs"
    install -m 644 "$(find "$b" -type f -name 'libopenal.so*' -print -quit)" "$dest/libopenal.so"
    "$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded "$dest/libopenal.so"
    if [[ -n $ft ]]; then
        b="$work/freetype-$abi"
        cmake -S "$ft" -B "$b" "${cfg[@]}" -DBUILD_SHARED_LIBS=ON \
            -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_BZIP2=ON
        cmake --build "$b" --parallel "$jobs"
        install -m 644 "$(find "$b" -type f -name 'libfreetype.so*' -print -quit)" "$dest/libfreetype.so"
        "$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded "$dest/libfreetype.so"
    fi
done
