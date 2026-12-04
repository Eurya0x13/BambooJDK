#!/usr/bin/env python3
"""Test HotSpot's Android error-command subprocess implementation."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("major", choices=("8", "17", "21", "25"))
parser.add_argument("archive", type=Path)
parser.add_argument("--compiler", default="clang++")
parser.add_argument("--compiler-arg", action="append", default=[])
parser.add_argument("--output", type=Path, help="compile for a device without executing")
args = parser.parse_args()
source_path = Path("hotspot/src/os/linux/vm/os_linux.cpp" if args.major == "8" else
                   "src/hotspot/os/posix/os_posix.cpp")
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    with tarfile.open(args.archive, "r:gz") as archive:
        member = next(m for m in archive if m.isfile() and Path(*Path(m.name).parts[1:]) == source_path)
        target = root / source_path
        target.parent.mkdir(parents=True)
        target.write_bytes(archive.extractfile(member).read())
    subprocess.run(["git", "init", "-q", root], check=True)
    subprocess.run(["git", "-C", root, "apply", "--include=" + str(source_path),
                    ROOT / "patches" / f"platform-{args.major}.patch"], check=True)
    source = target.read_text()
    start = source.index("int os::fork_and_exec(")
    end = source.index("\n}\n", start) + 3
    (root / "fork_exec_under_test.inc").write_text(source[start:end])
    exe = args.output.resolve() if args.output else root / "fork-exec"
    flags = [] if args.output else ["-DBAMBOO_HOST_TEST"]
    subprocess.run([args.compiler, *args.compiler_arg, "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    "-DMAJOR=" + args.major, *flags, "-I", root,
                    ROOT / "tests/ForkExecCheck.cpp", "-o", exe], check=True)
    if not args.output:
        subprocess.run([exe], check=True)
    print(f"PASS Java {args.major} Android error-command probe built" + (" and exercised" if not args.output else ""))
