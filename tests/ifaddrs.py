#!/usr/bin/env python3
"""Test the actual patched HotSpot Android interface enumerator on Linux or Android."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path("src/hotspot/os/linux/os_perf_linux.cpp")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("major", choices=("17", "21", "25"))
    parser.add_argument("archive", type=Path)
    parser.add_argument("--compiler", default="clang++")
    parser.add_argument("--output", type=Path, help="build an executable without running it")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        with tarfile.open(args.archive, "r:gz") as archive:
            for member in archive:
                if member.isfile() and Path(*Path(member.name).parts[1:]) == SOURCE:
                    dest = root / SOURCE
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    dest.write_bytes(archive.extractfile(member).read())
                    break
            else:
                raise ValueError("HotSpot source missing from archive")
        subprocess.run(["git", "init", "-q", root], check=True)
        subprocess.run(["git", "-C", root, "apply", "--include=" + str(SOURCE),
                        ROOT / "patches" / f"port-{args.major}.patch"], check=True)
        source = (root / SOURCE).read_text()
        start = source.index("// The public ifaddrs struct is full of pointers.")
        end = source.index("\n#endif\n", source.index("void freeifaddrs(ifaddrs* list) {", start))
        (root / "ifaddrs_under_test.inc").write_text(source[start:end] + "\n")
        executable = args.output.resolve() if args.output else root / "ifaddrs-test"
        command = [args.compiler, "-std=c++11", "-O2", "-Wall", "-Wextra",
                   "-Werror=uninitialized", "-I", str(root), str(ROOT / "tests/IfaddrsCheck.cpp"),
                   "-o", str(executable)]
        if args.output:
            command[1:1] = ["-static-libstdc++"]
        else:
            command[1:1] = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        subprocess.run(command, check=True)
        if not args.output:
            subprocess.run([executable], check=True)
        print(f"PASS Java {args.major} interface enumerator built" + (" and exercised" if not args.output else ""))


if __name__ == "__main__":
    main()
