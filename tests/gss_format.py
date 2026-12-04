#!/usr/bin/env python3
"""Check Java 8 GSS uses the platform's uintptr_t format."""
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
    wrapper = Path("jdk/src/share/native/sun/security/jgss/wrapper")
    share = Path("jdk/src/share/javavm/export")
    unix = Path("jdk/src/solaris/javavm/export")
    paths = [wrapper / "NativeUtil.h", wrapper / "gssapi.h", share / "jni.h", unix / "jni_md.h"]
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
        output = root / "gss-format"
        subprocess.run(["clang", "-std=c11", "-Werror=format", "-Werror=macro-redefined",
                        "-I", root / wrapper, "-I", root / share, "-I", root / unix,
                        ROOT / "tests/GssFormatCheck.c", "-o", output], check=True)
        subprocess.run([output], check=True)


if __name__ == "__main__":
    main()
