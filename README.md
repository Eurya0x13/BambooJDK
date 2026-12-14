# BambooJDK

Android ARM64 runtimes for BambooLauncher, targeting Android 10 (API 29) and later. BambooJDK builds HotSpot, libjava and native tools against the Android port of the matching OpenJDK sources. It packages them with the class libraries and resources from the pinned AngelAuraMC runtime. The build verifies the inputs by SHA-256 and checks the JNI exports of the rebuilt networking library. [Pinned sources and runtime archives](runtimes.json) · [AngelAuraMC Android port](https://github.com/AngelAuraMC/angelauramc-openjdk-build)

| Java | Runtime baseline |
| --- | --- |
| 8 | 1.8.0_482 |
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

Pass a real `dlopen` handle and a `gw_host_runtime_config` pointer.
The SDK must provide the loader table through `retire`, runtime start,
shutdown and detach, the carrier setter and the version 5 stub getter.
Missing exports return `ENOSYS`. A missing or malformed stub table
fails startup. Only `GW_PASS` from open delegates to the platform
loader. Guest unload and failed publication both use `retire`.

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

Successful startup registers the SDK function
`int gw_host_runtime_detach_v1(JNIEnv *)` for JNI `DetachCurrentThread`. HotSpot calls it on
the detaching pthread, after checking for Java frames and before leaving
native state. The SDK determines whether this thread owns an application
context. A nonzero result returns `JNI_ERR` with the thread still attached.
Resolve the cause before retrying detach. Successful Stop unregisters the
callback.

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

### Native entry and VM frames

During JNI lookup HotSpot preserves ClassLoader search order and supplies
the method descriptor, including for overloaded methods sharing a short
JNI symbol. The runtime installs the immutable 48-byte table returned by
`gw_jni_get_guest_stubs_v5` before the SDK creates carriers.

```c
struct gw_jni_guest_stubs_v5 {
    uint32_t version, size;
    const void *stubs, *slots, *dispatch, *enter, *leave;
};
```

The table references 2,048 consecutive 16-byte aligned stubs, 2,048
aligned 8-byte binding slots and the SDK's dispatch, enter and leave code.
Keep these objects mapped for the VM lifetime and synchronize binding
changes with active calls. Only exact stub addresses qualify. A wrapper
passes the live slot address in x17 to dispatch. The SDK must tag the
slot's low bit for stack arguments or floating-point arguments or results.
Tagged slots use dispatch. Other native targets keep their normal path.

On product builds, HotSpot can inline the stack switch in unsynchronized
wrappers with integral or reference arguments in registers and an integral,
reference or void result. The interpreter checks the current table on
every native call, including under `-Xint`. `JVM_BambooGuestWrapperCountV1`
and `JVM_BambooGuestInlineCountV1` count generated wrappers and wrappers
with the inline path respectively. Interpreted calls affect neither count.

Dispatch receives the JavaThread carrier address in x15. Inline calls
pass it as the fifth argument to enter. The first of three zero-initialized
words caches the stable address of this pthread's `gw_carrier_tls` until
detach. The other two hold Guest SP and domain. The SDK owns scratch
bytes 0–575, starting with the environment, SP and domain. HotSpot uses
bytes 576–607 to save nested state. It publishes SP and domain after a
successful enter and restores them before leave. A failed enter skips
publication and leave.

Guest code uses the real JNI environment and standard local, global and
weak references. A deleted or expired handle address can be reused.
Inline calls reuse HotSpot's native local frame, reclaimed on native
return. Explicit PushLocalFrame and PopLocalFrame retain their JNI
semantics. The SDK still manages signal routing, platform entry and exit
and restoration of the previous thread state on nested calls.

### Carrier registration

Before runtime startup libjava calls the SDK setter once with all three
HotSpot callbacks. An error rolls back stub registration.

```c
struct gw_jni_route_slot_v1 { const void *entry; uintptr_t arg5; };
typedef int (*SlotRouter)(JNIEnv *env, uintptr_t low, uintptr_t high,
                          const void *guest_entries, size_t slots,
                          void *const *active_context,
                          const struct gw_jni_route_slot_v1 *table);
typedef int (*PeerRouter)(JNIEnv *env, uintptr_t low, uintptr_t high,
                          const void *guest_entries, size_t slots,
                          uintptr_t peer_tp);
int gw_jni_set_carrier_router_v1(SlotRouter slots, SlotRouter arrays,
                                 PeerRouter peer);
```

Register from the owning Host thread before exposing its environment.
The Guest stack interval [low, high) must be 16-byte aligned and disjoint
from the Host stack. Pass the JNI function vector directly in
`guest_entries`, including the four reserved slots. The vector and the
fast descriptor table each have the version-specific count shown above.
Keep them and the context slot live until calls drain and the owner
unregisters by passing the same environment and zeros for all other
arguments. The JavaThread owns its routing state.

For borrowed carriers HotSpot checks both thread pointer and stack.
Only an active context with a non-null fast entry replaces x0 with
the context and x5 with `arg5`. Clear the context before GNU TLS
destructors. With a cleared context or an empty fast entry, including
variadic calls and GetJavaVM, the router selects the JNI function from
`guest_entries` and preserves the real environment and all arguments.

Borrowed carriers accept a thread-local copy of the Host JNI table when
every callable entry matches the live Host table. The four reserved words
remain writable per thread, including LWJGL's EnvData and GL capabilities.
Withdrawal restores the original table when those words are unchanged.
If they changed, HotSpot keeps them in a thread-local copy of the current
Host table. The provider must cache the live Host table from its owner
thread before routing and read its slots at call time.

For a paired GNU thread the Bionic helper registers its own environment
with the peer's stack and thread pointer. Calls on the peer use the JNI
vector for SDK RPC. Only the helper's own stack and thread pointer can
select HotSpot. Drain calls and unregister before detaching the helper.

Cached router entries classify the environment passed to each call.
Host calls use the live checked or unchecked JNI table, including JVMTI
updates. Unknown stacks receive failure defaults. JNI calls from signal
handlers are unsupported. Save Host functions via GetJNIFunctionTable
when installing hooks. SetJNIFunctionTable rejects direct router entries.
Calling a cached router from a hook for its own slot can still recurse.
Raw functions cached before registration retain their original ABI.

Use the arrays callback in place of the slots callback to enable HotSpot's
primitive array cache on a borrowed carrier. Disable the SDK pool and
use the live Host JNI table for Get and Release on this route.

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
against the packaged files. Substitute the target major.
It records the ABI, loader version, interface family and SHA-256 digests
of libjava, libjvm and `lib/rt.jar` (Java 8) or `lib/modules` (later releases). ARM64 includes `guest_loader=1`, `guest_runtime=1`,
`guest_hotspot_loader=1`, `guest_inline=1`, `guest_interpreter=1`, `guest_stubs=1`,
`guest_inline_v5=1`, `guest_carrier_router=1`, `guest_peer_router=1`,
`guest_slot_router=1`, `guest_array_cache=1`, `guest_process_init=1`,
`guest_tls=1`, `guest_owner=1` for the daemon lifecycle
owner, `guest_detach=1` for SDK detach negotiation and `guest_exit=1` for
opt-in shutdown. These describe the JRE's capabilities.
Supply the reviewed manifest to
glibc-worker's borrowed JNI test with `--bamboo-profile` and extract the
matching archive for `--jre`. Verify the archive and manifest together
before pinning them in a launcher.

## Build

Use x86-64 Linux, Python 3.12+, bash, curl, git, GNU make and patch, autoconf, clang/clang++, a host C/C++ toolchain, zip, unzip and the X11, CUPS and fontconfig development headers. The workflow lists the Ubuntu packages. FreeType is built for the Android target. [Build workflow](.github/workflows/android.yml)

Set `JAVA_HOME` to a host JDK 25 for tooling, `BOOT_JDK` to a host JDK matching the runtime major, and `ANDROID_NDK_HOME` to Android NDK 27.3.13750724. All four runtime versions use its Clang toolchain. `JOBS` controls parallel make jobs and defaults to 4.

```sh
BOOT_JDK=/path/to/host-jdk21 python3 tools/build.py 21
```

The example produces `dist/jre21-android-arm64.tar.xz`. Substitute 8, 17 or 25 for the other runtimes. All four runtimes default to 16 KiB-compatible ELF alignment. The build prints the SHA-256 and GitHub Actions uploads each archive with its checksum. A BambooLauncher build that pins AAMC downloads must select the matching BambooJDK archive and update its runtime verification hashes to use these changes.

## Device test

Install a debuggable BambooLauncher containing its Java processor for the target architecture. Set `JAVA_HOME` and `ANDROID_NDK_HOME` as for the build and connect a device with ADB.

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
