#!/usr/bin/env python3
"""Check that a published Guest manifest identifies the files in its own JRE."""
import argparse
import hashlib
import json
from pathlib import Path
import tarfile


def check(archive, major, arch):
    name = f"jre{major}-android-{arch}"
    profile = json.loads((archive.parent / f"{name}.guest.json").read_text())
    family = {8: 1, 17: 5, 21: 6, 25: 6}[major]
    abi = "arm64-v8a" if arch == "arm64" else "x86_64"
    if (profile["major"], profile["family"], profile["abi"]) != (major, family, abi):
        raise ValueError(f"Wrong loader profile for {name}")
    expected = {"guest_loader"}
    if arch == "arm64":
        expected.update({
            "guest_runtime", "guest_hotspot_loader", "guest_stubs", "guest_tls",
            "guest_owner", "guest_detach", "guest_exit", "guest_process_init",
            "guest_inline", "guest_inline_v5", "guest_interpreter", "guest_env_router",
            "guest_slot_router", "guest_array_cache", "guest_peer_router",
        })
    enabled = {k for k, v in profile.items() if k.startswith("guest_") and v == 1}
    if enabled != expected:
        raise ValueError(f"Unexpected capability difference for {name}: {enabled ^ expected}")

    cpu = "aarch64" if arch == "arm64" else "amd64"
    base = Path("lib", cpu) if major == 8 else Path("lib")
    files = {base / "libjava.so": "libjava", base / "server/libjvm.so": "libjvm",
             Path("lib/rt.jar" if major == 8 else "lib/modules"): "classes"}
    with tarfile.open(archive, "r|xz") as source:
        for member in source:
            key = files.pop(Path(member.name), None)
            if key:
                if not member.isfile():
                    raise ValueError(f"{member.name} must be a regular file")
                with source.extractfile(member) as data:
                    digest = hashlib.file_digest(data, "sha256").hexdigest()
                if digest != profile[key]:
                    raise ValueError(f"Digest mismatch for {member.name}")
    if files:
        raise ValueError(f"Runtime members missing from {archive}: {list(files)}")
    print(f"PASS {name} loader, capabilities and all image digests")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("major", type=int, choices=(8, 17, 21, 25))
    parser.add_argument("arch", choices=("arm64", "x86_64"))
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    check(args.directory / f"jre{args.major}-android-{args.arch}.tar.xz", args.major, args.arch)
