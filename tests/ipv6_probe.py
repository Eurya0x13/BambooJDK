#!/usr/bin/env python3
"""Exercise the Java 17 Android IPv6 socket probe."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = Path("src/java.base/unix/native/libnet/net_util_md.c")

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("archive", type=Path)
args = parser.parse_args()
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    with tarfile.open(args.archive, "r:gz") as archive:
        member = next(m for m in archive if m.isfile() and Path(*Path(m.name).parts[1:]) == SOURCE)
        target = root / SOURCE
        target.parent.mkdir(parents=True)
        target.write_bytes(archive.extractfile(member).read())
    subprocess.run(["git", "init", "-q", root], check=True)
    subprocess.run(["git", "-C", root, "apply", "--include=" + str(SOURCE),
                    ROOT / "patches/platform-17.patch"], check=True)
    source = target.read_text()
    start = source.index("jint  IPv6_supported()", source.index("#else /* !DONT_ENABLE_IPV6 */"))
    end = source.index("\n#endif /* DONT_ENABLE_IPV6 */", start)
    (root / "ipv6_probe_under_test.inc").write_text(source[start:end])
    executable = root / "ipv6-probe"
    subprocess.run(["clang", "-D__ANDROID__", "-Werror=uninitialized", "-I", root,
                    ROOT / "tests/Ipv6ProbeCheck.c", "-o", executable], check=True)
    subprocess.run([executable], check=True)
    print("PASS Android IPv6 availability probe and descriptor lifetime")
