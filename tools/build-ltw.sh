#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source_dir="$root/modules/ltw/source"
out=$(realpath -m "${1:-$root/build/ltw-release}")
ndk=$(realpath "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME to an Android NDK directory}")
export LC_ALL=C
jobs=${RUSTMC_BUILD_JOBS:-2}
source_native=ltw/src/main/tinywrapper
stage=''
trap 'if [[ -n ${stage:-} ]]; then rm -rf -- "$stage"; fi' EXIT
[[ ! -e "$out" ]] || { echo "Output already exists: $out" >&2; exit 1; }
patched_source="$source_dir/$source_native"
[[ -f "$patched_source/CMakeLists.txt" ]] || { echo "Missing LTW module: $patched_source" >&2; exit 1; }
cache_key=$(printf '%s\n' "$ndk" | sha256sum | cut -c1-16)
build_root=$(realpath -m "${RUSTMC_LTW_BUILD_DIR:-$root/build/ltw-native/$cache_key}")
toolchain="$ndk/build/cmake/android.toolchain.cmake"
llvm="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin"
[[ -f "$toolchain" && -x "$llvm/llvm-strip" ]] || { echo "Invalid Android NDK: $ndk" >&2; exit 1; }
export SOURCE_DATE_EPOCH
SOURCE_DATE_EPOCH=$(cat "$root/modules/ltw/SOURCE_DATE_EPOCH")
mkdir -p "$build_root" "$(dirname "$out")"
stage=$(mktemp -d "$(dirname "$out")/.ltw-stage.XXXXXX")
for abi in x86_64 arm64-v8a; do
    build="$build_root/$abi"
    cmake -S "$patched_source" -B "$build" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-26 \
        -DANDROID_STL=c++_static -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_DISABLE_FIND_PACKAGE_Git=ON
    cmake --build "$build" --parallel "$jobs" --target ltw
    install -D -m 644 "$build/libltw.so" "$stage/$abi/libltw.so"
    "$llvm/llvm-strip" --strip-unneeded "$stage/$abi/libltw.so"
done
install -D -m 644 "$source_dir/LICENSE" "$stage/notices/LICENSE-ltw"
python3 "$root/tools/ltw_source_info.py" > "$stage/notices/LTW-source.txt"
mv -T -- "$stage" "$out"
stage=''
printf '%s\n' "$out"
