#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"
: "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}"
: "${JAVA_HOME:?Set JAVA_HOME to JDK 8 for Ant and javah}"
if [[ ! -x "$JAVA_HOME/bin/javah" ]]; then
    echo "LWJGL 2 requires JDK 8 (javah)" >&2
    exit 1
fi
ant=${ANT:-ant}

mkdir -p build
work=$(mktemp -d "$root/build/lwjgl2.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
cp -a modules/lwjgl2 "$work/src"
(
    cd "$work/src"
    "$ant" jars headers
)
stage="$root/build/legacy-release"
mkdir -p "$stage/lwjgl2"
cp "$work/src/libs/"{lwjgl,lwjgl_util}.jar "$stage/lwjgl2/"
for entry in android-x86_64:x86_64 android-arm64:arm64-v8a; do
    preset=${entry%%:*}
    abi=${entry#*:}
    cmake --preset "$preset" -B "$work/$abi" -DRUSTMC_LWJGL2_DIR="$work/src"
    cmake --build "$work/$abi" --parallel "${JOBS:-4}"
    cmake --install "$work/$abi" --prefix "$work/install"
    (cd "$work/install/lwjgl2/$abi" && zip -q "$stage/lwjgl2/lwjgl-native-$abi.jar" liblwjgl64.so)
    mkdir -p "$stage/apk/lib/$abi"
    cp "$work/install/apk/lib/$abi/"{libglfw,libmojoexec}.so "$stage/apk/lib/$abi/"
done
printf 'Built legacy artifacts: %s\n' "$stage"
