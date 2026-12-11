#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source_dir=${1:-}
out=$(realpath -m "${2:-$root/build/ltw-release}")
ndk=$(realpath "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME to an Android NDK directory}")
revision=$(cat "$root/modules/ltw/REVISION")
export LC_ALL=C
ltw_patches=("$root"/modules/ltw/*.patch)
patch_manifest=''
for ltw_patch in "${ltw_patches[@]}"; do
    patch_sha=$(sha256sum "$ltw_patch" | cut -d' ' -f1)
    printf -v patch_manifest '%sLTW-%s sha256 %s\n' "$patch_manifest" "${ltw_patch##*/}" "$patch_sha"
done
jobs=${RUSTMC_BUILD_JOBS:-2}
source_native=ltw/src/main/tinywrapper
checkout=''
stage=''
trap '
    if [[ -n ${checkout:-} ]]; then rm -rf -- "$checkout"; fi
    if [[ -n ${stage:-} ]]; then rm -rf -- "$stage"; fi
' EXIT
[[ ! -e "$out" ]] || { echo "Output already exists: $out" >&2; exit 1; }

if [[ -z "$source_dir" ]]; then
    source_dir="$root/build/ltw-work/source"
    if [[ ! -e "$source_dir" ]]; then
        mkdir -p "$(dirname "$source_dir")"
        checkout=$(mktemp -d "$(dirname "$source_dir")/.checkout.XXXXXX")
        git -C "$checkout" init -q
        git -C "$checkout" fetch --depth 1 https://github.com/MojoLauncher/LTW.git "$revision"
        git -C "$checkout" checkout -q --detach FETCH_HEAD
        mv -T -- "$checkout" "$source_dir"
        checkout=''
    fi
fi
source_dir=$(realpath "$source_dir")
cache_key=$(printf '%s\n' "$source_dir" "$ndk" "$revision" "$patch_manifest" | sha256sum | cut -c1-16)
build_root=$(realpath -m "${RUSTMC_LTW_BUILD_DIR:-$root/build/ltw-work/cmake-$cache_key}")
[[ $(git -C "$source_dir" rev-parse HEAD) == "$revision" ]] || {
    echo "Expected LTW at $revision" >&2
    exit 1
}
if [[ -n $(git -C "$source_dir" status --porcelain --untracked-files=all --ignored -- "$source_native" LICENSE) ]]; then
    echo "LTW source has local files or changes; use a clean checkout" >&2
    exit 1
fi
toolchain="$ndk/build/cmake/android.toolchain.cmake"
llvm="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin"
[[ -f "$toolchain" && -x "$llvm/llvm-strip" ]] || { echo "Invalid Android NDK: $ndk" >&2; exit 1; }
export SOURCE_DATE_EPOCH
SOURCE_DATE_EPOCH=$(git -C "$source_dir" show -s --format=%ct "$revision")

# Leave the upstream checkout untouched, and build from a reproducible snapshot.
mkdir -p "$build_root/source" "$(dirname "$out")"
git -C "$source_dir" archive "$revision" "$source_native" | tar -xf - -C "$build_root/source"
patched_source="$build_root/source/$source_native"
for ltw_patch in "${ltw_patches[@]}"; do
    patch --batch -d "$patched_source" -p1 < "$ltw_patch"
done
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
for ltw_patch in "${ltw_patches[@]}"; do
    install -D -m 644 "$ltw_patch" "$stage/notices/LTW-${ltw_patch##*/}"
done
printf 'https://github.com/MojoLauncher/LTW/tree/%s\n%s' \
    "$revision" "$patch_manifest" > "$stage/notices/LTW-source.txt"
mv -T -- "$stage" "$out"
stage=''
printf '%s\n' "$out"
