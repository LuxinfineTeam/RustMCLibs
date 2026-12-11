"""Record the upstream revision and the actual vendored LTW source tree."""

import hashlib
from pathlib import Path

MODULE = Path(__file__).resolve().parents[1] / "modules/ltw"


def source_info():
    revision = (MODULE / "REVISION").read_text(encoding="ascii").strip()
    source = MODULE / "source"
    if not (source / "LICENSE").is_file():
        raise FileNotFoundError(f"Missing LTW source: {source}")
    tree_hash = hashlib.sha256()
    for path in sorted(source.rglob("*")):
        if path.is_symlink():
            kind = b"link"
            payload = path.readlink().as_posix().encode()
        elif path.is_file():
            kind = b"file"
            with path.open("rb") as stream:
                payload = hashlib.file_digest(stream, "sha256").digest()
        else:
            continue
        tree_hash.update(kind + b"\0" + path.relative_to(source).as_posix().encode() + b"\0")
        tree_hash.update(hashlib.sha256(payload).digest())
    return (
        f"https://github.com/MojoLauncher/LTW/tree/{revision}\n"
        f"modules/ltw/source sha256 {tree_hash.hexdigest()}\n"
    )


if __name__ == "__main__":
    print(source_info(), end="")
