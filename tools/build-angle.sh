#!/usr/bin/env bash
# Build the pinned upstream ANGLE without Mojo's build or runtime infrastructure.
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source_dir=$(realpath "${1:?Usage: tools/build-angle.sh /path/to/synced/angle [output-dir]}")
out=$(realpath -m "${2:-$root/build/angle-release}")
revision=$(cat "$root/modules/angle/REVISION")
jobs=${RUSTMC_BUILD_JOBS:-2}
[[ $(git -C "$source_dir" rev-parse HEAD) == "$revision" ]] || {
    echo "Expected ANGLE at $revision" >&2
    exit 1
}
git -C "$source_dir" diff --quiet "$revision" -- || {
    echo 'ANGLE source has tracked changes; do not label it as the pinned build' >&2
    exit 1
}
gn="$source_dir/buildtools/linux64/gn"
[[ -x "$gn" ]] || { echo "Missing synced ANGLE GN: $gn" >&2; exit 1; }
command -v ninja >/dev/null
[[ ! -e "$out" ]] || { echo "Output already exists: $out" >&2; exit 1; }
mkdir -p "$(dirname "$out")"
stage=$(mktemp -d "$(dirname "$out")/.angle-stage.XXXXXX")
trap 'if [[ -n ${stage:-} ]]; then rm -rf -- "$stage"; fi' EXIT
cd "$source_dir"
for abi in x86_64 arm64-v8a; do
    case "$abi" in x86_64) cpu=x64 ;; arm64-v8a) cpu=arm64 ;; esac
    build="out/RustMC-$cpu"
    mkdir -p "$build" "$stage/$abi"
    cat > "$build/args.gn" <<GN
target_os = "android"
target_cpu = "$cpu"
android_ndk_api_level = 26
is_component_build = false
is_debug = false
symbol_level = 0
angle_libs_suffix = "_angle"
angle_enable_vulkan = true
angle_enable_trace = false
GN
    "$gn" gen "$build" --fail-on-unused-args
    ninja -C "$build" -j "$jobs" libEGL libGLESv2
    for lib in libEGL_angle.so libGLESv2_angle.so; do
        install -m 644 "$build/$lib" "$stage/$abi/$lib"
    done
done
mkdir "$stage/notices"
install -m 644 LICENSE "$stage/notices/LICENSE-angle"
printf 'https://github.com/google/angle/tree/%s\n' "$revision" > "$stage/notices/ANGLE-source.txt"
mv -T -- "$stage" "$out"
stage=''
printf '%s\n' "$out"
