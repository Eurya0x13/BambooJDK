#!/usr/bin/env python3
"""Test patched management stat parsing against malformed and real /proc data."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path("src/jdk.management/linux/native/libmanagement_ext/UnixOperatingSystem.c")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("major", choices=("17", "21", "25"))
    parser.add_argument("archive", type=Path)
    parser.add_argument("--compiler", default="clang")
    parser.add_argument("--output", type=Path, help="build an executable without running it")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        with tarfile.open(args.archive, "r:gz") as archive:
            for member in archive:
                if member.isfile() and Path(*Path(member.name).parts[1:]) == SOURCE:
                    target = root / SOURCE
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(archive.extractfile(member).read())
                    break
            else:
                raise ValueError("management source missing from archive")
        subprocess.run(["git", "init", "-q", root], check=True)
        subprocess.run(["git", "-C", root, "apply", "--include=" + str(SOURCE),
                        ROOT / "patches" / f"platform-{args.major}.patch"], check=True)
        source = target.read_text()
        start = source.index("static int vread_statdata(")
        end = source.index("\n/**\n * This method must be called first", start)
        (root / "proc_stat_under_test.inc").write_text(source[start:end])
        executable = args.output.resolve() if args.output else root / "proc-stat-check"
        command = [args.compiler, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror=format",
                   "-Werror=format-nonliteral", "-I", str(root), ROOT / "tests/ProcStatCheck.c",
                   "-o", executable]
        if not args.output:
            command[1:1] = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        subprocess.run(command, check=True)
        if not args.output:
            subprocess.run([executable, root], check=True)
        print(f"PASS Java {args.major} process stat parser built" + (" and exercised" if not args.output else ""))


if __name__ == "__main__":
    main()
