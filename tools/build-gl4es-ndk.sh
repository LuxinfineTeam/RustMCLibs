#!/usr/bin/env bash
# Build the vendored GL4ES for Android. Usage: tools/build-gl4es-ndk.sh [output-dir]
# Optional: GL4ES_EXTRA_PATCH=/path/to/patch applies a local compatibility patch to the build copy.
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
ndk=$(realpath "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}")
out=$(realpath -m "${1:-$root/build/gl4es-android}")
jobs=${RUSTMC_BUILD_JOBS:-2}
shopt -s nullglob
strip_tools=("$ndk"/toolchains/llvm/prebuilt/*/bin/llvm-strip)
if (( ${#strip_tools[@]} != 1 )); then
    echo "Expected exactly one llvm-strip in the Android NDK" >&2
    exit 1
fi

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cp -a "$root/modules/gl4es" "$work/gl4es"
if [[ -n ${GL4ES_EXTRA_PATCH:-} ]]; then
    patch -d "$work/gl4es" -p1 < "$GL4ES_EXTRA_PATCH"
fi

# Enable the procedure lookup code on Android without linking X11.
sed -i 's/if(${CMAKE_SYSTEM_NAME} MATCHES "Linux" AND NOT NO_LOADER)/if((${CMAKE_SYSTEM_NAME} MATCHES "Linux" OR ANDROID) AND NOT NO_LOADER)/' "$work/gl4es/src/CMakeLists.txt"
for abi in arm64-v8a x86_64; do
    b="$work/$abi"
    cmake -S "$work/gl4es" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake" \
        "-DANDROID_ABI=$abi" -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DNOX11=ON \
        '-DCMAKE_C_FLAGS=-include android/log.h' \
        '-DCMAKE_C_STANDARD_LIBRARIES=-llog -lm -ldl -Wl,--no-as-needed -lEGL -Wl,--as-needed'
    cmake --build "$b" --parallel "$jobs"
    dest="$out/$abi/libgl4es_114.so"
    install -Dm644 "$work/gl4es/lib/libGL.so.1" "$dest"
    "${strip_tools[0]}" --strip-unneeded "$dest"
    printf 'Built %s\n' "$dest"
done
