#!/usr/bin/env python3
"""Stage Android runtime files and produce a single integrity manifest. Never uploads."""
import argparse
import hashlib
import json
import re
import shutil
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ABIS = {"x86_64": "x86_64", "arm64-v8a": "arm64"}
MOJO_SHA256 = "cd0c5e7458ee85a2c020a7d6138ca800771ebe76cdf5e43f2232b3fcf00a2b16"


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def copy(source, root, name):
    out = root / name
    out.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version", help="Unique local release directory name")
    parser.add_argument("--mojo-apk", type=Path, required=True, help="Local justicia-h1 APK")
    parser.add_argument("--legacy", type=Path, default=ROOT / "build/legacy-release")
    parser.add_argument("--java", type=Path, help="Prepared server Java dir with java-N/android-ARCH.zip")
    parser.add_argument("--lwjgl3", type=Path, help="Optional dir with per-version Android JARs and hashes.sha1")
    args = parser.parse_args()
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._-]{0,63}", args.version):
        parser.error("invalid release version")
    if digest(args.mojo_apk) != MOJO_SHA256:
        parser.error("APK SHA-256 does not match justicia-h1")
    dist = ROOT / "dist"
    out = dist / args.version
    if out.exists():
        parser.error(f"{out} already exists; choose a fresh release version")
    dist.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".staging-", dir=dist) as temp:
        stage = Path(temp) / "release"
        for name in ("lwjgl.jar", "lwjgl_util.jar", *(f"lwjgl-native-{abi}.jar" for abi in ABIS)):
            copy(args.legacy / "lwjgl2" / name, stage, f"lwjgl2/{name}")
        with zipfile.ZipFile(args.mojo_apk) as apk:
            for abi in ABIS:
                base = f"apk/lib/{abi}"
                for name in ("libglfw.so", "libmojoexec.so"):
                    copy(args.legacy / base / name, stage, f"{base}/{name}")
                for name in ("libgl4es_114.so", "libopenal.so", "libfreetype.so"):
                    with apk.open(f"lib/{abi}/{name}") as source, (stage / base / name).open("wb") as target:
                        shutil.copyfileobj(source, target)
            for name in ("LICENSE-gl4es", "LICENSE-pffft", "LICENSE-mojoexec"):
                with apk.open(f"assets/licenses/{name}") as source:
                    path = stage / "notices" / name
                    path.parent.mkdir(exist_ok=True)
                    path.write_bytes(source.read())
        if args.java:
            versions = sorted(path for path in args.java.iterdir() if re.fullmatch(r"java-\d+", path.name))
            if not versions:
                parser.error("no Java versions found in the supplied directory")
            for version in versions:
                for arch in ABIS.values():
                    name = f"android-{arch}.zip"
                    copy(version / name, stage, f"java/{version.name}/{name}")
        if args.lwjgl3:
            versions = sorted(path for path in args.lwjgl3.iterdir() if re.fullmatch(r"v\d+\.\d+\.\d+-r\d+", path.name))
            if not versions:
                parser.error("no LWJGL 3 releases found in the supplied directory")
            for version in versions:
                archives = sorted(version.glob("*-natives-*.jar"))
                if not archives:
                    parser.error(f"no native JARs in {version}")
                for source in [version / "hashes.sha1", *archives]:
                    copy(source, stage, f"lwjgl3/{version.name}/{source.name}")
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
