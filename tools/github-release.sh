#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."

usage() { printf 'Usage: %s TAG [--dry-run]\n' "${0##*/}"; }
die() { printf 'Error: %s\n' "$*" >&2; exit 1; }

case ${1:-} in -h|--help) usage; exit 0 ;; esac
if (( $# < 1 || $# > 2 )) || [[ ${2:---dry-run} != --dry-run ]]; then
    usage >&2
    exit 2
fi
tag=$1
[[ $tag =~ ^[a-zA-Z0-9][a-zA-Z0-9._-]{0,63}$ ]] || die "Invalid release tag: $tag"
git check-ref-format "refs/tags/$tag" || die "Invalid Git tag: $tag"

if [[ -f release.local.env ]]; then
    source release.local.env
fi
export ANDROID_NDK_HOME ANDROID_JAR JAVA_HOME
export RUSTMC_BUILD_JOBS=${RUSTMC_BUILD_JOBS:-2}
export JOBS=$RUSTMC_BUILD_JOBS
[[ -z ${ANT:-} ]] || export ANT

if (( $# == 1 )); then
    [[ -z $(git status --porcelain) ]] || die 'Commit your changes before publishing.'
    origin=$(git remote get-url origin)
    [[ $origin =~ ^(https://github\.com/|git@github\.com:|ssh://git@github\.com/)([^/]+/[^/]+)$ ]] ||
        die 'The origin remote must point to a GitHub repository.'
    repo=${BASH_REMATCH[2]%.git}
    commit=$(git rev-parse HEAD)
    gh auth status --hostname github.com
fi

angle_source=${RUSTMCLIBS_ANGLE_SOURCE:-$HOME/.local/share/RustMCLibs/angle-work/angle}
[[ -x "$angle_source/buildtools/linux64/gn" ]] ||
    die "ANGLE environment is missing at $angle_source. See modules/angle/README.md."

mkdir -p build dist/releases
exec 9>build/github-release.lock
flock -n 9 || die 'Another release build is running.'
work=$(mktemp -d "$PWD/build/github-release.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
export TMPDIR="$work"

mkdir -p build/release-logs
logs=$(mktemp -d "$PWD/build/release-logs/$tag.XXXXXX")
run_stage() {
    local label=$1 rc
    shift
    printf '[%s] ' "$label"
    if "$@" >"$logs/$label.log" 2>&1; then
        printf 'OK\n'
    else
        rc=$?
        printf 'FAILED (%s). Log: %s\n' "$rc" "$logs/$label.log" >&2
        tail -n 16 "$logs/$label.log" >&2
        return "$rc"
    fi
}
run_stage queues tools/test-input-queues.sh
run_stage legacy tools/build-legacy.sh
run_stage legacy-awt tools/build-legacy-awt.sh
run_stage sdl tools/build-sdl.sh
run_stage gl4es tools/build-gl4es-ndk.sh "$work/gl4es"
run_stage ltw tools/build-ltw.sh "$work/ltw"
run_stage angle tools/build-angle.sh "$angle_source" "$work/angle"

out=$(mktemp -d "$PWD/dist/releases/$tag.XXXXXX")
run_stage package python3 tools/package-release.py "$tag" --dist "$out" \
    --input-runtime "${RUSTMCLIBS_INPUTS:?Set RUSTMCLIBS_INPUTS in release.local.env}" \
    --legacy-awt build/legacy-awt-release --sdl build/sdl-release --angle "$work/angle" \
    --gl4es "$work/gl4es" --ltw "$work/ltw"

archive="RustMCLibs-$tag-android.zip"
(cd "$out/$tag" && zip -qr -1 "../$archive" .)
(cd "$out" && sha256sum "$archive" > "$archive.sha256")
printf 'Archive and SHA-256: %s/%s\n' "$out" "$archive"

if (( $# == 1 )); then
    [[ $(git rev-parse HEAD) == "$commit" && -z $(git status --porcelain) ]] ||
        die 'Source changed during the build. Release not published.'
    existing_tag=$(git ls-remote --tags origin "refs/tags/$tag")
    [[ -z $existing_tag ]] || die "Tag $tag already exists. Use a new release tag."
    gh release create "$tag" "$out/$archive" "$out/$archive.sha256" --repo "$repo" \
        --target "$commit" --title "RustMCLibs $tag" --generate-notes
fi
