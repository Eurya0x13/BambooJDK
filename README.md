# BambooJDK

Android ARM64 and x86_64 runtimes for BambooLauncher, targeting Android 10 (API 29) and later. BambooJDK builds HotSpot, libjava and native tools against the Android port of the matching OpenJDK sources. It packages them with the class libraries and resources from the pinned AngelAuraMC runtime. The build verifies the inputs by SHA-256 and checks the JNI exports of the rebuilt networking library. [Pinned sources and runtime archives](runtimes.json) · [AngelAuraMC Android port](https://github.com/AngelAuraMC/angelauramc-openjdk-build)

| Java | Runtime baseline |
| --- | --- |
| 8 | ARM64 1.8.0_482, x86_64 1.8.0_492 |
| 17 | 17.0.19 |
| 21 | 21.0.1 |
| 25 | 25.0.5 |

## Patch ownership

Each OpenJDK file has one patch owner. `port-<major>.patch` imports the Android port, `platform-<major>.patch` contains platform fixes, and `guest-<major>.patch` connects that release's HotSpot and libjava to the [shared Guest implementation](src/guest). The networking library builds separately from pristine sources with `<major>.patch`. The build rejects overlapping patches. The AAMC runtime archive supplies the separately pinned binary baseline and class libraries. Packaging installs the updated OpenJDK classes into Java 8's `lib/rt.jar` or the modular runtime's `lib/modules` so they take effect when the launcher creates the JVM through JNI.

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

## Guest JNI on Android

All four Android ARM64 runtimes can start glibc-worker directly from libjava.
Choose the manifest that matches the packaged runtime. The native loader
family follows the actual ClassLoader signature in the pinned update.

| Java | Loader family | JNI GetVersion | Slots including reserved | Last JNI function |
| --- | --- | --- | --- | --- |
| 8 | 1 | `0x00010008` | 233 | `GetObjectRefType` |
| 17 | 5 | `0x000a0000` | 234 | `GetModule` |
| 21 | 6 | `0x00150000` | 235 | `IsVirtualThread` |
| 25 | 6 | `0x00180000` | 236 | `GetStringUTFLengthAsLong` |

Java 8 uses `ClassLoader$NativeLibrary` and stores the ARM64 libraries under
`lib/aarch64`. The modular runtimes use `NativeLibraries` and `lib`.
The pinned 17u has the three-boolean load signature. Only JNI loads of
external libraries enter the Guest loader, preserving `throwExceptionIfFail`.

Ordinary JVM startup and platform JNI libraries work without a bridge.
The host verifies the runtime, loads the matching bridge DSO and resolves
these libjava exports on the selected HotSpot VM.

```c
jint BambooJDK_StartGuestV1(JNIEnv *env, void *bridge_dso_handle,
                            const void *runtime_config);
jint BambooJDK_StopGuestV1(JNIEnv *env);
jint BambooJDK_ArmGuestExitV1(JNIEnv *env);
```

Pass a real `dlopen` handle and a `gw_host_runtime_config` pointer with
`GW_HOST_VM_ADAPTER` clear in the bridge flags. The direct path requires
the V1 loader table through `retire` and the `gw_jni_get_guest_stubs_v1` export.
It has no jvm-jni dependency. Only `GW_PASS` from open delegates to the
platform loader. Guest unload and failed publication both use `retire`.

With `guest_hotspot_loader=1`, HotSpot owns the loader table. The libjava
ClassLoader natives call `JVM_BambooLoadGuestV1`, `JVM_BambooFindGuestV1`
and `JVM_BambooUnloadGuestV1` in JNI native state. HotSpot's typed
`os::dll_load_jni`, `os::dll_lookup_jni` and `os::dll_unload_jni` use the
registered backend for GNU images. It runs Guest JNI lifecycle callbacks
and resolves a symbol plus method descriptor to a Host trampoline. A
descriptorless lookup of a Guest handle returns no address. Retired Guest
tags stay out of Bionic even after Stop. Builtins, agents, VM libraries
and platform handles keep their usual paths. Deploy the matching libjava
and libjvm together.

These calls are synchronous and return zero on success or an errno value
on failure. Start once from an attached thread while native loading is
idle. libjava attaches a dedicated daemon pthread (`BambooGuestOwner`)
to the selected VM for startup and shutdown. The calling thread can then
run application JNI. Bridge helper classes must be visible to the system
class loader. Keep the configuration valid until Start returns and follow
the SDK lifetime requirements for resources referenced by the configuration.

With `guest_process_init=1`, the attached owner initializes
`java.lang.UNIXProcess` on Java 8 or `java.lang.ProcessImpl` on later releases
before calling into the SDK. This lets the JDK
complete its existing SIGCHLD setup before the runtime snapshots signal
dispositions. Initialization failures reach the Start caller before
loader publication. Take the snapshot during runtime startup, after the
bridge DSO has been opened.

By default, call Stop explicitly from any attached thread of the same VM
after quiescing calls and closing Guest modules. A busy stop leaves the daemon and all installed
routes active. Finish outstanding work and retry. A successful stop detaches
and joins the daemon. Keep the bridge mapped for the VM lifetime.

Concurrent and reentrant lifecycle calls return `EBUSY`. Repeated Start
after success returns `EALREADY`, including after shutdown. Pass an
environment with no pending exception. Check both the return code and
pending Java exceptions on return. libjava transfers exceptions raised on
the daemon to the caller. A bridge failure after it claims initialization
is terminal for the process.

When the SDK exports `int gw_host_runtime_detach_v1(JNIEnv *)`, a successful
direct start registers it for JNI `DetachCurrentThread`. HotSpot calls it on
the detaching pthread, after checking for Java frames and before leaving
native state. The SDK determines whether this thread owns an application
context. A nonzero result returns `JNI_ERR` with the thread still attached.
Resolve the cause before retrying detach. Successful Stop unregisters the
callback. For an older SDK, explicitly release the application's idle Guest
context with `gw_host_runtime_release_thread` before detaching while active.

An embedder may instead arm a single stop request for `DestroyJavaVM`.
Before calling Arm, prevent new producers, drain calls, close modules and
ensure Java shutdown hooks will make no Guest calls. Arm cannot verify this
promise. Call it on an attached thread of the same VM before starting VM
destruction. An inactive runtime or a duplicate Arm returns `EALREADY`.
Successful explicit Stop cancels an outstanding request.

After Java shutdown hooks finish, an armed VM synchronously requests Stop
once, before HotSpot teardown. A busy or failed stop produces a warning.
VM destruction continues without retries or forced module retirement.
Use explicit Stop when the host needs to observe and retry errors.
Arm has no effect on `System.exit`, `Runtime.halt` or an embedded main
returning without `DestroyJavaVM`.

For compatibility, hosts using the legacy adapter can still enable
`GW_HOST_VM_ADAPTER` and install their own table instead of calling Start.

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
jlong JVM_BambooGuestInlineCountV1(void);
```

Start selects the newest available getter in order V5, V3, V2, V1. The V1
symbol remains mandatory. A null result selects ordinary JNI dispatch.
A malformed table fails startup. Neither case retries an older ABI.
V1 and V2 tables occupy 32 bytes. The V3 getter
`gw_jni_get_guest_stubs_v3` returns a 48-byte table with a version 3
prefix followed by the SDK's Host `enter` and `leave` function pointers.

With `guest_inline_v5=1`, the optional `gw_jni_get_guest_stubs_v5` returns
the same layout with version 5. Version 4 remains reserved. V5 keeps
the first 24 bytes of scratch storage (Guest environment, SP and domain)
and passes the carrier address as the fifth argument to enter. The SDK
owns bytes 0 through 575. HotSpot reserves bytes 576 through 607 in each
frame. After enter succeeds, the wrapper or interpreter saves the previous
SP and domain and publishes the new pair. It restores the previous pair
before calling leave. A failed enter skips both publication and leave.
Only V3 lets the SDK manage the pair and use the entire 608-byte frame.

Pass `(NULL, table)` to install into
an empty registry or `(table, NULL)` to remove the same owner. The exchange
returns `JNI_OK` on success and `JNI_ERR` for invalid input or an ownership
mismatch. The immutable descriptor references 2,048 consecutive 16-byte
stubs aligned to 16 bytes, 2,048 aligned 8-byte slots and a 4-byte-aligned
dispatch entry.

For an exact stub entry, a compiled JNI wrapper passes the address of the
corresponding slot in x17 to dispatch. The bridge reads the current binding
from that slot on each call. Version 2 additionally passes a `void **` in
x15 pointing to a zero-initialized field on the current JavaThread.
Only that carrier pthread may use the field to cache the stable address
of its `gw_carrier_tls`. The cache expires with the JavaThread. Never store
a module, a binding or a recyclable context there, or retain the field
address across detach. Version 1 leaves x15 unspecified.
Other native targets use their usual entry points. Removing a table affects
future compiled wrappers and subsequent interpreter calls.
Keep the descriptor, code and slot storage resident for the VM lifetime
and synchronize binding changes with active calls. The counter increments
once per successfully generated guest wrapper, including regeneration,
and stays unchanged during invocation.

For V3 and V5, x15 addresses three consecutive zero-initialized words on the
carrier. The first retains the V2 TLS cache. In V3 the SDK publishes and
restores Guest SP and domain in the other two words for each nested
inline call. Android ARM64 product wrappers can emit the stack switch
for unsynchronized JNI methods with up to six integral arguments after
the receiver or class, and an integral or void result. This includes
CheckJNI. With the V5 stub table, reference arguments and results also
qualify if all arguments fit in registers. Other shapes and tagged slots
use V2-compatible dispatch.
`JVM_BambooGuestInlineCountV1` counts successfully generated wrappers
containing the inline path, including any later using tagged dispatch.

On ARM64 product builds, `guest_interpreter=1` also enables V3 and V5 selection
at each interpreted native call, including `-Xint`. Only exact entries of
the currently registered table qualify. The SDK must set the slot's low bit
for any stack arguments or floating-point arguments or results. Tagged
slots use dispatch. Other slots pass all integer argument registers to
the SDK, which converts references when token mode is active.
V1 and V2 keep the original interpreter call path. The wrapper counters
exclude interpreted calls.

V3 and V5 inline calls from both compiled and interpreted methods reuse the JNI
local reference frame that HotSpot owns for the native invocation. HotSpot
reclaims its local references on native return. The SDK skips its extra
lazy `PushLocalFrame` for these calls. It still honors explicit Guest
`PushLocalFrame` and `PopLocalFrame` calls. In compatibility mode the SDK converts
references to and from tokens and retires them at their scope boundaries. The SDK
also keeps its signal router checks and platform entry and exit hooks.
It publishes the Host thread pointer for signal handling and restores the
previous state on return, including during nested calls.

### Shared JNI environment on ARM64

With `guest_env_router=1`, libjava offers the optional SDK symbol
`gw_jni_set_env_router_v1` a resident HotSpot callback before runtime start.
A missing symbol preserves the existing behavior. A setter error aborts
startup and rolls back stub registration. The SDK chooses the mode.
`GW_HOST_VM_ENV` (16) shares the real per-thread JNIEnv address.
Adding `GW_HOST_VM_HANDLES` (32) selects native JNI references in supporting
SDKs. Use standard JNI local, global and weak reference lifetimes in that
mode. HotSpot may reuse a deleted or expired handle address. Use token
mode for SDK stale-reference diagnostics.

The callback takes `(JNIEnv *env, uintptr_t low, uintptr_t high,
JNIEnv *private_env, size_t slots)` and returns zero or a positive errno.
Register from the owning Host thread before exposing its environment.
The interval is [low, high), disjoint from the Host stack and 16-byte
aligned. The private environment and its version-specific table including
the four reserved entries must remain live until the last callback drains.
Unregister with `(env, 0, 0, NULL, 0)` before releasing that state.
Each JavaThread owns its routing state. Terminated threads need no lookup
or cross-thread cleanup by the VM.

Cached router entries use the calling environment and current stack.
Guest calls tail-call the SDK with its private environment. Host callbacks
use the current checked or unchecked JNI table, including JVMTI updates.
Unknown stacks on routed threads cannot enter either implementation and
receive failure defaults. JNI calls from signal handlers are unsupported.
Use JVMTI GetJNIFunctionTable to save the original Host functions when
installing hooks. SetJNIFunctionTable rejects direct router entries.
A hook that calls a cached router for its own slot can still recurse.
Raw functions cached before registration retain their original ABI.

With `guest_peer_router=1`, libjava also offers an optional
`gw_jni_set_peer_router_v1` callback. Its arguments are the helper's real
environment, the GNU peer stack bounds, its private environment, slot
count and the peer's `uintptr_t` thread pointer. Register on the attached
Bionic helper before handing out the environment. Only that helper's
thread pointer and stack can enter HotSpot. The peer must match both its
registered thread pointer and its own stack to enter the SDK's RPC path.
Both environments share the same router entry addresses, so cached
entries work across borrowed and paired calls. Drain peer use before
unregistering with `(env, 0, 0, NULL, 0, 0)` on the helper. Keep both
threads and their registration data live until the last peer call returns.
Complete unregistration before detaching the helper.

On ARM64, an SDK that accepts `gw_jni_set_slot_router_v1` can also export
`gw_jni_set_array_router_v1` with the same signature. Register a borrowed
thread with the latter callback to let HotSpot cache primitive array
copies. Use the live Host JNI table for Get and Release, including CheckJNI
and any JVMTI interceptors. Disable the SDK's own pool on this route.
Older SDKs can keep their existing registration.

HotSpot shares 16 small buffers of 1 KiB each, 16 medium buffers for
copies over 1 KiB through 16 KiB and up to eight large buffers of 1–8 MiB
each. Large buffers share a 32 MiB budget. Other sizes and pool
misses use normal allocation. A caller with a valid array reference can
release a copy on another attached thread, even after route withdrawal.
For Elements copies, `JNI_COMMIT` copies back and keeps the buffer until
a final release with mode 0 or `JNI_ABORT`. This also applies to the
Java 8 CheckJNI guard buffer. A direct Critical access still ends on
release and needs no second release.
`EBUSY` leaves the pool active. Successful Stop permanently closes it,
frees idle large buffers and defers freeing outstanding ones until return.
Small and medium storage stays mapped with libjvm. A second Start after successful
Stop returns `EALREADY`.

Run `python3 tests/jni_array_cache.py --major 8 /path/to/jdk8.tar.gz` with
the matching OpenJDK source archive for host sanitizer tests. Substitute
17, 21 or 25 for the other runtimes. Add `--arm64` to run the
same cases with a cross compiler and QEMU.

All four builds produce a matching `.guest.json` next to the archive.
Run `python3 tests/guest_profile.py 17 arm64 dist` to verify the profile
against the packaged files. Substitute the target major and architecture.
It records the ABI, loader version, interface family and SHA-256 digests
of libjava, libjvm and `lib/rt.jar` (Java 8) or `lib/modules` (later releases). ARM64 includes `guest_runtime=1`,
`guest_hotspot_loader=1`, `guest_inline=1`, `guest_interpreter=1`, `guest_stubs=1`,
`guest_inline_v5=1`, `guest_env_router=1`, `guest_peer_router=1`,
`guest_slot_router=1`, `guest_array_cache=1`, `guest_process_init=1`,
`guest_tls=1`, `guest_owner=1` for the daemon lifecycle
owner, `guest_detach=1` for SDK detach negotiation and `guest_exit=1` for
opt-in shutdown. These describe the JRE's capabilities.
The selected SDK determines whether fast stubs and TLS caching are active.
Supply the reviewed manifest to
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
