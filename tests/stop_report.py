#!/usr/bin/env python3
"""Exercise the ARM64 stop diagnostic's format string and variadic arguments."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path("src/hotspot/os_cpu/linux_aarch64/os_linux_aarch64.cpp")
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("major", choices=("17", "21"))
parser.add_argument("archive", type=Path)
args = parser.parse_args()
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    with tarfile.open(args.archive, "r:gz") as archive:
        member = next(m for m in archive if m.isfile() and Path(*Path(m.name).parts[1:]) == SOURCE)
        target = root / SOURCE
        target.parent.mkdir(parents=True)
        target.write_bytes(archive.extractfile(member).read())
    subprocess.run(["git", "init", "-q", root], check=True)
    subprocess.run(["git", "-C", root, "apply", "--include=" + str(SOURCE),
                    ROOT / "patches" / f"platform-{args.major}.patch"], check=True)
    source = target.read_text()
    start = source.index("ATTRIBUTE_PRINTF(6, 7)\nstatic void report_stop")
    end = source.index("\nbool PosixSignals::pd_hotspot_signal_handler", start)
    (root / "stop_report_under_test.inc").write_text(source[start:end])
    call = next(line for line in source.splitlines() if "report_stop(thread, uc," in line)
    (root / "stop_report_call.inc").write_text(call + "\n")
    exe = root / "stop-report"
    subprocess.run(["clang++", "-std=c++11", "-Wall", "-Wextra", "-Wformat=2", "-Werror=format",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", root,
                    ROOT / "tests/StopReportCheck.cpp", "-o", exe], check=True)
    subprocess.run([exe], check=True)
    print(f"PASS Java {args.major} ARM64 stop diagnostic preserves literal percent signs")
