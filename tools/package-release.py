#!/usr/bin/env python3
"""Stage Android runtime files and produce a single integrity manifest. Never uploads."""
import argparse
import hashlib
import json
import re
import shutil
import struct
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ABIS = {"x86_64": "x86_64", "arm64-v8a": "arm64"}
ANGLE_LIBS = ("libEGL_angle.so", "libGLESv2_angle.so")
ANGLE_SHA256 = "4a6399ef9cfbf0792fdecc3845a34d72a90dc64146983f71054ca8d7c30caa71"
MOJO_SHA256 = "cd0c5e7458ee85a2c020a7d6138ca800771ebe76cdf5e43f2232b3fcf00a2b16"


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def copy(source, root, name):
    out = root / name
    out.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, out)


def check_android_lib(path, abi):
    with path.open("rb") as f:
        header = f.read(20)
    expected_machine = {"x86_64": 62, "arm64-v8a": 183}[abi]
    if (len(header) != 20 or header[:6] != b"\x7fELF\x02\x01"
            or struct.unpack_from("<HH", header, 16) != (3, expected_machine)):
        raise ValueError(f"{path}: expected an Android {abi} shared library")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", help="Unique local release directory name")
    compat = parser.add_mutually_exclusive_group(required=True)
    compat.add_argument("--input-runtime", type=Path, help="Reuse inputs from a prepared runtime; verify its manifest when present")
    compat.add_argument("--apk-libs", type=Path, help="Local directory with compatibility SOs under ABI subdirectories")
    compat.add_argument("--mojo-apk", type=Path, help="Offline bootstrap import from a saved justicia-h1 APK")
    angle = parser.add_mutually_exclusive_group()
    angle.add_argument("--angle", type=Path, help="Local output from tools/build-angle.sh")
    angle.add_argument("--angle-apk", type=Path, help="Legacy offline import from the pinned AnglePlugin APK")
    parser.add_argument("--dist", type=Path, default=ROOT / "dist", help="Parent for the staged runtime")
    parser.add_argument("--ltw", type=Path, help="Local output from tools/build-ltw.sh")
    parser.add_argument("--gl4es", type=Path, help="Local output from tools/build-gl4es-ndk.sh")
    parser.add_argument("--legacy-awt", type=Path, help="Local output of tools/build-legacy-awt.sh")
    parser.add_argument("--legacy", type=Path, default=ROOT / "build/legacy-release")
    parser.add_argument("--java", type=Path, help="Prepared server Java dir with java-N/android-ARCH.zip")
    parser.add_argument("--lwjgl3", type=Path, help="Optional directory with version subdirs (e.g. 3.3.3/) containing Android JARs and hashes.sha1")
    parser.add_argument("--sdl", type=Path, help="Local output of tools/build-sdl.sh (both native ABIs and Java bindings)")
    parser.add_argument("--shader-tools", type=Path, help="Local Shaderc and SPIRV-Cross binaries under ABI subdirectories")
    args = parser.parse_args()
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._-]{0,63}", args.version):
        parser.error("invalid release version")
    input_files = None
    if args.input_runtime:
        if args.java or args.lwjgl3 or args.shader_tools:
            parser.error("--input-runtime replaces --java, --lwjgl3 and --shader-tools")
        args.input_runtime = args.input_runtime.resolve()
        args.apk_libs = args.input_runtime / "apk/lib"
        args.java = args.input_runtime / "java"
        args.lwjgl3 = args.input_runtime / "lwjgl3"
        args.shader_tools = args.input_runtime / "shader-tools"
        manifest_path = args.input_runtime / "manifest.json"
        if manifest_path.is_file():
            source_manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            if source_manifest.get("schema") != 1 or not isinstance(source_manifest.get("files"), dict):
                parser.error(f"unsupported input manifest: {manifest_path}")
            input_files = source_manifest["files"]

    def copy_input(source, root, name):
        copy(source, root, name)
        if input_files is not None:
            relative = source.relative_to(args.input_runtime).as_posix()
            record = input_files.get(relative, {})
            staged = root / name
            if record.get("size") != staged.stat().st_size or record.get("sha256") != digest(staged):
                parser.error(f"SHA-256 mismatch or missing input checksum: {source}")

    if args.mojo_apk and digest(args.mojo_apk) != MOJO_SHA256:
        parser.error("APK SHA-256 does not match justicia-h1")
    if args.angle_apk and digest(args.angle_apk) != ANGLE_SHA256:
        parser.error("APK SHA-256 does not match the pinned ANGLE build")
    dist = args.dist
    out = dist / args.version
    if out.exists():
        parser.error(f"{out} already exists; choose a fresh release version")
    dist.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".staging-", dir=dist) as temp:
        stage = Path(temp) / "release"
        for name in ("lwjgl.jar", "lwjgl_util.jar", *(f"lwjgl-native-{abi}.jar" for abi in ABIS)):
            copy(args.legacy / "lwjgl2" / name, stage, f"lwjgl2/{name}")
        required = ("libopenal.so", "libfreetype.so")
        if not args.ltw:
            required += ("libltw.so",)
        if not args.gl4es:
            required += ("libgl4es_114.so",)
        for abi in ABIS:
            base = f"apk/lib/{abi}"
            for name in ("libglfw.so", "libmojoexec.so"):
                copy(args.legacy / base / name, stage, f"{base}/{name}")
        if args.mojo_apk:
            with zipfile.ZipFile(args.mojo_apk) as apk:
                for abi in ABIS:
                    for name in required:
                        (stage / f"apk/lib/{abi}/{name}").write_bytes(apk.read(f"lib/{abi}/{name}"))
        else:
            local_angle = any((args.apk_libs / abi / name).exists() for abi in ABIS for name in ANGLE_LIBS)
            if local_angle and args.angle_apk:
                parser.error("ANGLE supplied in both --apk-libs and --angle-apk")
            inherited_angle = ANGLE_LIBS if local_angle and not args.angle else ()
            for abi in ABIS:
                for name in required + inherited_angle:
                    copy_input(args.apk_libs / abi / name, stage, f"apk/lib/{abi}/{name}")
            notices = (args.input_runtime or args.apk_libs) / "notices"
            if notices.is_dir():
                shutil.copytree(notices, stage / "notices")
        if args.gl4es:
            for abi in ABIS:
                source = args.gl4es / abi / "libgl4es_114.so"
                try:
                    check_android_lib(source, abi)
                except (OSError, ValueError) as error:
                    parser.error(str(error))
                copy(source, stage, f"apk/lib/{abi}/{source.name}")
            copy(ROOT / "modules/gl4es/LICENSE", stage, "notices/LICENSE-gl4es")
        if args.ltw:
            notices = args.ltw / "notices"
            provenance = notices / "LTW-source.txt"
            revision = (ROOT / "modules/ltw/REVISION").read_text().strip()
            patches = sorted((ROOT / "modules/ltw").glob("*.patch"))
            source_lines = [f"https://github.com/MojoLauncher/LTW/tree/{revision}"]
            patch_names = []
            for patch in patches:
                name = f"LTW-{patch.name}"
                patch_names.append(name)
                expected_patch = patch.read_bytes()
                if not (notices / name).is_file() or (notices / name).read_bytes() != expected_patch:
                    parser.error(f"LTW input does not match local patch {patch.name}")
                source_lines.append(f"{name} sha256 {hashlib.sha256(expected_patch).hexdigest()}")
            if not provenance.is_file() or provenance.read_text().splitlines() != source_lines:
                parser.error("LTW input does not match the pinned revision and patch series")
            for abi in ABIS:
                source = args.ltw / abi / "libltw.so"
                try:
                    check_android_lib(source, abi)
                except (OSError, ValueError) as error:
                    parser.error(str(error))
                copy(source, stage, f"apk/lib/{abi}/{source.name}")
            for name in ("LTW-source.txt", "LICENSE-ltw", *patch_names):
                copy(notices / name, stage, f"notices/{name}")
        if args.angle_apk:
            with zipfile.ZipFile(args.angle_apk) as apk:
                for abi in ABIS:
                    for name in ANGLE_LIBS:
                        (stage / f"apk/lib/{abi}/{name}").write_bytes(apk.read(f"lib/{abi}/{name}"))
        if args.angle:
            provenance = args.angle / "notices/ANGLE-source.txt"
            revision = (ROOT / "modules/angle/REVISION").read_text().strip()
            expected_source = f"https://github.com/google/angle/tree/{revision}"
            if not provenance.is_file() or provenance.read_text().strip() != expected_source:
                parser.error("ANGLE input does not match modules/angle/REVISION")
            for abi in ABIS:
                for name in ANGLE_LIBS:
                    source = args.angle / abi / name
                    try:
                        check_android_lib(source, abi)
                    except (OSError, ValueError) as error:
                        parser.error(str(error))
                    copy(source, stage, f"apk/lib/{abi}/{name}")
        if args.sdl:
            for abi in ABIS:
                base = f"apk/lib/{abi}"
                for name in ("libSDL3.so", "libmojoexec.so"):
                    copy(args.sdl / base / name, stage, f"{base}/{name}")
            for source in sorted((args.sdl / "apk/java/git/mojo/sdl").glob("*.java")):
                copy(source, stage, f"apk/java/git/mojo/sdl/{source.name}")
            if not (stage / "apk/java/git/mojo/sdl/SDLActivity.java").is_file():
                parser.error("SDL3 Java bindings are missing; run tools/build-sdl.sh")
        if args.shader_tools:
            for abi in ABIS:
                for name in ("libshaderc.so", "libspirv-cross-c-shared.so"):
                    copy_input(args.shader_tools / abi / name, stage, f"shader-tools/{abi}/{name}")
        if args.legacy_awt:
            for name in ("cacio-shared.jar", "cacio-androidnw.jar", "legacy-awt-bridge.jar"):
                path = f"java/{name}"
                copy(args.legacy_awt / path, stage, f"legacy-awt/{path}")
            for abi in ABIS:
                for name in ("libawt_xawt.so", "libmojoawt.so"):
                    path = f"native/{abi}/{name}"
                    copy(args.legacy_awt / path, stage, f"legacy-awt/{path}")
            for name, source in {
                "GPL-3.0-legacy-awt": "legacy-awt/native/GPL-3",
            }.items():
                copy(ROOT / "modules" / source, stage, f"notices/{name}")
        if args.java:
            versions = sorted(path for path in args.java.iterdir() if re.fullmatch(r"java-\d+", path.name))
            if not versions:
                parser.error("no Java versions found in the supplied directory")
            for version in versions:
                for arch in ABIS.values():
                    name = f"android-{arch}.zip"
                    copy_input(version / name, stage, f"java/{version.name}/{name}")
        if args.lwjgl3:
            versions = sorted(path for path in args.lwjgl3.iterdir() if re.fullmatch(r"\d+\.\d+\.\d+", path.name))
            if not versions:
                parser.error("no LWJGL 3 releases found in the supplied directory")
            for version in versions:
                jars = sorted(version.glob(f"lwjgl*-{version.name}.jar"))
                required_jars = [f"lwjgl{suffix}-{version.name}.jar" for suffix in ("", "-natives-linux", "-natives-linux-arm64")]
                if not all((version / name).is_file() for name in required_jars):
                    parser.error(f"Java and both Android native archives are required in {version}")
                checksums = {}
                if input_files is None:
                    checksum_path = version / "hashes.sha1"
                    if not checksum_path.is_file():
                        parser.error(f"missing checksums: {checksum_path}")
                    for line in checksum_path.read_text().splitlines():
                        if line.strip():
                            sha, filename = line.split(maxsplit=1)
                            checksums[filename.lstrip("*")] = sha
                for source in jars:
                    if input_files is None and hashlib.sha1(source.read_bytes()).hexdigest() != checksums.get(source.name):
                        parser.error(f"SHA-1 mismatch or missing input checksum: {source}")
                    copy_input(source, stage, f"lwjgl3/{version.name}/{source.name}")
        copy(ROOT / "UPSTREAM.md", stage, "notices/UPSTREAM.md")
        files = {
            path.relative_to(stage).as_posix(): {"sha256": digest(path), "size": path.stat().st_size}
            for path in sorted(stage.rglob("*")) if path.is_file()
        }
        manifest = {"schema": 1, "version": args.version, "files": files}
        (stage / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        stage.rename(out)
    print(out)


if __name__ == "__main__":
    main()
