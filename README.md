# BambooJDK

Android ARM64 runtimes for BambooLauncher, targeting Android 10 (API 29) and later. BambooJDK rebuilds OpenJDK's native networking library from source and packages it in the matching AngelAuraMC runtime. The build checks the upstream source and runtime archives by SHA-256, generates JNI headers from that runtime's classes, and checks the exported symbols before packaging.

| Java | Runtime baseline |
| --- | --- |
| 8 | 1.8.0_482 |
| 17 | 17.0.19 |
| 21 | 21.0.1 |
| 25 | 25.0.5 |

## Android IPv6

OpenJDK's Linux implementation reads `/proc/net/if_inet6` during IPv6 detection and network interface enumeration. Android restricts app access to that file. The Android patches retain the real IPv6 socket probe and enumerate interface addresses and prefix lengths through Bionic's `getifaddrs()`. For link-local addresses this lets Java resolve a zone such as `%wlan0` to the active interface index. Java 8 and 17 also skip their inetd-specific stdin test on Android. IPv4, DNS, TCP and NIO still use OpenJDK and the system network stack.

The fixed inputs are in [runtimes.json](runtimes.json). The capability check follows [Termux's OpenJDK change](https://github.com/termux/termux-packages/pull/32877). The Android runtime baseline comes from [AngelAuraMC](https://github.com/AngelAuraMC/angelauramc-openjdk-build/releases). The build retains its HotSpot, Java class library and other native libraries.

## Build

Use Linux x86-64 with Python 3.12+, a host JDK 25, Android NDK 27.3.13750724, curl and GNU patch. Set `JAVA_HOME` and `ANDROID_NDK_HOME` to the respective installation directories.

```sh
for major in 8 17 21 25; do
    python3 tools/build.py "$major" || exit 1
done
```

Each completed archive appears in `dist/jre<major>-android-arm64.tar.xz`. The build prints its SHA-256. GitHub Actions also publishes each archive and its checksum as a workflow artifact.

## Device test

Install a debuggable ARM64 BambooLauncher containing its Java processor. Connect the device and host to the same IPv6-enabled Wi-Fi. Supply the host's link-local IPv6 address without a zone. Allow the phone to reach the test host's TCP listener.

```sh
python3 tests/device.py --serial "$ANDROID_SERIAL" \
    --host-interface "$HOST_WIFI_INTERFACE" --host-ip "$HOST_LINK_LOCAL_IPV6"
```

The test stages the built runtimes in a temporary directory under the app's UID. For each Java version it checks interface enumeration, prefix and scope, a TCP echo to the host using both the interface name and its numeric index, and IPv4 and IPv6 connections to one dual-stack NIO listener. Use `--phone-interface` if the device uses a name other than `wlan0`.

## Licenses

The repository license is [GPLv3](LICENSE). OpenJDK code, its patches and files explicitly marked with the Classpath exception use the [OpenJDK license](licenses/OpenJDK-LICENSE). The runtime archives retain their upstream license files.
