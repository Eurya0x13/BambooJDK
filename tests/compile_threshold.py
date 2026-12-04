#!/usr/bin/env python3
"""Exercise Java 17's patched threshold conversion with overflow sanitization."""
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path("src/hotspot/share/compiler/compilerDefinitions.cpp")


def main():
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        with tarfile.open(sys.argv[1], "r:gz") as archive:
            for member in archive:
                if member.isfile() and Path(*Path(member.name).parts[1:]) == SOURCE:
                    target = root / SOURCE
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(archive.extractfile(member).read())
                    break
            else:
                raise ValueError("HotSpot compiler source missing from archive")
        subprocess.run(["git", "init", "-q", root], check=True)
        subprocess.run(["git", "-C", root, "apply", "--include=" + str(SOURCE),
                        ROOT / "patches/platform-17.patch"], check=True)
        source = target.read_text()
        start = source.index("intx CompilerConfig::scaled_compile_threshold(intx threshold, double scale) {")
        end = source.index("\n// Returns freq_log", start)
        (root / "threshold_under_test.inc").write_text(source[start:end])
        executable = root / "threshold-check"
        subprocess.run(["clang++", "-std=c++11", "-O2", "-fsanitize=undefined,float-cast-overflow",
                        "-fno-sanitize-recover=all", "-Werror=implicit-const-int-float-conversion",
                        "-I", str(root), ROOT / "tests/CompileThresholdCheck.cpp", "-o", executable], check=True)
        subprocess.run([executable], check=True)


if __name__ == "__main__":
    main()
