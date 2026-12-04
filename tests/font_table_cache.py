#!/usr/bin/env python3
"""Exercise the Java 8 native font table cache under memory sanitizers."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DIR = Path("jdk/src/share/native/sun/font")
NAMES = ("FontInstanceAdapter.cpp", "fontscalerdefs.h", "sunFont.c")

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("archive", type=Path)
args = parser.parse_args()
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    wanted = {DIR / name for name in NAMES}
    with tarfile.open(args.archive, "r:gz") as archive:
        for member in archive:
            path = Path(*Path(member.name).parts[1:])
            if member.isfile() and path in wanted:
                target = root / path
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(archive.extractfile(member).read())
                wanted.remove(path)
    if wanted:
        raise ValueError(f"Missing font sources: {wanted}")
    subprocess.run(["git", "init", "-q", root], check=True)
    subprocess.run(["git", "-C", root, "apply", *["--include=" + str(DIR / n) for n in NAMES],
                    ROOT / "patches/platform-8.patch"], check=True)
    types = (root / DIR / NAMES[1]).read_text()
    start = types.index("typedef struct TTLayoutTableCacheEntry")
    end = types.index("} TTLayoutTableCache;", start) + len("} TTLayoutTableCache;")
    (root / "font_cache_types.inc").write_text(types[start:end])
    adapter = (root / DIR / NAMES[0]).read_text()
    start = adapter.index("const void *FontInstanceAdapter::getFontTable(LETag tableTag, size_t &length)")
    end = adapter.index("\nLEGlyphID FontInstanceAdapter::mapCharToGlyph", start)
    (root / "font_cache_adapter.inc").write_text(adapter[start:end])
    disposer = (root / DIR / NAMES[2]).read_text()
    (root / "font_cache_free.inc").write_text(disposer[disposer.index("JNIEXPORT void freeLayoutTableCache"):])
    exe = root / "font-cache-test"
    subprocess.run(["clang++", "-std=c++11", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-I", root,
                    ROOT / "tests/FontTableCacheCheck.cpp", "-o", exe], check=True)
    subprocess.run([exe], check=True)
    print("PASS font table cache ownership, allocation and JNI exception paths")
