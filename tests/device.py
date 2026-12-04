#!/usr/bin/env python3
"""Test packaged runtimes under the UID of a debuggable BambooLauncher on a real Wi-Fi link."""
import argparse
from contextlib import nullcontext
import gzip
import lzma
import os
from pathlib import Path
import shlex
import shutil
import socket
import subprocess
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--serial", required=True)
    p.add_argument("--arch", choices=("arm64", "x86_64"), default="arm64")
    p.add_argument("--host-ip", help="link-local IPv6 address on the test host (without a zone)")
    p.add_argument("--host-interface")
    p.add_argument("--phone-interface", default="wlan0")
    p.add_argument("--package", default="com.eurya0x13.bamboo.launcher")
    p.add_argument("--dist", type=Path, default=ROOT / "dist")
    p.add_argument("--processor", type=Path, help="stage a local build of BambooLauncher's Java processor")
    p.add_argument("--require-heap-tags", action="store_true", help="require tagged native allocations inside HotSpot")
    p.add_argument("--srv-name", help="also resolve a live SRV record using Android's default network")
    p.add_argument("--majors", nargs="+", choices=("8","17","21","25"), default=["8","17","21","25"])
    args = p.parse_args()
    if bool(args.host_ip) != bool(args.host_interface):
        p.error("--host-ip and --host-interface must be supplied together")
    adb = ["adb", "-s", args.serial, "shell", "-T"]
    def app(*argv):
        return [*adb, shlex.join(["run-as", args.package, *map(str, argv)])]
    def read(cmd):
        result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if result.returncode != 0:
            raise RuntimeError(result.stdout)
        return result.stdout.strip()
    def echo(server):
        while True:
            try:
                conn, _ = server.accept()
            except OSError:
                return
            with conn:
                conn.settimeout(5)
                try:
                    conn.sendall(conn.recv(1))
                except OSError:
                    pass
    apk = read([*adb, shlex.join(["pm", "path", args.package])]).splitlines()[0].removeprefix("package:")
    libs = str(Path(apk).parent / "lib" / args.arch)
    listener = socket.socket(socket.AF_INET6) if args.host_ip else nullcontext()
    with tempfile.TemporaryDirectory() as tmp, listener as server:
        if args.host_ip:
            server.bind((args.host_ip, 0, 0, socket.if_nametoindex(args.host_interface)))
            server.listen()
            threading.Thread(target=echo, args=(server,), daemon=True).start()
        zone = read([*adb, "getprop persist.sys.timezone"])
        locale = read([*adb, "getprop persist.sys.locale"]) or read([*adb, "getprop ro.product.locale"])
        clock = Path(tmp) / "libcheckclock.so"
        target = "aarch64" if args.arch == "arm64" else "x86_64"
        compiler = Path(os.environ["ANDROID_NDK_HOME"]) / f"toolchains/llvm/prebuilt/linux-x86_64/bin/{target}-linux-android29-clang"
        subprocess.run([compiler, "-shared", "-fPIC", "-Wl,-z,max-page-size=16384", ROOT/"tests/clock.c", "-o", clock], check=True)
        java = Path(os.environ["JAVA_HOME"]) / "bin"
        classes = Path(tmp) / "classes"
        classes.mkdir()
        sources = ["AndroidCheck", "NetworkCheck", "NioInterruptCheck", "DirectoryCheck", "FontCheck", "DnsCheck", "JpegCheck",
                   "Inet6InjectedCheck", "AwtLoadFailureCheck", "DirectoryErrorCheck", "OpenFilesCheck", "ProxyCheck",
                   "LauncherExitCheck", "ImagingCheck", "FontLayoutCacheCheck"]
        subprocess.run([java/"javac", "--release", "8", "-d", classes,
                        *[ROOT/"tests"/(name+".java") for name in sources]], check=True)
        jar = Path(tmp) / "test.jar"
        subprocess.run([java/"jar", "cf", jar, "-C", classes, "."], check=True)
        shim = Path(tmp) / "libreachability-test.so"
        awt_shim = Path(tmp) / "libawt-load-test.so"
        directory_shim = Path(tmp) / "libdirectory-read-test.so"
        proxy_mock = Path(tmp) / "libgio-2.0.so"
        launcher_shim = Path(tmp) / "liblauncher-thread-test.so"
        subprocess.run([compiler, "-shared", "-fPIC", "-Wl,-z,max-page-size=16384",
                        ROOT/"tests/awt_load_shim.c", "-ldl", "-o", awt_shim], check=True)
        if "8" in args.majors:
            subprocess.run([compiler, "-shared", "-fPIC", "-Wl,-z,max-page-size=16384",
                            ROOT/"tests/reachability_shim.c", "-ldl", "-o", shim], check=True)
            subprocess.run([compiler, "-shared", "-fPIC", "-Wl,-z,max-page-size=16384",
                            ROOT/"tests/directory_read_shim.c", "-ldl", "-o", directory_shim], check=True)
            subprocess.run([compiler, "-shared", "-fPIC", "-Wl,-z,max-page-size=16384",
                            ROOT/"tests/launcher_thread_shim.c", "-ldl", "-o", launcher_shim], check=True)
        if any(v in args.majors for v in ("8", "17", "21")):
            subprocess.run([compiler, "-shared", "-fPIC", "-Wl,-z,max-page-size=16384",
                            "-Wl,-soname,libgio-2.0.so", ROOT/"tests/mock_gio.c", "-o", proxy_mock], check=True)
        stage = read(app("mktemp", "-d", "cache/bamboojdk.XXXXXXXX"))
        stage = read(app("realpath",stage))
        try:
            subprocess.run(app("touch", stage+"/.lock"),check=True)
            jar_dest = stage+"/test.jar"
            processor = libs + "/libbamboo_java_processor.so"
            files = [jar, clock, awt_shim]
            if "8" in args.majors:
                files.extend((shim, directory_shim, launcher_shim))
            if any(v in args.majors for v in ("8", "17", "21")):
                files.append(proxy_mock)
            if args.processor:
                files.append(args.processor)
                processor = stage + "/" + args.processor.name
            for local in files:
                with local.open("rb") as f:
                    subprocess.run(app("sh", "-c", "cat > " + shlex.quote(stage + "/" + local.name)), stdin=f, check=True)
            for v in args.majors:
                home = stage + "/java-" + v
                subprocess.run(app("mkdir",home),check=True)
                with lzma.open(args.dist/f"jre{v}-android-{args.arch}.tar.xz","rb") as archive:
                    with subprocess.Popen(app("tar","xzf","-","-C",home), stdin=subprocess.PIPE) as proc:
                        with gzip.GzipFile(fileobj=proc.stdin,mode="wb",compresslevel=1) as gz:
                            shutil.copyfileobj(archive,gz,1024*1024)
                        proc.stdin.close()
                        if proc.wait():
                            raise RuntimeError("Could not stage Java "+v)
                probes = [("AndroidCheck", stage+"/"+clock.name, zone, locale, args.phone_interface,
                           str(args.require_heap_tags).lower()), ("FontCheck",), ("JpegCheck",),
                          ("NioInterruptCheck",), ("DirectoryCheck",),
                          ("DnsCheck", args.srv_name) if args.srv_name else ("DnsCheck",)]
                if v == "8":
                    probes.extend((("OpenFilesCheck",), ("ImagingCheck",), ("FontLayoutCacheCheck",)))
                if args.host_ip:
                    probes.append(("NetworkCheck", args.phone_interface, args.host_ip, str(server.getsockname()[1])))
                else:
                    probes.append(("NetworkCheck", args.phone_interface))
                for probe in probes:
                    # The installed processor is an APK executable. Only a temporary
                    # test processor needs the linker to run from the app cache.
                    prefix = ["/system/bin/linker64"] if args.processor else []
                    result = read(app("env", "LD_LIBRARY_PATH="+libs, "timeout", "35", *prefix,
                                      processor, home, libs, stage, jar_dest, *probe))
                    if not any(line.startswith("PASS Java ") for line in result.splitlines()):
                        raise RuntimeError("Probe did not complete: "+result)
                    print(result, flush=True)
                if v != "8":
                    result = read(app("env", "LD_LIBRARY_PATH="+libs,
                                      "JAVA_TOOL_OPTIONS=--add-exports=java.desktop/sun.awt.image=ALL-UNNAMED",
                                      "timeout", "35", *prefix, processor, home, libs,
                                      stage, jar_dest, "ImagingCheck"))
                    if result.count("native imaging operation ") != 3:
                        raise RuntimeError("Native imaging probe did not complete: "+result)
                    print(result, flush=True)
                if v == "8":
                    for socket_error, expected in ((0, "true"), (111, "true"), (113, "false")):
                        result = read(app("env", "LD_LIBRARY_PATH="+libs,
                                          "LD_PRELOAD="+stage+"/"+shim.name,
                                          "BAMBOO_TEST_SO_ERROR="+str(socket_error),
                                          "timeout", "35", *prefix, processor, home, libs,
                                          stage, jar_dest, "Inet6InjectedCheck", expected))
                        if (f"TEST injected SO_ERROR={socket_error}" not in result or
                                f"PASS Inet6Address.isReachable={expected}" not in result):
                            raise RuntimeError("IPv6 reachability probe did not complete: "+result)
                        print(result, flush=True)
                    result = read(app("env", "LD_LIBRARY_PATH="+libs,
                                      "LD_PRELOAD="+stage+"/"+directory_shim.name,
                                      "timeout", "35", *prefix, processor, home, libs,
                                      stage, jar_dest, "DirectoryErrorCheck"))
                    if ("TEST injected directory EIO" not in result or
                            "directory read error propagated" not in result):
                        raise RuntimeError("Directory error probe did not complete: "+result)
                    print(result, flush=True)
                    java_arch = "aarch64" if args.arch == "arm64" else "amd64"
                    jli_dir = home+"/lib/"+java_arch
                    launcher_ld = ":".join((jli_dir+"/jli", jli_dir, jli_dir+"/server", libs))
                    launcher = ["/system/bin/linker64", home+"/bin/java"]
                    version = read(app("env", "LD_LIBRARY_PATH="+launcher_ld,
                                       "timeout", "35", *launcher, "-version"))
                    if "version" not in version:
                        raise RuntimeError("Java launcher version probe did not complete: "+version)
                    failure = subprocess.run(app("env", "LD_LIBRARY_PATH="+launcher_ld, "timeout", "35",
                                                 *launcher, "-cp", jar_dest, "LauncherExitCheck"),
                                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                    if failure.returncode != 1 or "expected launcher test failure" not in failure.stdout:
                        raise RuntimeError("Java launcher exit status probe failed: "+failure.stdout)
                    fallback = read(app("env", "LD_LIBRARY_PATH="+launcher_ld,
                                        "LD_PRELOAD="+stage+"/"+launcher_shim.name,
                                        "timeout", "35", *launcher, "-version"))
                    if "TEST launcher pthread_create failure" not in fallback or "version" not in fallback:
                        raise RuntimeError("Java launcher fallback probe did not complete: "+fallback)
                    print("PASS Java 8 - launcher exit status and thread creation fallback", flush=True)
                if v in ("8", "17", "21"):
                    result = read(app("env", "LD_LIBRARY_PATH="+stage+":"+libs,
                                      "timeout", "35", *prefix, processor, home, libs,
                                      stage, jar_dest, "ProxyCheck"))
                    if "TEST mock proxy lookup" not in result or "native proxy lookup" not in result:
                        raise RuntimeError("Native proxy probe did not complete: "+result)
                    print(result, flush=True)
                result = read(app("env", "LD_LIBRARY_PATH="+libs,
                                  "LD_PRELOAD="+stage+"/"+awt_shim.name,
                                  "BAMBOO_TEST_AWT_FAILURE=relative",
                                  "timeout", "35", *prefix, processor, home, libs,
                                  stage, jar_dest, "FontCheck"))
                if ("TEST AWT maps fallback relative" not in result or
                        not any(line.startswith("PASS Java ") for line in result.splitlines())):
                    raise RuntimeError("AWT maps fallback probe did not complete: "+result)
                print(result, flush=True)
                for mode in ("realpath", "dladdr", "maps", "malformed", "long"):
                    result = read(app("env", "LD_LIBRARY_PATH="+libs,
                                      "LD_PRELOAD="+stage+"/"+awt_shim.name,
                                      "BAMBOO_TEST_AWT_FAILURE="+mode,
                                      "timeout", "35", *prefix, processor, home, libs,
                                      stage, jar_dest, "AwtLoadFailureCheck"))
                    if ("TEST AWT " not in result or
                            "PASS AWT load failed cleanly:" not in result):
                        raise RuntimeError("AWT load failure probe did not complete: "+result)
                    print(result, flush=True)
        finally:
            subprocess.run(app("rm","-rf",stage),check=True)


if __name__ == "__main__":
    main()
