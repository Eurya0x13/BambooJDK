#!/usr/bin/env python3
"""Build the Android native libraries and package them in the matching ARM64 runtime."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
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


# Match the NativeLibrary.load signature in the pinned update, including
# the three-boolean backport in 17u.
GUEST_FAMILY = {"8": 1, "17": 5, "21": 6, "25": 6}


def verify_guest_router(major, libjvm, nm):
    """Verify the linked ARM64 implementation before stripping local symbols."""
    slots = {"8": 233, "17": 234, "21": 235, "25": 236}[major]
    result = command(nm, "--defined-only", "--format=posix", "-S", "-C", libjvm,
                     capture_output=True, text=True)
    tables = {}
    for line in result.stdout.splitlines():
        name, _, address, size = line.rsplit(None, 3)
        if name in ("jni_NativeInterface", "checked_jni_NativeInterface",
                    "bamboo_env_first", "bamboo_env_limit"):
            tables[name] = int(address, 16), int(size, 16)
    for name in ("jni_NativeInterface", "checked_jni_NativeInterface"):
        if tables.get(name, (0, 0))[1] != slots * 8:
            raise ValueError(f"{libjvm} expected {slots} pointers in {name}")
    # Four reserved entries have no stub. Each callable slot gets BTI, MOV and B.
    if ("bamboo_env_first" not in tables or "bamboo_env_limit" not in tables or
            tables["bamboo_env_limit"][0] - tables["bamboo_env_first"][0] != (slots - 4) * 12):
        raise ValueError(f"{libjvm} JNI router and function table disagree")
    for entry in ("bamboo_select_interpreter_target", "bamboo_emit_interpreter_entry",
                  "bamboo_start_array_cache", "bamboo_stop_array_cache"):
        if not any(line.startswith(entry + "(") for line in result.stdout.splitlines()):
            raise ValueError(f"{libjvm} missing {entry}")


def guest_profile(major, arch, replacements, ndk):
    """Describe the exact runtime images for an embedder's integration tests."""
    nm = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm"
    profile = {"abi": "arm64-v8a" if arch == "aarch64" else arch,
               "major": int(major), "family": GUEST_FAMILY[major], "guest_loader": 1}
    java_arch = "amd64" if arch == "x86_64" else arch
    lib = f"lib/{java_arch}" if major == "8" else "lib"
    for key, rel, symbol in (
            ("libjava", f"{lib}/libjava.so", "BambooJDK_ExchangeGuestLoaderV1"),
            ("libjvm", f"{lib}/server/libjvm.so", "JVM_BambooNativeSignature"),
            ("classes", "lib/rt.jar" if major == "8" else "lib/modules", None)):
        file = replacements[Path(rel)]
        if symbol:
            required = {symbol}
            if key == "libjava" and arch == "aarch64":
                required.update({"BambooJDK_StartGuestV1", "BambooJDK_StopGuestV1",
                                 "BambooJDK_ArmGuestExitV1"})
                image = file.read_bytes()
                if b"gw_jni_get_guest_stubs_v2\0" not in image:
                    raise ValueError(f"{rel} missing Guest TLS negotiation")
                if b"BambooGuestOwner\0" not in image:
                    raise ValueError(f"{rel} missing Guest lifecycle owner")
                if b"gw_host_runtime_detach_v1\0" not in image:
                    raise ValueError(f"{rel} missing Guest detach negotiation")
                profile["guest_runtime"] = 1
                if b"gw_jni_get_guest_stubs_v3\0" not in image:
                    raise ValueError(f"{rel} missing Guest inline negotiation")
                if b"gw_jni_set_env_router_v1\0" not in image:
                    raise ValueError(f"{rel} missing Guest JNIEnv negotiation")
                for capability, marker in (
                    ("guest_inline_v5", b"gw_jni_get_guest_stubs_v5\0"),
                    ("guest_peer_router", b"gw_jni_set_peer_router_v1\0"),
                    ("guest_slot_router", b"gw_jni_set_slot_router_v1\0"),
                    ("guest_array_cache", b"gw_jni_set_array_router_v1\0"),
                    ("guest_process_init", b"java/lang/UNIXProcess\0" if major == "8"
                     else b"java/lang/ProcessImpl\0"),
                ):
                    if marker not in image:
                        raise ValueError(f"{rel} missing {capability}")
                    profile[capability] = 1
                profile["guest_tls"] = 1
                profile["guest_owner"] = 1
            if key == "libjvm" and arch == "aarch64":
                required.update({"JVM_BambooExchangeGuestStubsV1", "JVM_BambooGuestWrapperCountV1",
                                 "JVM_BambooSetGuestDetachV1", "JVM_BambooSetGuestExitV1",
                                 "JVM_BambooStartLoaderV1", "JVM_BambooStopLoaderV1",
                                 "JVM_BambooGuestLoaderStateV1", "JVM_BambooExchangeGuestLoaderV1",
                                 "JVM_BambooLoadGuestV1", "JVM_BambooFindGuestV1",
                                 "JVM_BambooUnloadGuestV1"})
                required.add("JVM_BambooGuestInlineCountV1")
                profile["guest_inline"] = 1
                profile["guest_interpreter"] = 1
                required.update({"JVM_BambooChangeEnvRouterV1", "JVM_BambooChangePeerRouterV1",
                                 "JVM_BambooChangeSlotRouterV1", "JVM_BambooChangeArrayRouterV1"})
                profile["guest_env_router"] = 1
                profile["guest_stubs"] = 1
                profile["guest_detach"] = 1
                profile["guest_exit"] = 1
                profile["guest_hotspot_loader"] = 1
            missing = required - {s.split("@")[0] for s in symbols(nm, file)}
            if missing:
                raise ValueError(f"{rel} missing exports {sorted(missing)}")
        profile[key] = digest(file)
    return profile


def build(major, arch, work, source, runtime, ndk, java):
    source_dirs, include_dirs = layout(major)
    src = work / "src"
    extract_sources(source, src, source_dirs + include_dirs)
    # Apply these platform patches directly to the pristine libnet sources.
    # The full JDK build applies the same files in its separate source tree.
    platform_net = {
        "8": ["jdk/src/solaris/native/java/net/Inet4AddressImpl.c",
              "jdk/src/solaris/native/java/net/Inet6AddressImpl.c",
              "jdk/src/solaris/native/sun/net/spi/DefaultProxySelector.c",
              "jdk/src/share/native/common/jni_util.h", "jdk/src/share/native/java/net/net_util.c",
              "jdk/src/solaris/native/java/net/net_util_md.c"],
        "17": ["src/java.base/unix/native/libnet/DefaultProxySelector.c",
               "src/java.base/unix/native/libnet/net_util_md.c"],
        "21": ["src/java.base/unix/native/libnet/DefaultProxySelector.c",
               "src/java.base/unix/native/libnet/net_util_md.c"],
    }
    if major in platform_net:
        command("git", "init", "-q", src)
        command("git", "-C", src, "apply", *["--include=" + path for path in platform_net[major]],
                ROOT / "patches" / ("platform-" + major + ".patch"))
    base = work / "base"
    with tarfile.open(runtime, "r:xz") as tar:
        tar.extractall(base, filter="data")
    java_arch = "amd64" if arch == "x86_64" else arch
    lib = base / (f"lib/{java_arch}" if major == "8" else "lib")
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
    cc = tools / f"{arch}-linux-android29-clang"
    includes = [src / d for d in source_dirs + include_dirs] + [ROOT / "src", inc]
    flags = ["-O2", "-fPIC", "-D_GNU_SOURCE", "-DLINUX", "-D_LP64=1", f'-DARCHPROPNAME="{java_arch}"',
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
            "-Wl,-rpath,$ORIGIN:$ORIGIN/server,--enable-new-dtags",
            "-Wl,--version-script=" + str(version_script), "-o", so, *objects, "-L" + str(lib),
            "-L" + str(lib / "server"), "-lc", "-ljava", "-ljvm", "-ldl")
    if symbols(nm, so) != exports:
        raise ValueError(f"libnet ABI changed: missing={exports - symbols(nm, so)} extra={symbols(nm, so) - exports}")
    command(tools / "llvm-strip", "--strip-unneeded", so)
    return so, original.relative_to(base)


def load_alignment(path, arch="aarch64"):
    """Return the usable ELF segment alignment (including GNU RELRO), or None for data."""
    with path.open("rb") as f:
        header = f.read(64)
        if header[:4] != b"\x7fELF":
            return None
        if header[4:6] != b"\x02\x01" or struct.unpack_from("<H", header, 18)[0] != {"aarch64": 183, "x86_64": 62}[arch]:
            raise ValueError(f"Unexpected ELF architecture: {path}")
        offset, = struct.unpack_from("<Q", header, 32)
        size, count = struct.unpack_from("<HH", header, 54)
        alignments = []
        writable = []
        relro_ends = []
        for i in range(count):
            f.seek(offset + i * size)
            kind, flags, file_offset, address, _, _, mem_size, align = struct.unpack("<IIQQQQQQ", f.read(56))
            if kind == 1:
                if not align or align & (align - 1) or (address - file_offset) % align:
                    raise ValueError(f"Invalid ELF load segment: {path}")
                alignments.append(align)
                if flags & 2:
                    writable.append((address, address + mem_size))
            elif kind == 0x6474e552:  # PT_GNU_RELRO
                relro_ends.append(address + mem_size)
        if not alignments:
            raise ValueError(f"ELF has no load segments: {path}")
        # Bionic rounds RELRO protection up to a whole page. GNU ld may use
        # 64 KiB PT_LOAD alignment but place writable data after a 4 KiB boundary.
        for end in relro_ends:
            if any(start <= end < limit for start, limit in writable):
                alignments.append(end & -end)
        return min(alignments)


def native_members(major, arch, base, jdk, freetype, net, net_path, work, strip, ndk):
    replacements = {net_path: net}
    if major == "25" and arch == "x86_64":
        # The pinned x86_64 archive contains an ARM64 headless XAWT stub.
        stub = work / "libawt_xawt.so"
        cc = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin/x86_64-linux-android29-clang"
        command(cc, "-shared", "-fPIC", "-Wl,-soname,libawt_xawt.so,-z,defs,-z,max-page-size=16384",
                "-o", stub, ROOT / "src/android_xawt_stub.c")
        if symbols(ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm", stub) != symbols(ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm", base / "lib/libawt_xawt.so"):
            raise ValueError("Java 25 XAWT stub exports changed")
        replacements[Path("lib/libawt_xawt.so")] = stub
        # Clang builds omit libsimdsort. The pinned image ships an empty stub.
        simd = work / "libsimdsort.so"
        command(cc, "-shared", "-fPIC", "-Wl,-soname,libsimdsort.so,-z,max-page-size=16384",
                "-x", "c", "/dev/null", "-o", simd)
        if symbols(ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm", simd) != symbols(ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm", base / "lib/libsimdsort.so"):
            raise ValueError("Java 25 SIMD stub exports changed")
        replacements[Path("lib/libsimdsort.so")] = simd
    # These libraries contain platform fixes even if a baseline is already aligned.
    rebuilt = {"libjava.so", "libjvm.so", "libawt.so", "libjpeg.so", "libjavajpeg.so", "libj2gss.so"}
    if major == "8":
        rebuilt.update(("libnio.so", "libmanagement.so", "libfontmanager.so", "libjli.so", "libjdwp.so"))
    else:
        rebuilt.add("libmanagement_ext.so")
    if major == "25":
        rebuilt.add("libfontmanager.so")
    for original in sorted(base.rglob("*")):
        if original.is_symlink() or not original.is_file():
            continue
        rel = original.relative_to(base)
        if rel in replacements:
            continue
        align = load_alignment(original, arch)
        if align is None:
            continue
        # Retain compatible baseline members, including the Java 25 XAWT stub.
        if align >= 16384 and original.name not in rebuilt:
            continue
        candidate = freetype if original.name == "libfreetype.so" else jdk / rel
        if not candidate.is_file():
            raise ValueError(f"Missing rebuilt runtime member: {rel}")
        if arch == "aarch64" and original.name == "libjvm.so":
            verify_guest_router(major, candidate, strip.with_name("llvm-nm"))
        dest = work / "native" / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        command(strip, "--strip-unneeded", "-o", dest, candidate)
        replacements[rel] = dest
    for rel, path in replacements.items():
        if (load_alignment(path, arch) or 0) < 16384:
            raise ValueError(f"Runtime member is not 16 KiB compatible: {rel}")
    return replacements


def class_library(major, work, jdk, java):
    # Keep the pinned class library. Only copy classes emitted for the changed sources.
    selected = {
        "java.base": ["sun/net/dns/AndroidDns", "sun/nio/fs/LinuxFileSystem"],
        "java.desktop": ["sun/font/AndroidFontFallback", "sun/font/CompositeFont"],
        # Packet and Tcp are top-level classes defined in DnsClient.java.
        "jdk.naming.dns": ["com/sun/jndi/dns/" + name for name in (
            "DnsClient", "DnsContextFactory", "Packet", "Tcp")],
    }
    classes = work / "classes"
    for module, names in selected.items():
        compiled = jdk / "classes" if major == "8" else jdk / "modules" / module
        staging = classes if major == "8" else classes / module
        for name in names:
            outer = compiled / (name + ".class")
            dest = staging / Path(name).parent
            dest.mkdir(parents=True, exist_ok=True)
            for file in [outer, *outer.parent.glob(outer.stem + "$*.class")]:
                shutil.copyfile(file, dest / file.name)

    if major == "8":
        rel = Path("lib/rt.jar")
        output = work / rel.name
        shutil.copyfile(work / "base" / rel, output)
        command(java / "jar", "uf", output, "-C", classes, ".")
    else:
        rel = Path("lib/modules")
        output = work / rel.name
        command(java / "java", "--add-modules=jdk.jlink",
                "--add-exports=java.base/jdk.internal.jimage=ALL-UNNAMED",
                "--add-exports=jdk.jlink/jdk.tools.jlink.internal=ALL-UNNAMED",
                ROOT / "tools/PatchModules.java", work / "base" / rel, classes, output)
    return rel, output


def build_dns_library(work, ndk, arch):
    cc = ndk / f"toolchains/llvm/prebuilt/linux-x86_64/bin/{arch}-linux-android29-clang"
    output = work / "libbamboodns.so"
    command(cc, "-O2", "-shared", "-fPIC", f"-Wl,-soname,{output.name},-z,defs,-z,max-page-size=16384",
            "-o", output, ROOT / "src/android_dns.c", "-landroid")
    if (load_alignment(output, arch) or 0) < 16384:
        raise ValueError("libbamboodns.so is not 16 KiB compatible")
    return output


def package(runtime, replacements, output, additions=None):
    pending = replacements.copy()
    additions = additions or {}
    with tarfile.open(runtime, "r|xz") as src, tarfile.open(output, "w:xz", preset=3) as dest:
        for member in src:
            rel = Path(member.name)
            if rel in additions:
                raise ValueError(f"New member already exists in runtime: {rel}")
            if rel in replacements and member.isfile():
                path = pending.pop(rel)
                member.size = path.stat().st_size
                with path.open("rb") as stream:
                    dest.addfile(member, stream)
            else:
                dest.addfile(member, src.extractfile(member) if member.isfile() else None)
        for rel, path in additions.items():
            member = tarfile.TarInfo(rel.as_posix())
            member.size = path.stat().st_size
            member.mode = 0o644
            with path.open("rb") as stream:
                dest.addfile(member, stream)
    if pending:
        raise ValueError(f"Archive is missing rebuilt members: {list(pending)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("major", choices=PINS)
    parser.add_argument("--arch", choices=("aarch64", "x86_64"), default="aarch64")
    parser.add_argument("--cache", type=Path, default=ROOT / ".build/cache")
    parser.add_argument("--out", type=Path, default=ROOT / "dist")
    args = parser.parse_args()
    cache = args.cache.resolve()
    out = args.out.resolve()
    cache.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    v = args.major
    pins = PINS[v]
    arch = args.arch
    archive_arch = "arm64" if arch == "aarch64" else arch
    source = cache / f"jdk{v}.tar.gz"
    runtime = cache / f"jre{v}-android-{archive_arch}.tar.xz"
    fetch(f"https://codeload.github.com/openjdk/jdk{v}u/tar.gz/{pins['openjdk'][:12]}", source, pins["source_sha256"])
    fetch(f"https://github.com/AngelAuraMC/angelauramc-openjdk-build/releases/download/download_jre{v}/{runtime.name}", runtime, pins["aamc_sha256" if arch == "aarch64" else "aamc_x86_64_sha256"])
    freetype = cache / "freetype-2.10.0.tar.gz"
    fetch("https://download.savannah.gnu.org/releases/freetype/freetype-2.10.0.tar.gz",
          freetype, "955e17244e9b38adb0c98df66abb50467312e6bb70eac07e49ce6bd1a20e809a")
    with tempfile.TemporaryDirectory(dir=out, prefix=f".jdk{v}-") as temp:
        work = Path(temp)
        ndk = Path(os.environ["ANDROID_NDK_HOME"]).resolve()
        java = Path(os.environ["JAVA_HOME"]).resolve() / "bin"
        so, rel = build(v, arch, work, source, runtime, ndk, java)
        result = work / runtime.name
        command("bash", ROOT / "tools/build-platform.sh", v, work, source, freetype, arch)
        jdk = work / "openjdk/build/bamboo/jdk"
        strip = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
        replacements = native_members(v, arch, work / "base", jdk, work / "ft/lib/libfreetype.so", so, rel, work, strip, ndk)
        class_path, image = class_library(v, work, jdk, java)
        replacements[class_path] = image
        profile = guest_profile(v, arch, replacements, ndk)
        dns = build_dns_library(work, ndk, arch)
        additions = {rel.parent / dns.name: dns, Path("FREETYPE-LICENSE.txt"): work / "freetype/docs/FTL.TXT"}
        if v == "8":
            # libfontmanager.so depends on this soname, which the baseline omits.
            font = work / "libfreetype.so"
            command(strip, "--strip-unneeded", "-o", font, work / "ft/lib/libfreetype.so")
            if (load_alignment(font, arch) or 0) < 16384:
                raise ValueError("Java 8 FreeType is not 16 KiB compatible")
            java_arch = "amd64" if arch == "x86_64" else arch
            additions[Path(f"lib/{java_arch}/libfreetype.so")] = font
        package(runtime, replacements, result, additions)
        print(digest(result), result.name, flush=True)
        os.replace(result, out / result.name)
        metadata = work / f"jre{v}-android-{archive_arch}.guest.json"
        metadata.write_text(json.dumps(profile, indent=2) + "\n")
        os.replace(metadata, out / metadata.name)


if __name__ == "__main__":
    main()
