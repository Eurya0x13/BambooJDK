#!/usr/bin/env python3
"""Build libnet against a pinned Android JRE and replace that member in a full runtime archive."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PINS = json.loads((ROOT / "runtimes.json").read_text())
EXPORTS = ["--add-exports=jdk.compiler/com.sun.tools.javac." + p + "=ALL-UNNAMED"
           for p in ("api", "code", "jvm", "util")]


def command(*args, **kwargs):
    return subprocess.run(args, check=True, **kwargs)


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def fetch(url, path, sha):
    if path.exists() and digest(path) == sha:
        return
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as tmp:
        temp = Path(tmp.name)
    try:
        command("curl", "--fail", "--location", "--retry", "3", "--output", temp, url)
        if digest(temp) != sha:
            raise ValueError(f"SHA-256 mismatch for {url}")
        os.replace(temp, path)
    finally:
        temp.unlink(missing_ok=True)


def layout(major):
    if major == "8":
        return (["jdk/src/share/native/java/net", "jdk/src/solaris/native/java/net",
                 *["jdk/src/solaris/native/sun/net" + s for s in ("", "/dns", "/sdp", "/spi")]],
                ["jdk/src/share/native/common", "jdk/src/solaris/native/common",
                 "jdk/src/share/javavm/export", "jdk/src/solaris/javavm/export",
                 "jdk/src/share/native/java/io", "jdk/src/solaris/native/java/io"])
    return (["src/java.base/" + osname + "/native/libnet" for osname in ("share", "unix", "linux")],
            ["src/java.base/" + osname + "/native/" + folder
             for osname in ("share", "unix", "linux") for folder in ("include", "libjava")]
            + ["src/hotspot/share/include", "src/hotspot/os/posix/include"])


def extract_sources(archive, output, paths):
    # Only regular source/header files in OpenJDK's libnet and its header directories.
    wanted = set(paths)
    with tarfile.open(archive, "r|gz") as tar:
        for member in tar:
            path = Path(*Path(member.name).parts[1:])
            if not member.isfile() or path.parent.as_posix() not in wanted or (path.suffix not in (".c", ".h") and path.name != "classfile_constants.h.template"):
                continue
            dest = output / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            with dest.open("wb") as out:
                shutil.copyfileobj(tar.extractfile(member), out)


def symbols(nm, path):
    result = command(nm, "-D", "--defined-only", "--format=posix", path, capture_output=True, text=True)
    return {line.split()[0] for line in result.stdout.splitlines()
            if line.split()[1] not in ("A", "a")}


def build(major, work, source, runtime, ndk, java):
    source_dirs, include_dirs = layout(major)
    src = work / "src"
    extract_sources(source, src, source_dirs + include_dirs)
    base = work / "base"
    with tarfile.open(runtime, "r:xz") as tar:
        tar.extractall(base, filter="data")
    lib = base / ("lib/aarch64" if major == "8" else "lib")
    sources = [p for d in source_dirs for p in sorted((src / d).glob("*.c"))
               if p.name != "bsd_close.c"]
    netdir = next(p.parent for p in sources if p.name == "NetworkInterface.c")
    command("patch", "--fuzz=0", "-p1", "-i", ROOT / "patches" / (major + ".patch"), cwd=netdir)
    inc = work / "generated"
    inc.mkdir()
    if major != "8":
        template = (src / "src/java.base/share/native/include/classfile_constants.h.template").read_text()
        (inc / "classfile_constants.h").write_text(template.replace("@@VERSION_CLASSFILE_MAJOR@@", str(int(major) + 44))
                                                  .replace("@@VERSION_CLASSFILE_MINOR@@", "0"))
    inputs = sources + [p for d in source_dirs for p in (src / d).glob("*.h")]
    classes = set()
    for path in inputs:
        classes.update(re.findall(r'^\s*#\s*include\s+"((?:java|sun|jdk)_[\w]+)\.h"', path.read_text(), re.M))
    classes -= {"jdk_util"}
    command(java / "javac", *EXPORTS, "-d", inc, ROOT / "tools/JniHeaders.java")
    command(java / "java", *EXPORTS, "-cp", inc, "JniHeaders", base, inc, *sorted(classes))
    tools = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin"
    cc = tools / "aarch64-linux-android29-clang"
    includes = [src / d for d in source_dirs + include_dirs] + [ROOT / "src", inc]
    flags = ["-O2", "-fPIC", "-D_GNU_SOURCE", "-DLINUX", "-D_LP64=1", "-DARCHPROPNAME=\"aarch64\"",
             "-DMACRO_MEMSYS_OPS", "-include", "netinet/in.h"]
    objects = [work / (p.stem + ".o") for p in sources]
    def compile_one(pair):
        p, obj = pair
        command(cc, *flags, *["-I" + str(d) for d in includes], "-c", p, "-o", obj)
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(compile_one, zip(sources, objects)))
    original = lib / "libnet.so"
    nm = tools / "llvm-nm"
    exports = symbols(nm, original)
    version_script = work / "exports.map"
    version_script.write_text("{ global:\n" + "".join("  " + s + ";\n" for s in sorted(exports)) + "local: *; };\n")
    so = work / "libnet.so"
    command(cc, "-shared", "-Wl,-soname,libnet.so,-z,defs,-z,max-page-size=16384",
            "-Wl,--version-script=" + str(version_script), "-o", so, *objects, "-L" + str(lib),
            "-L" + str(lib / "server"), "-lc", "-ljava", "-ljvm", "-ldl")
    if symbols(nm, so) != exports:
        raise ValueError(f"libnet ABI changed: missing={exports - symbols(nm, so)} extra={symbols(nm, so) - exports}")
    command(tools / "llvm-strip", "--strip-unneeded", so)
    return so, original.relative_to(base)


def package(runtime, so, member_path, output):
    count = 0
    with tarfile.open(runtime, "r|xz") as src, tarfile.open(output, "w:xz", preset=3) as dest:
        for member in src:
            if Path(member.name) == member_path and member.isfile():
                member.size = so.stat().st_size
                with so.open("rb") as stream:
                    dest.addfile(member, stream)
                count += 1
            else:
                dest.addfile(member, src.extractfile(member) if member.isfile() else None)
    if count != 1:
        raise ValueError(f"Expected one {member_path}, replaced {count}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("major", choices=PINS)
    parser.add_argument("--cache", type=Path, default=ROOT / ".build/cache")
    parser.add_argument("--out", type=Path, default=ROOT / "dist")
    args = parser.parse_args()
    cache = args.cache.resolve()
    out = args.out.resolve()
    cache.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    v = args.major
    pins = PINS[v]
    source = cache / f"jdk{v}.tar.gz"
    runtime = cache / f"jre{v}-android-arm64.tar.xz"
    fetch(f"https://codeload.github.com/openjdk/jdk{v}u/tar.gz/{pins['openjdk'][:12]}", source, pins["source_sha256"])
    fetch(f"https://github.com/AngelAuraMC/angelauramc-openjdk-build/releases/download/download_jre{v}/{runtime.name}", runtime, pins["aamc_sha256"])
    with tempfile.TemporaryDirectory(dir=out, prefix=f".jdk{v}-") as temp:
        work = Path(temp)
        so, rel = build(v, work, source, runtime, Path(os.environ["ANDROID_NDK_HOME"]).resolve(),
                        Path(os.environ["JAVA_HOME"]).resolve() / "bin")
        result = work / runtime.name
        package(runtime, so, rel, result)
        print(digest(result), result.name, flush=True)
        os.replace(result, out / result.name)


if __name__ == "__main__":
    main()
