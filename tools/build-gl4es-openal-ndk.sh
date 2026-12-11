#!/usr/bin/env bash
# Build GL4ES 1.1.4 and OpenAL Soft 1.24.3 from local upstream source trees.
set -euo pipefail
gl=$(realpath "${1:?Pass the GL4ES 1.1.4 source tree}")
al=$(realpath "${2:?Pass the OpenAL Soft 1.24.3 source tree}")
out=$(realpath -m "${3:?Pass the output directory}")
ft=${4:-}
if [[ -n $ft ]]; then ft=$(realpath "$ft"); fi
ndk=${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}
jobs=${RUSTMC_BUILD_JOBS:-2}
mkdir -p "$out"
work=$(mktemp -d "$out/build-compat.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
cp -a "$gl" "$work/gl4es"
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
patch -d "$work/gl4es" -p1 < "$script_dir/../modules/compat/patches/gl4es-android-derivatives.patch"
# Android has EGL and needs the GLX-style GL procedure lookup, but not X11.
sed -i 's/if(${CMAKE_SYSTEM_NAME} MATCHES "Linux" AND NOT NO_LOADER)/if((${CMAKE_SYSTEM_NAME} MATCHES "Linux" OR ANDROID) AND NOT NO_LOADER)/' "$work/gl4es/src/CMakeLists.txt"
for abi in x86_64 arm64-v8a; do
    dest="$out/$abi"
    mkdir -p "$dest"
    cfg=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake"
        "-DANDROID_ABI=$abi" -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static)
    b="$work/gl4es-$abi"
    cmake -S "$work/gl4es" -B "$b" "${cfg[@]}" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DNOX11=ON \
        '-DCMAKE_C_FLAGS=-include android/log.h' '-DCMAKE_C_STANDARD_LIBRARIES=-llog -lm -ldl -Wl,--no-as-needed -lEGL -Wl,--as-needed'
    cmake --build "$b" --parallel "$jobs"
    install -m 644 "$work/gl4es/lib/libGL.so.1" "$dest/libgl4es_114.so"

    b="$work/openal-$abi"
    cmake -S "$al" -B "$b" "${cfg[@]}" '-DCMAKE_CXX_FLAGS=-include cstdlib' \
        -DALSOFT_EXAMPLES=OFF -DALSOFT_UTILS=OFF -DALSOFT_TESTS=OFF \
        -DALSOFT_BACKEND_OBOE=OFF -DALSOFT_REQUIRE_OPENSL=ON -DALSOFT_INSTALL=OFF
    cmake --build "$b" --parallel "$jobs"
    install -m 644 "$(find "$b" -type f -name 'libopenal.so*' -print -quit)" "$dest/libopenal.so"
    "$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded "$dest/"{libgl4es_114,libopenal}.so
    if [[ -n $ft ]]; then
        b="$work/freetype-$abi"
        cmake -S "$ft" -B "$b" "${cfg[@]}" -DBUILD_SHARED_LIBS=ON \
            -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_BZIP2=ON
        cmake --build "$b" --parallel "$jobs"
        install -m 644 "$(find "$b" -type f -name 'libfreetype.so*' -print -quit)" "$dest/libfreetype.so"
        "$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded "$dest/libfreetype.so"
    fi
done
