#!/usr/bin/env python3
"""Exercise the patched JPEG Huffman extension in both configuration modes."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("major", choices=("8", "17", "21", "25"))
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    directory = ("jdk/src/share/native/sun/awt/image/jpeg" if args.major == "8" else
                 "src/java.desktop/share/native/libjavajpeg")
    paths = [Path(directory) / name for name in ("jdhuff.c", "jdphuff.c")]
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
        subprocess.run(["git", "-C", root, "apply", *["--include=" + str(p) for p in paths],
                        ROOT / "patches" / f"platform-{args.major}.patch"], check=True)
        harness = '''
#include <stdio.h>
%s
int main(void) {
    for (int bits = 1; bits <= 15; ++bits) {
        for (int value = 0; value < (1 << bits); ++value) {
            int expected = value < (1 << (bits - 1)) ? value + 1 - (1 << bits) : value;
            int result = HUFF_EXTEND(value, bits);
            if (result != expected) {
                fprintf(stderr, "bits=%%d value=%%d got=%%d expected=%%d\\n", bits, value, result, expected);
                return 1;
            }
        }
    }
    return 0;
}
'''
        for source in paths:
            content = (root / source).read_text()
            start = content.index("#ifdef AVOID_TABLES")
            end_marker = "#endif /* AVOID_TABLES */"
            end = content.index(end_marker, start) + len(end_marker)
            test = root / "huffman.c"
            test.write_text(harness % content[start:end])
            for avoid_tables in (False, True):
                executable = root / "huffman-test"
                command = ["clang", "-std=c11", "-O2", "-Werror=shift-negative-value",
                           "-fsanitize=undefined", "-fno-sanitize-recover=undefined"]
                if avoid_tables:
                    command.append("-DAVOID_TABLES")
                subprocess.run([*command, test, "-o", executable], check=True)
                subprocess.run([executable], check=True)
                print(f"PASS Java {args.major} {source.name} AVOID_TABLES={avoid_tables}")


if __name__ == "__main__":
    main()
