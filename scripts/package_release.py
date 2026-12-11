#!/usr/bin/env python3
"""Package one dctool release archive with a reproducible SHA-256 sidecar."""

from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import tarfile
import tempfile
import zipfile

ZIP_DATE = (1980, 1, 1, 0, 0, 0)


def sha256(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def add_zip(archive: str, root: str, names: list[str]) -> None:
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as bundle:
        for name in names:
            full = os.path.join(root, name)
            info = zipfile.ZipInfo(name, date_time=ZIP_DATE)
            info.compress_type = zipfile.ZIP_DEFLATED
            mode = os.stat(full).st_mode
            info.external_attr = (mode & 0xFFFF) << 16
            with open(full, "rb") as source, bundle.open(info, "w") as target:
                shutil.copyfileobj(source, target)


def add_tar(archive: str, root: str, names: list[str]) -> None:
    with tarfile.open(archive, "w:gz", format=tarfile.PAX_FORMAT) as bundle:
        for name in names:
            full = os.path.join(root, name)
            info = bundle.gettarinfo(full, arcname=name)
            info.mtime = 0
            info.uid = info.gid = 0
            info.uname = info.gname = ""
            with open(full, "rb") as source:
                bundle.addfile(info, source)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--version", required=True)
    parser.add_argument("--platform", required=True)
    parser.add_argument("--binary", required=True)
    parser.add_argument("--outdir", required=True)
    args = parser.parse_args()

    os.makedirs(args.outdir, exist_ok=True)
    base = f"dctool-{args.version}-{args.platform}"
    with tempfile.TemporaryDirectory() as stage:
        binary_name = os.path.basename(args.binary)
        shutil.copy2(args.binary, os.path.join(stage, binary_name))
        os.chmod(os.path.join(stage, binary_name), 0o755)
        for doc in ("README.md", "LICENSE"):
            target = os.path.join(stage, doc)
            shutil.copy2(doc, target)
            os.chmod(target, 0o644)

        names = [binary_name, "README.md", "LICENSE"]
        if args.platform.startswith("windows"):
            archive = os.path.join(args.outdir, base + ".zip")
            add_zip(archive, stage, names)
        else:
            archive = os.path.join(args.outdir, base + ".tar.gz")
            add_tar(archive, stage, names)

    digest = sha256(archive)
    sidecar = archive + ".sha256"
    with open(sidecar, "w", encoding="ascii") as handle:
        handle.write(f"{digest}  {os.path.basename(archive)}\n")
    print(archive)
    print(sidecar)
    print(digest)


if __name__ == "__main__":
    main()
