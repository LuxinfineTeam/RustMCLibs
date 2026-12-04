#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
src="$root/modules/legacy-awt"
: "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME to the Android NDK directory}"
: "${ANDROID_JAR:?Set ANDROID_JAR to an Android SDK platform android.jar}"
: "${JAVA_HOME:?Set JAVA_HOME to a desktop JDK 8}"
if [[ ! -x "$JAVA_HOME/bin/javah" || ! -f "$ANDROID_JAR" ||
      ! -f "$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" ]]; then
    echo "Expected a JDK 8, a platform android.jar, and an Android NDK" >&2
    exit 1
fi
android_jar=$(realpath -- "$ANDROID_JAR")
javac="$(realpath -- "$JAVA_HOME")/bin/javac"
jar="$(realpath -- "$JAVA_HOME")/bin/jar"
toolchain="$(realpath -- "$ANDROID_NDK_HOME")/build/cmake/android.toolchain.cmake"
api=${ANDROID_PLATFORM:-android-26}

mkdir -p "$root/build"
work=$(mktemp -d "$root/build/legacy-awt.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
cd "$src"
mkdir -p "$work/classes/"{shared,androidnw,bridge} "$work/install/java"
export LC_ALL=C
for part in shared androidnw; do
    find "java/cacio-$part/src/main/java" -name '*.java' -print | sort > "$work/$part.sources"
    "$javac" -encoding UTF-8 -XDignore.symbol.file=true -classpath "$work/classes/shared" \
        -d "$work/classes/$part" "@$work/$part.sources"
    "$jar" cf "$work/install/java/cacio-$part.jar" -C "$work/classes/$part" .
done
"$javac" -encoding UTF-8 -classpath "$android_jar" -d "$work/classes/bridge" \
    bridge/src/git/artdeell/mojo/awt/{AWTBridge,LegacyGame}.java
"$jar" cf "$work/install/java/legacy-awt-bridge.jar" -C "$work/classes/bridge" .

for abi in x86_64 arm64-v8a; do
    cmake -S "$src" -B "$work/$abi" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$toolchain" -DANDROID_ABI="$abi" -DANDROID_PLATFORM="$api"
    cmake --build "$work/$abi" --parallel "${JOBS:-4}"
    cmake --install "$work/$abi" --prefix "$work/install"
done

stage="$root/build/legacy-awt-release"
mkdir -p "$stage"
cp -R "$work/install/." "$stage/"
printf 'Built legacy AWT artifacts: %s\n' "$stage"
