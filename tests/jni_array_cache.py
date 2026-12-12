#!/usr/bin/env python3
"""Run the Android AArch64 HotSpot array cache and loader lifecycle on a host."""
import argparse
from pathlib import Path
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
JNI = Path("src/hotspot/share/prims/jni.cpp")
LOADER = Path("src/hotspot/os/linux/bambooGuestLoader_linux.cpp")


def section(text, first, after):
    start = text.index(first)
    return text[start:text.index(after, start)]


def prepare(work, archive):
    with tarfile.open(archive, "r:gz") as source:
        for entry in source:
            if entry.isfile() and Path(*Path(entry.name).parts[1:]) == JNI:
                (work / JNI).parent.mkdir(parents=True)
                (work / JNI).write_bytes(source.extractfile(entry).read())
                break
        else:
            raise ValueError(f"Missing {JNI} in {archive}")

    subprocess.run(["git", "init", "-q", work], check=True)
    for patch in ("port-21.patch", "platform-21.patch"):
        subprocess.run(["git", "-C", work, "apply", "--allow-empty",
                        f"--include={JNI}", f"--include={LOADER}",
                        ROOT / "patches" / patch], check=True)
    jni = (work / JNI).read_text()
    loader = (work / LOADER).read_text()
    start = jni.rindex("#if defined(__ANDROID__)", 0, jni.index("namespace BambooArrayCache"))
    (work / "pool.inc").write_text(jni[start:jni.index("#define DEFINE_GETSCALARARRAYELEMENTS", start)])
    macros = [section(jni, f"#define DEFINE_{op}SCALARARRAYELEMENTS", "\nJNI_END") + "\nJNI_END\n"
              for op in ("GET", "RELEASE")]
    (work / "macros.inc").write_text("".join(macros))
    (work / "loader.inc").write_text(
        section(loader, "static pthread_mutex_t loader_lock", "static unsigned int readers;") +
        "static unsigned int readers;\n" +
        section(loader, "JNIEXPORT jint JNICALL JVM_BambooStartLoaderV1", "static void rollback("))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="OpenJDK 21 source tar.gz")
    parser.add_argument("--arm64", action="store_true", help="also cross-compile and run with qemu-aarch64")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        prepare(work, args.archive)
        sources = ["-std=c++17", "-O2", "-pthread", "-I", work, ROOT / "tests/JniArrayCacheCheck.cpp"]
        commands = [(["clang++", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"], [])]
        if args.arm64:
            commands.append((["aarch64-linux-gnu-g++", "-static"], ["qemu-aarch64"]))
        for compiler, runner in commands:
            exe = work / "array-cache"
            subprocess.run([*compiler, *sources, "-o", exe], check=True)
            for mode in ([], ["stop-during-allocation"]):
                subprocess.run([*runner, exe, *mode], timeout=90, check=True)


if __name__ == "__main__":
    main()
