#!/usr/bin/env bash
# Build the JNI libraries used by a GLFW/OpenGL client from a matching LWJGL source tag.
set -euo pipefail
src=$(realpath "${1:?Pass the LWJGL source directory}")
ffi=$(realpath "${2:?Pass the libffi source directory}")
out=$(realpath -m "${3:?Pass the output directory}")
bin="${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64/bin"
jdk=${JAVA_HOME:?Set JAVA_HOME to a Linux JDK}
jobs=${RUSTMC_BUILD_JOBS:-2}
core="$src/modules/lwjgl/core/src"
mkdir -p "$out"
work=$(mktemp -d "$out/lwjgl3-build.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
shopt -s nullglob
for abi in x86_64 arm64-v8a; do
    case "$abi" in
        x86_64) triplet=x86_64-linux-android; arch=x64 ;;
        arm64-v8a) triplet=aarch64-linux-android; arch=arm64 ;;
    esac
    cc="$bin/${triplet}26-clang"
    target="$out/$abi"
    mkdir -p "$target" "$work/$abi"
    (
        cd "$work/$abi"
        CC="$cc" AR="$bin/llvm-ar" RANLIB="$bin/llvm-ranlib" CFLAGS='-O2 -fPIC' \
            "$ffi/configure" --host="$triplet" --disable-shared --enable-static --disable-docs
        make -j"$jobs" libffi.la
    )
    flags=(-std=gnu11 -O2 -fPIC -DNDEBUG -DLWJGL_LINUX "-DLWJGL_$arch"
        -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64
        "-I$jdk/include" "-I$jdk/include/linux"
        "-I$core/main/c" "-I$core/main/c/linux")
    so=(-shared -Wl,--no-undefined)
    linux=()
    for path in "$core/generated/c/linux/"*.c; do
        case "$path" in
            *LibIOURing.c|*LibURing.c) ;; # No io_uring backend in launcher Android clients.
            *) linux+=("$path") ;;
        esac
    done
    "$cc" "${flags[@]}" "${so[@]}" -Wl,-soname,liblwjgl.so \
        "-I$work/$abi/include" "$core/main/c/"*.c "$core/generated/c/"*.c "${linux[@]}" \
        "$work/$abi/.libs/libffi.a" -ldl -o "$target/liblwjgl.so"
    for module in opengl stb tinyfd; do
        dir="$src/modules/lwjgl/$module/src"
        generated=()
        for path in "$dir/generated/c/"*.c; do
            case "$path" in *org_lwjgl_opengl_WGL.c) ;; *) generated+=("$path") ;; esac
        done
        main=()
        if [[ $module == tinyfd ]]; then main=("$dir/main/c/"*.c); fi
        name="liblwjgl_$module.so"
        "$cc" "${flags[@]}" "${so[@]}" "-Wl,-soname,$name" "-I$dir/main/c" \
            "${generated[@]}" "${main[@]}" -lm -ldl -o "$target/$name"
    done
    "$bin/llvm-strip" --strip-unneeded "$target/"*.so
done
