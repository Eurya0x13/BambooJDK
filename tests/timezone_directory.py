#!/usr/bin/env python3
"""Test the patched Java 8 Android time-zone directory scanner."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    zone = Path("jdk/src/solaris/native/java/util")
    share = Path("jdk/src/share/javavm/export")
    unix = Path("jdk/src/solaris/javavm/export")
    paths = [zone / "TimeZone_md.c", zone / "TimeZone_md.h", share / "jvm.h", share / "jni.h",
             share / "classfile_constants.h", unix / "jvm_md.h", unix / "jni_md.h"]
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        with tarfile.open(args.archive, "r:gz") as archive:
            for member in archive:
                parts = Path(member.name).parts[1:]
                if member.isfile() and Path(*parts) in paths:
                    dest = root.joinpath(*parts)
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    dest.write_bytes(archive.extractfile(member).read())
        subprocess.run(["git", "init", "-q", root], check=True)
        subprocess.run(["git", "-C", root, "apply", "--include=" + str(paths[0]),
                        ROOT / "patches/platform-8.patch"], check=True)
        stub = root / "include/sys/system_properties.h"
        stub.parent.mkdir(parents=True)
        stub.write_text("#define PROP_VALUE_MAX 92\nint __system_property_get(const char *, char *);\n")
        output = root / "timezone-directory"
        subprocess.run(["clang", "-D_GNU_SOURCE", "-D__ANDROID__", "-ffunction-sections", "-fdata-sections",
                        "-Werror=deprecated-declarations", "-I", root / "include", "-I", root / zone,
                        "-I", root / share, "-I", root / unix, ROOT / "tests/TimeZoneDirectoryCheck.c",
                        "-Wl,--gc-sections", "-o", output], check=True)
        subprocess.run([output], check=True)


if __name__ == "__main__":
    main()
