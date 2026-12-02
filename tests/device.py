#!/usr/bin/env python3
"""Test packaged runtimes under the UID of a debuggable BambooLauncher on a real Wi-Fi link."""
import argparse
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
    p.add_argument("--host-ip", required=True, help="link-local IPv6 address on the test host (without a zone)")
    p.add_argument("--host-interface", required=True)
    p.add_argument("--phone-interface", default="wlan0")
    p.add_argument("--package", default="com.eurya0x13.bamboo.launcher")
    p.add_argument("--dist", type=Path, default=ROOT / "dist")
    p.add_argument("--majors", nargs="+", choices=("8","17","21","25"), default=["8","17","21","25"])
    args = p.parse_args()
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
    libs = str(Path(apk).parent / "lib/arm64")
    with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_INET6) as server:
        server.bind((args.host_ip, 0, 0, socket.if_nametoindex(args.host_interface)))
        server.listen()
        threading.Thread(target=echo, args=(server,), daemon=True).start()
        java = Path(os.environ["JAVA_HOME"]) / "bin"
        subprocess.run([java/"javac", "--release", "8", "-d", tmp, ROOT/"tests/NetworkCheck.java"], check=True)
        jar = Path(tmp) / "test.jar"
        subprocess.run([java/"jar", "cf", jar, "-C", tmp, "NetworkCheck.class"], check=True)
        stage = read(app("mktemp", "-d", "cache/bamboojdk.XXXXXXXX"))
        stage = read(app("realpath",stage))
        try:
            subprocess.run(app("touch", stage+"/.lock"),check=True)
            jar_dest = stage+"/test.jar"
            with jar.open("rb") as f:
                subprocess.run(app("sh","-c","cat > "+shlex.quote(jar_dest)),stdin=f,check=True)
            for v in args.majors:
                home = stage + "/java-" + v
                subprocess.run(app("mkdir",home),check=True)
                with lzma.open(args.dist/f"jre{v}-android-arm64.tar.xz","rb") as archive:
                    with subprocess.Popen(app("tar","xzf","-","-C",home), stdin=subprocess.PIPE) as proc:
                        with gzip.GzipFile(fileobj=proc.stdin,mode="wb",compresslevel=1) as gz:
                            shutil.copyfileobj(archive,gz,1024*1024)
                        proc.stdin.close()
                        if proc.wait():
                            raise RuntimeError("Could not stage Java "+v)
                ld = ":".join(["/system/lib64", libs, home+"/lib",home+"/lib/server",home+"/lib/aarch64",home+"/lib/aarch64/server"])
                result = read(app("env", "LD_LIBRARY_PATH="+ld, "timeout","35","/system/bin/linker64",
                               libs+"/libbamboo_java_processor.so",home,libs,stage,jar_dest,"NetworkCheck",
                               args.phone_interface,args.host_ip,str(server.getsockname()[1])))
                if not any(line.startswith("PASS Java ") for line in result.splitlines()):
                    raise RuntimeError("Probe did not complete: "+result)
                print(result,flush=True)
        finally:
            subprocess.run(app("rm","-rf",stage),check=True)


if __name__ == "__main__":
    main()
