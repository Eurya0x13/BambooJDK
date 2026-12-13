#!/usr/bin/env python3
"""Run the Android AArch64 HotSpot array cache and loader lifecycle on a host."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def section(text, first, after):
    start = text.index(first)
    return text[start:text.index(after, start)]


def prepare(work, archive, major):
    jni_path = Path("hotspot/src/share/vm/prims/jni.cpp" if major == "8"
                    else "src/hotspot/share/prims/jni.cpp")
    check_path = jni_path.with_name("jniCheck.cpp")
    shared = ROOT / "src/guest"
    wanted = {jni_path, check_path}
    with tarfile.open(archive, "r:gz") as source:
        for entry in source:
            path = Path(*Path(entry.name).parts[1:])
            if entry.isfile() and path in wanted:
                (work / path).parent.mkdir(parents=True, exist_ok=True)
                (work / path).write_bytes(source.extractfile(entry).read())
                wanted.remove(path)
                if not wanted:
                    break
    if wanted:
        raise ValueError(f"Missing {wanted} in {archive}")

    subprocess.run(["git", "init", "-q", work], check=True)
    for patch in (f"port-{major}.patch", f"platform-{major}.patch", f"guest-{major}.patch"):
        subprocess.run(["git", "-C", work, "apply", "--allow-empty",
                        f"--include={jni_path}", f"--include={check_path}",
                        ROOT / "patches" / patch], check=True)
    jni = (work / jni_path).read_text()
    if '#include "bamboo/arrayCache.inc"' not in jni:
        raise ValueError("Missing HotSpot array cache")
    loader = (shared / "loader.inc").read_text()
    (work / "pool.inc").write_text((shared / "arrayCache.inc").read_text())
    macros = [section(jni, f"#define DEFINE_{op}SCALARARRAYELEMENTS", "\nJNI_END") + "\nJNI_END\n"
              for op in ("GET", "RELEASE")]
    (work / "macros.inc").write_text("".join(macros))
    checked = (work / check_path).read_text()
    if major == "8":
        (work / "release.inc").write_text(
            section(checked, "static void* check_wrapped_array_release(", "\n}") + "\n}\n")
    (work / "checked.inc").write_text(
        section(checked, "#define WRAPPER_GetScalarArrayElements", "\nJNI_END") + "\nJNI_END\n")
    (work / "loader.inc").write_text(
        section(loader, "static pthread_mutex_t loader_lock", "static unsigned int readers;") +
        "static unsigned int readers;\n" +
        section(loader, "JNIEXPORT jint JNICALL JVM_BambooStartLoaderV1", "static void rollback("))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="Pinned OpenJDK source tar.gz")
    parser.add_argument("--major", choices=("8", "17", "21", "25"), default="21")
    parser.add_argument("--arm64", action="store_true", help="also cross-compile and run with qemu-aarch64")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        prepare(work, args.archive, args.major)
        sources = [f"-DBAMBOO_JAVA={args.major}", "-std=c++17", "-O2", "-pthread", "-I", work, ROOT / "tests/JniArrayCacheCheck.cpp"]
        commands = [(["clang++", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"], [])]
        if args.arm64:
            commands.append((["aarch64-linux-gnu-g++", "-static"], ["qemu-aarch64"]))
        for compiler, runner in commands:
            exe = work / "array-cache"
            subprocess.run([*compiler, *sources, "-o", exe], check=True)
            for mode in ([], ["stop-during-allocation"], ["guard-oom"]):
                subprocess.run([*runner, exe, *mode], timeout=90, check=True)


if __name__ == "__main__":
    main()
