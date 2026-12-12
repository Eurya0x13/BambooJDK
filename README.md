# BambooJDK

Android ARM64 and x86_64 runtimes for BambooLauncher, targeting Android 10 (API 29) and later. BambooJDK builds HotSpot, libjava and native tools against the Android port of the matching OpenJDK sources. It packages them with the class libraries and resources from the pinned AngelAuraMC runtime. The build verifies the inputs by SHA-256 and checks the JNI exports of the rebuilt networking library. [Pinned sources and runtime archives](runtimes.json) · [AngelAuraMC Android port](https://github.com/AngelAuraMC/angelauramc-openjdk-build)

| Java | Runtime baseline |
| --- | --- |
| 8 | ARM64 1.8.0_482, x86_64 1.8.0_492 |
| 17 | 17.0.19 |
| 21 | 21.0.1 |
| 25 | 25.0.5 |

## Patch ownership

BambooJDK applies its local `port-<major>.patch` and `platform-<major>.patch` directly to the OpenJDK commit in the catalog. The former contains the imported Android port and the latter owns every source file touched by BambooJDK's platform changes, including its complete port adaptations. The networking library is built separately from pristine sources with `<major>.patch`. The build rejects a source file listed in more than one of these three patches. The AAMC runtime archive supplies the separately pinned binary baseline and class libraries. Packaging installs the updated OpenJDK classes into Java 8's `lib/rt.jar` or the modular runtime's `lib/modules` so they take effect when the launcher creates the JVM through JNI.

The imported port derives from AngelAuraMC and PojavLauncher. The source snapshots used for the import are [Java 8](https://github.com/AngelAuraMC/angelauramc-openjdk-build/tree/f03a5a05d76394bc3e91317e9ff4b8c21e5cb802), [Java 17 and 21](https://github.com/AngelAuraMC/angelauramc-openjdk-build/tree/4527b5a73dcf3f890b45eab4c6a91651ea28a5ea), and [Java 25](https://github.com/AngelAuraMC/angelauramc-openjdk-build/tree/4ed3485c42cac45c8e5db66c7284ef0c9501827f).

## Android runtime behavior

- **Tagged native pointers.** On ARM64, a compiled virtual call can cache the address of a HotSpot object allocated on the C heap. BambooJDK stores that value in an aligned 64-bit literal at the call site and adjusts the C2 return-PC offset. This preserves the allocator tag during execution, cache updates and reclamation. All four versions also use the same full-width encoder for fixed external addresses carrying a tag. In Java 8 and 17 these include native fields such as the Eden allocation limit. The patches work with Android heap tagging enabled and preserve the JVM's compressed Java reference setting. [Shared ARM64 implementation](src/android_aarch64.hpp) · [Android tagged pointers](https://source.android.com/docs/security/test/tagged-pointers)
- **4 KiB and 16 KiB pages.** Packaging checks load-segment alignment on every regular ELF executable and library, including retained baseline files. It also checks the end of GNU RELRO where the same writable segment continues past the protected area. This matters for Java 8, where the legacy linker can align a load segment to 64 KiB but put mutable data on the same 16 KiB page as RELRO. [Android page-size guidance](https://developer.android.com/guide/practices/page-sizes)
- **Networking.** The runtimes probe IPv6 sockets and use Bionic's `getifaddrs()` to enumerate addresses, prefixes and interface scopes under an app UID. Java 8 and 17 skip Linux's inetd stdin probe on Android. When Android withholds a hardware address, `NetworkInterface.getHardwareAddress()` returns `null`. Other ioctl errors retain their normal Java error path. [Termux IPv6 change](https://github.com/termux/termux-packages/pull/32877)
- **Minecraft server addresses.** The default JNDI DNS provider submits queries to the active Android network's resolver, including Minecraft's `_minecraft._tcp` SRV lookup. Applications can still specify a DNS server and port. [Android resolver API](https://developer.android.com/ndk/reference/group/networking)
- **Headless fonts.** AWT logical fonts use the device's font fallback configuration for missing glyphs, including Chinese text. Java 25 links its font manager to the headless AWT library so offscreen text rendering can load its native backend.
- **Storage.** NIO enumerates file stores using `/proc/self/mounts` under the app's UID and mount namespace.
- **System defaults.** The runtimes read Android's default time zone and locale at startup. An explicit `TZ` or Java property can override the default. Java 8 obtains `CLOCK_MONOTONIC` from Bionic for `System.nanoTime()`.
- **Native loading.** The rebuilt runtime libraries use Android-supported runpaths where relative paths are needed. The Java 8 package includes the FreeType library required by its font manager.

On Java 8, 17 and 21, a compiled virtual call can cache a `CompiledICHolder*`. The upstream ARM64 move sequence encodes bits 0–47, which discards the top byte of a tagged holder pointer before reclamation. Java 25 uses the slot for a `CompiledICData*` installed during nmethod initialization. On Android the literal preserves all 64 bits in both cases, and C2 obtains the return-PC offset from the call emitter. [Upstream call-site encoding](https://github.com/openjdk/jdk21u/blob/060c4f7589e7f13febd402f4dac3320f4c032b08/src/hotspot/cpu/aarch64/macroAssembler_aarch64.cpp#L992) · [Upstream reclamation](https://github.com/openjdk/jdk21u/blob/060c4f7589e7f13febd402f4dac3320f4c032b08/src/hotspot/share/code/icBuffer.cpp#L248) · [BambooJDK patch](patches/platform-21.patch)

## Guest JNI on Java 21

The Android Java 21 port supports glibc-worker through an optional loader
table in libjava. Ordinary JVM startup and platform JNI libraries work
without an installed table. The host still supplies the glibc-worker SDK,
selects the verified runtime and enables `GW_HOST_VM_ADAPTER`. Install only
while native loading is idle. Close Guest modules and stop native calls
before removing the table.

`BambooJDK_ExchangeGuestLoaderV1` accepts one owner. During JNI lookup,
HotSpot supplies the method descriptor to the Guest resolver, including
for overloaded methods sharing a short JNI symbol. HotSpot keeps the
original ClassLoader search order. This hook runs at native binding time.

On Android AArch64, the bridge can also register a fast stub table with
libjvm before HotSpot generates JNI wrappers. The C ABI is

```c
typedef struct {
    jint version;
    jint size;
    void *stubs;
    void *slots;
    void *dispatch;
} BambooGuestStubs;

jint JVM_BambooExchangeGuestStubsV1(const BambooGuestStubs *expected,
                                   const BambooGuestStubs *next);
jlong JVM_BambooGuestWrapperCountV1(void);
```

Set `version` to 1 and `size` to 32. Pass `(NULL, table)` to install into
an empty registry or `(table, NULL)` to remove the same owner. The exchange
returns `JNI_OK` on success and `JNI_ERR` for invalid input or an ownership
mismatch. The immutable descriptor references 2,048 consecutive 16-byte
stubs aligned to 16 bytes, 2,048 aligned 8-byte slots and a 4-byte-aligned
dispatch entry.

For an exact stub entry, a compiled JNI wrapper passes the address of the
corresponding slot in x17 to dispatch. The bridge reads the current binding
from that slot on each call. The interpreter and other native targets use
their usual entry points. Removal affects future wrapper generation only.
Keep the descriptor, code and slot storage resident for the VM lifetime
and synchronize binding changes with active calls. The counter increments
once per successfully generated guest wrapper, including regeneration,
and stays unchanged during invocation.

Java 21 builds produce a matching `.guest.json` next to the archive.
It records the ABI, loader version, interface family and SHA-256 digests
of libjava, libjvm and lib/modules. ARM64 includes `guest_stubs=1` after
the build verifies both wrapper exports. Supply the reviewed manifest to
glibc-worker's borrowed JNI test with `--bamboo-profile` and extract the
matching archive for `--jre`. Verify the archive and manifest together
before pinning them in a launcher.

## Build

Use x86-64 Linux, Python 3.12+, bash, curl, git, GNU make and patch, autoconf, clang/clang++, a host C/C++ toolchain, zip, unzip and the X11, CUPS and fontconfig development headers. The workflow lists the Ubuntu packages. FreeType is built for the Android target. [Build workflow](.github/workflows/android.yml)

Set `JAVA_HOME` to a host JDK 25 for tooling, `BOOT_JDK` to a host JDK matching the runtime major, and `ANDROID_NDK_HOME` to Android NDK 27.3.13750724. All four runtime versions use its Clang toolchain. `JOBS` controls parallel make jobs and defaults to 4.

```sh
BOOT_JDK=/path/to/host-jdk21 python3 tools/build.py 21 --arch x86_64
```

The example produces `dist/jre21-android-x86_64.tar.xz`. Omit `--arch` for ARM64. Substitute 8, 17 or 25 for the other runtimes. Both architectures default to 16 KiB-compatible ELF alignment. The build prints the SHA-256 and GitHub Actions uploads each archive with its checksum. A BambooLauncher build that pins AAMC downloads must select the matching BambooJDK archive and update its runtime verification hashes to use these changes.

## Device test

Install a debuggable BambooLauncher containing its Java processor for the target architecture. Set `JAVA_HOME` and `ANDROID_NDK_HOME` as for the build and connect a device with ADB. Pass `--arch x86_64` for an x86_64 device.

```sh
python3 tests/device.py --serial "$ANDROID_SERIAL"
```

The tests run the packaged runtimes in a temporary directory under the app UID, using the launcher's native library search path. They check compiled virtual calls and GC, the monotonic clock, locale and time zone, file stores, offscreen CJK text rendering, explicit DNS servers, MAC privacy, UTF-8 filenames, child process exit, interface scope, and IPv4 and IPv6 connections to a dual-stack NIO listener. Pass the name of a published SRV record with `--srv-name` to test the Android system resolver on the device's network. Run the same suite on each page size. Check the selected kernel with `adb -s "$ANDROID_SERIAL" shell getconf PAGE_SIZE`.

For validation with Android's default heap tags, pass `--processor /path/to/java-processor --require-heap-tags` with an ARM64 build of BambooLauncher's Java processor that omits the tagging override. The JNI check samples a native allocation inside the running JVM. Some phones use untagged native allocations by default.

An external link-local IPv6 test requires both peers on the same IPv6-enabled Wi-Fi and an accessible host TCP listener. Supply the host address without a zone. The test connects using both the phone's interface name and its numeric index.

```sh
python3 tests/device.py --serial "$ANDROID_SERIAL" \
    --host-interface "$HOST_WIFI_INTERFACE" --host-ip "$HOST_LINK_LOCAL_IPV6"
```

Use `--phone-interface` if the device uses a name other than `wlan0`.

## Licenses

The repository license is [GPLv3](LICENSE). OpenJDK code and files marked with the Classpath exception use the [OpenJDK license](licenses/OpenJDK-LICENSE). The runtime archives retain upstream license files and include the FreeType Project License. This software is based in part on the work of the FreeType Team.
