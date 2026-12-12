#!/usr/bin/env python3
"""Run the patched OpenJDK 21 AArch64 copy routines under QEMU."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path("src/hotspot/os_cpu/linux_aarch64/os_linux_aarch64.cpp")


def prepare(work, archive):
    target = work / SOURCE
    with tarfile.open(archive, "r:gz") as source:
        for entry in source:
            if entry.isfile() and Path(*Path(entry.name).parts[1:]) == SOURCE:
                target.parent.mkdir(parents=True)
                target.write_bytes(source.extractfile(entry).read())
                break
        else:
            raise ValueError(f"Missing {SOURCE} in {archive}")
    subprocess.run(["git", "init", "-q", work], check=True)
    for patch in ("port-21.patch", "platform-21.patch"):
        subprocess.run(["git", "-C", work, "apply", "--allow-empty", f"--include={SOURCE}",
                        ROOT / "patches" / patch], check=True)

    # Compile the actual template and its C wrappers in a separate translation
    # unit so the test driver cannot inline or specialize the copy operations.
    text = target.read_text()
    helper = text.rindex("#if defined(__ANDROID__)", 0, text.index("void bamboo_conjoint_atomic"))
    wrappers = text.rindex("#if defined(__ANDROID__)", 0, text.index("void _Copy_conjoint_jshorts_atomic"))
    source = work / "copy.cpp"
    source.write_text(
        "#include <cstddef>\n#include <cstdint>\n"
        "#define __ANDROID__ 1\n#define ALWAYSINLINE inline __attribute__((always_inline))\n"
        "using jshort = int16_t; using jint = int32_t; using jlong = int64_t;\n" +
        text[helper:text.index('extern "C"', helper)] +
        'extern "C" {\n' + text[wrappers:text.index("void _Copy_arrayof_conjoint_bytes", wrappers)] +
        "}\n")
    return source


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="OpenJDK 21 source tar.gz")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        source = prepare(work, args.archive)
        exe = work / "test"
        subprocess.run(["aarch64-linux-gnu-g++", "-std=c++14", "-O3", "-pthread", "-static",
                        source, ROOT / "tests/AtomicCopyCheck.cpp", "-o", exe], check=True)
        for cpu in ("cortex-a53", "max"):
            print(f"Testing ARM64 copies on {cpu}", flush=True)
            subprocess.run(["qemu-aarch64", "-cpu", cpu, exe], check=True, timeout=240)


if __name__ == "__main__":
    main()
