#!/usr/bin/env python3
"""Build and structurally verify the KernelSU module ZIP."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path, PurePosixPath
import stat
import struct
import sys
import zipfile

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUTPUT = ROOT.parent / "LinYi-v1.0.2.zip"
REQUIRED = {
    "module.prop",
    "customize.sh",
    "service.sh",
    "uninstall.sh",
    "config.conf",
    "bin/arm64-v8a/volume_music_daemon",
    "bin/armeabi-v7a/volume_music_daemon",
}
EXECUTABLES = {
    "build.sh",
    "customize.sh",
    "service.sh",
    "uninstall.sh",
    "bin/arm64-v8a/volume_music_daemon",
    "bin/armeabi-v7a/volume_music_daemon",
}


def included_files() -> list[Path]:
    result = []
    for path in ROOT.rglob("*"):
        if not path.is_file():
            continue
        relative = path.relative_to(ROOT)
        if relative.parts[:2] == ("tests", "build"):
            continue
        if "__pycache__" in relative.parts or path.suffix == ".pyc":
            continue
        if path.name in {"daemon.log", "daemon.pid"}:
            continue
        result.append(path)
    return sorted(result, key=lambda item: item.relative_to(ROOT).as_posix())


def check_elf(name: str, data: bytes) -> dict[str, object]:
    expected_class = 2 if "arm64" in name else 1
    expected_machine = 183 if "arm64" in name else 40
    if len(data) < 52 or data[:4] != b"\x7fELF":
        raise ValueError(f"{name}: not an ELF binary")
    if data[4] != expected_class:
        raise ValueError(f"{name}: wrong ELF class {data[4]}")
    if data[5] != 1:
        raise ValueError(f"{name}: expected little-endian ELF")
    machine = struct.unpack_from("<H", data, 18)[0]
    if machine != expected_machine:
        raise ValueError(f"{name}: expected machine {expected_machine}, got {machine}")
    if expected_class == 2:
        phoff = struct.unpack_from("<Q", data, 32)[0]
        phentsize = struct.unpack_from("<H", data, 54)[0]
        phnum = struct.unpack_from("<H", data, 56)[0]
    else:
        phoff = struct.unpack_from("<I", data, 28)[0]
        phentsize = struct.unpack_from("<H", data, 42)[0]
        phnum = struct.unpack_from("<H", data, 44)[0]
    if phoff + phentsize * phnum > len(data):
        raise ValueError(f"{name}: invalid program header table")
    for index in range(phnum):
        p_type = struct.unpack_from("<I", data, phoff + index * phentsize)[0]
        if p_type == 3:  # PT_INTERP means a dynamic loader is required.
            raise ValueError(f"{name}: binary is not statically linked")
    return {
        "path": name,
        "elf_class": "ELF64" if expected_class == 2 else "ELF32",
        "machine": machine,
        "static": True,
        "bytes": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
    }


def main() -> int:
    output = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else DEFAULT_OUTPUT
    files = included_files()
    names = {path.relative_to(ROOT).as_posix() for path in files}
    missing = REQUIRED - names
    if missing:
        raise SystemExit(f"Missing required files: {sorted(missing)}")

    binaries = []
    for name in sorted(REQUIRED):
        if name.startswith("bin/"):
            binaries.append(check_elf(name, (ROOT / name).read_bytes()))

    digests = []
    for path in files:
        name = path.relative_to(ROOT).as_posix()
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        digests.append(f"{digest}  {name}")
    manifest = ("\n".join(digests) + "\n").encode("utf-8")
    validation = (json.dumps({"format": "KernelSU module", "elf": binaries},
                             indent=2) + "\n").encode("utf-8")

    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in files:
            name = path.relative_to(ROOT).as_posix()
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.create_system = 3
            mode = 0o755 if name in EXECUTABLES else 0o644
            info.external_attr = (stat.S_IFREG | mode) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(info, path.read_bytes())
        for name, data in (("manifest.sha256", manifest),
                           ("validation.json", validation)):
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | 0o644) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(info, data)

    with zipfile.ZipFile(output, "r") as archive:
        bad = archive.testzip()
        if bad is not None:
            raise SystemExit(f"CRC validation failed: {bad}")
        archived = set(archive.namelist())
        if not REQUIRED.issubset(archived):
            raise SystemExit("ZIP lost required module entries")
        for name in REQUIRED:
            if PurePosixPath(name).is_absolute() or ".." in PurePosixPath(name).parts:
                raise SystemExit(f"Unsafe archive path: {name}")
        for binary in binaries:
            check_elf(str(binary["path"]), archive.read(str(binary["path"])))

    print(f"Created: {output}")
    print(f"Files: {len(files) + 2}; ZIP bytes: {output.stat().st_size}")
    print(f"SHA256: {hashlib.sha256(output.read_bytes()).hexdigest()}")
    for binary in binaries:
        print(f"Verified {binary['path']}: {binary['elf_class']} "
              f"machine={binary['machine']} bytes={binary['bytes']}")
    print("ZIP CRC and required-entry checks passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
