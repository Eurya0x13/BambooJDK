#if defined(__ANDROID__) && defined(AARCH64)
// Immutable templates for per-carrier JNI dispatch. No stack frame, calls or
// compiler TLS before classification: both domains can have the same TP.
// x16 holds the byte offset, including the four reserved entries. Preserve
// x1..x8, FP arguments, stacked/variadic arguments, x18 and the caller's LR.
#include "bambooVersion.h"
#if BAMBOO_JAVA == 8
#define BAMBOO_JNI_LAST GetObjectRefType
#define BAMBOO_JNI_FUNCTIONS 229
#elif BAMBOO_JAVA == 17
#define BAMBOO_JNI_LAST GetModule
#define BAMBOO_JNI_FUNCTIONS 230
#elif BAMBOO_JAVA == 21
#define BAMBOO_JNI_LAST IsVirtualThread
#define BAMBOO_JNI_FUNCTIONS 231
#elif BAMBOO_JAVA == 25
#define BAMBOO_JNI_LAST GetStringUTFLengthAsLong
#define BAMBOO_JNI_FUNCTIONS 232
#else
#error Unsupported JNI table
#endif
#define BAMBOO_STRING_IMPL(n) #n
#define BAMBOO_STRING(n) BAMBOO_STRING_IMPL(n)
static_assert(sizeof(JNINativeInterface_) == (4 + BAMBOO_JNI_FUNCTIONS) * sizeof(void*) &&
              __builtin_offsetof(JNINativeInterface_, BAMBOO_JNI_LAST) + sizeof(void*) == sizeof(JNINativeInterface_),
              "update the ARM64 JNI router for new JNI slots");
extern "C" {
  extern JNINativeInterface_ bamboo_env_table;
  extern JNINativeInterface_ bamboo_peer_table;
  __attribute__((visibility("hidden"))) JNINativeInterface_* bamboo_host_table;
  extern char bamboo_env_first[], bamboo_env_limit[];
}

// The SDK describes only slots that can accept x0 = active context and
// x5 = arg5. An empty entry keeps the original JNIEnv and arguments.
struct gw_jni_route_slot_v1 {
  const void* entry;
  uintptr_t arg5;
};
static_assert(sizeof(gw_jni_route_slot_v1) == 2 * sizeof(void*) &&
              __builtin_offsetof(gw_jni_route_slot_v1, arg5) == sizeof(void*),
              "slot descriptor must be two consecutive words");
static_assert(__builtin_offsetof(JavaThread::BambooEnvRoute, slot_table) ==
              __builtin_offsetof(JavaThread::BambooEnvRoute, active_context) + sizeof(void*),
              "load the active context slot and descriptor table together");

asm(R"(
  .pushsection .data.rel.ro.bamboo_env,"aw",%progbits
  .balign 8
  .hidden bamboo_env_table
  .global bamboo_env_table
  .type bamboo_env_table,%object
bamboo_env_table:
  .zero 32
  .popsection
  .pushsection .data.rel.ro.bamboo_peer,"aw",%progbits
  .balign 8
  .hidden bamboo_peer_table
  .global bamboo_peer_table
  .type bamboo_peer_table,%object
bamboo_peer_table:
  .zero 32
  .popsection
  .pushsection .text.bamboo_env,"ax",%progbits
  .balign 16
  .hidden bamboo_env_first, bamboo_env_limit
  .global bamboo_env_first, bamboo_env_limit
bamboo_env_first:
  .set bamboo_offset,32
  .rept )" BAMBOO_STRING(BAMBOO_JNI_FUNCTIONS) R"(
1:
  hint #34
  mov x16, #bamboo_offset
  b bamboo_route_jni
  .pushsection .data.rel.ro.bamboo_env,"aw",%progbits
  .xword 1b
  .popsection
  .pushsection .data.rel.ro.bamboo_peer,"aw",%progbits
  .xword 1b
  .popsection
  .set bamboo_offset,bamboo_offset+8
  .endr
bamboo_env_limit:
  .popsection
)");

// A cached entry may be invoked on another registered carrier, on a
// paired GNU thread or ordinary Host thread.
// Both routing tables use the very same entry addresses. Classify the
// environment passed now, irrespective of where this pointer was cached.
static_assert(__builtin_offsetof(JavaThread::BambooEnvRoute, owner_tp) ==
              __builtin_offsetof(JavaThread::BambooEnvRoute, guest_entries) + sizeof(void*),
              "load the entry vector and owner as a pair");
extern "C" __attribute__((used, naked, visibility("hidden")))
void bamboo_route_jni() {
  asm volatile(R"(
    cbz x0, 8f
    ldar x17, [x0]
    cbz x17, 8f
    adrp x9, bamboo_peer_table
    add x9, x9, :lo12:bamboo_peer_table
    add x11, x0, %[route_delta]
    cmp x17, x9
    b.eq 10f
    // The thread may have copied our view again. GetVersion is the first
    // callable slot. Never use reserved words as route markers.
    ldr x12, [x17, #32]
    adrp x9, bamboo_env_first
    add x9, x9, :lo12:bamboo_env_first
    cmp x12, x9
    b.ne 4f
    ldp x14, x15, [x11, %[entries]]
    ldp x12, x13, [x11]
    mrs x10, tpidr_el0
    cmp x15, x10
    b.ne 8f
    cmp sp, x12
    b.lo 3f
    cmp sp, x13
    b.hs 3f
    cbz x14, 8f
    // Only a validated borrowed carrier can select an SDK entry. x16 is
    // the byte offset in JNINativeInterface_, whose slots are one word.
    // The table is immutable. The owner clears *active_context before
    // GNU TLS destructors and keeps the slot alive until unregistration.
    ldp x12, x17, [x11, %[direct]]
    cbz x17, 8f
    ldr x12, [x12]
    add x17, x17, x16, lsl #1
    ldp x17, x9, [x17]
    cbz x12, .Lbamboo_guest
    cbz x17, .Lbamboo_guest
    // Delay both argument changes until after the last fallback branch.
    mov x0, x12
    mov x5, x9
    br x17
.Lbamboo_guest:
    // The vector contains JNI ABI functions. Preserve the real env in x0,
    // including for variadic calls and calls during carrier teardown.
    mov x17, x14
6:
    add x17, x17, x16
    ldar x17, [x17]
    cbz x17, 8f
    br x17
3:
    adrp x17, bamboo_host_table
    ldr x17, [x17, :lo12:bamboo_host_table]
    b 5f
4:
    // A cached router can be used after withdrawal on an ordinary
    // Host table or its local copy. Never tail-call an unknown target.
    adrp x9, bamboo_host_table
    ldr x9, [x9, :lo12:bamboo_host_table]
    cmp x17, x9
    b.eq 5f
    add x10, x9, x16
    ldar x10, [x10]
    ldr x12, [x17, x16]
    cmp x12, x10
    b.ne 8f
    mov x17, x9
5:
    sub x10, x0, %[env]
    ldr x11, [x10, %[base]]
    ldr x12, [x10, %[size]]
    cmp sp, x11
    b.hs 8f
    sub x11, x11, x12
    cmp sp, x11
    b.lo 8f
    b 6b
10:
    // The helper and its GNU peer must each match their own TP AND stack.
    // Only the peer table interprets owner_tp as a pair of stable TPs.
    ldp x14, x15, [x11, %[entries]]
    ldp x12, x13, [x11]
    mrs x10, tpidr_el0
    ldp x9, x15, [x15]
    cmp x10, x9
    b.eq 3b
    cmp x10, x15
    b.ne 8f
    cmp sp, x12
    b.lo 8f
    cmp sp, x13
    b.hs 8f
    cbz x14, 8f
    b .Lbamboo_guest
8:
    // A signal/foreign stack cannot safely enter the VM or throw. Return
    // JNI_ERR for status APIs, -1 for capacity, null/zero otherwise.
    movi v0.16b, #0
    mov x0, #-1
    cmp x16, %[throw_api]
    b.eq 9f
    cmp x16, %[thrownew]
    b.eq 9f
    cmp x16, %[push]
    b.eq 9f
    cmp x16, %[ensure]
    b.eq 9f
    cmp x16, %[capacity]
    b.eq 9f
    sub x16, x16, %[reg]
    cmp x16, %[last]
    b.ls 9f
    mov x0, xzr
9:
    ret
  )" : :
    [direct] "i"(__builtin_offsetof(JavaThread::BambooEnvRoute, active_context)),
    [env] "i"(in_bytes(JavaThread::jni_environment_offset())),
    [route_delta] "i"(in_bytes(JavaThread::bamboo_env_route_offset()) -
                      in_bytes(JavaThread::jni_environment_offset())),
    [entries] "i"(__builtin_offsetof(JavaThread::BambooEnvRoute, guest_entries)),
    [base] "i"(in_bytes(Thread::stack_base_offset())),
    [size] "i"(in_bytes(Thread::stack_size_offset())),
    [throw_api] "i"(__builtin_offsetof(JNINativeInterface_, Throw)),
    [thrownew] "i"(__builtin_offsetof(JNINativeInterface_, ThrowNew)),
    [push] "i"(__builtin_offsetof(JNINativeInterface_, PushLocalFrame)),
    [ensure] "i"(__builtin_offsetof(JNINativeInterface_, EnsureLocalCapacity)),
    [capacity] "i"(__builtin_offsetof(JNINativeInterface_, GetDirectBufferCapacity)),
    [reg] "i"(__builtin_offsetof(JNINativeInterface_, RegisterNatives)),
    [last] "i"(__builtin_offsetof(JNINativeInterface_, GetJavaVM) -
               __builtin_offsetof(JNINativeInterface_, RegisterNatives)));
}

// Reject copies of the router as JVMTI replacement targets.
bool bamboo_contains_router(const JNINativeInterface_* table) {
  const uintptr_t first = (uintptr_t)bamboo_env_first;
  const uintptr_t limit = (uintptr_t)bamboo_env_limit;
  for (size_t i = 4; i < sizeof(*table) / sizeof(void*); i++) {
    uintptr_t slot;
    memcpy(&slot, (const char*)table + i * sizeof(void*), sizeof(slot));
    if (slot >= first && slot < limit) return true;
  }
  return false;
}

// One registered peer per attached helper. Its TLS stays live until the
// helper drains the peer and unregisters on its own stack. The peer only
// reads these words via the release-published route, never via GNU TLS.
struct BambooPeerOwners {
  uintptr_t host;
  uintptr_t peer;
};
static __thread BambooPeerOwners bamboo_peer_owners;

// LWJGL copies the function vector and uses reserved2 for EnvData and
// reserved3 for the current GL capabilities. Never patch or free that
// allocation. Keep each borrowed view writable and local to its owner.
// This TLS is accessed only on the attached Host stack, never in a stub.
struct BambooLocalTable {
  JNINativeInterface_ view;
  const JNINativeInterface_* original;
  void* reserved[4];
};
static __thread BambooLocalTable bamboo_local_table;

static bool bamboo_same_functions(const JNINativeInterface_* candidate,
                                  const JNINativeInterface_* expected) {
  if (candidate == nullptr || ((uintptr_t)candidate & (sizeof(void*) - 1))) return false;
  if (candidate == expected) return true;
  // JVMTI may replace Host slots individually at a safepoint. An unrecognized
  // snapshot is rejected before any route or external table is changed.
  for (size_t i = 4; i < sizeof(*candidate) / sizeof(void*); ++i) {
    uintptr_t value;
    memcpy(&value, (const char*)candidate + i * sizeof(void*), sizeof(value));
    if (value != __atomic_load_n((const uintptr_t*)expected + i, __ATOMIC_ACQUIRE)) return false;
  }
  return true;
}

static int bamboo_change_route(JNIEnv* env, uintptr_t low, uintptr_t high,
                               const void* guest_entries, size_t slots,
                               bool paired, uintptr_t peer_tp,
                               void* const* active_context = nullptr,
                               const gw_jni_route_slot_v1* slot_table = nullptr,
                               bool vm_array_cache = false) {
  Thread* current = Thread::current_or_null();
  if (current == nullptr || !current->is_Java_thread()) return EPERM;
  JavaThread* jt = static_cast<JavaThread*>(current);
  if (jt->jni_environment() != env || (address)&current >= jt->stack_base() || (address)&current < jt->stack_base() - jt->stack_size()) return EPERM;
  JavaThread::BambooEnvRoute* route = jt->bamboo_env_route();
  const JNINativeInterface_* current_table = __atomic_load_n(&env->functions, __ATOMIC_ACQUIRE);
  const size_t reserved = 4 * sizeof(void*);
  if (low == 0 && high == 0 && guest_entries == nullptr && slots == 0 && peer_tp == 0) {
    if (!route->guest_entries || paired != (route->slot_table == nullptr)) return ENOENT;
    const JNINativeInterface_* restore = bamboo_host_table;
    if (paired) {
      if (current_table != &bamboo_peer_table) return ENOENT;
    } else {
      BambooLocalTable& local = bamboo_local_table;
      if (!bamboo_same_functions(current_table, &bamboo_env_table)) return ENOENT;
      restore = local.original;
      // A capabilities switch or a new copy may have occurred while routed.
      // Keep the latest values without writing through a foreign pointer.
      // LWJGL owns the previous copy and may already have freed it in
      // its pthread destructor. Never dereference it during withdrawal.
      if (memcmp(current_table, local.reserved, reserved) != 0) {
        if (current_table != &local.view) memcpy(&local.view, current_table, reserved);
        restore = &local.view;
      }
      if (restore == &local.view) {
        for (size_t i = 4; i < sizeof(local.view) / sizeof(void*); ++i) {
          uintptr_t value = __atomic_load_n((uintptr_t*)bamboo_host_table + i, __ATOMIC_ACQUIRE);
          memcpy((char*)&local.view + i * sizeof(void*), &value, sizeof(value));
        }
      }
      local.original = nullptr;
    }
    __atomic_store_n(&env->functions, restore, __ATOMIC_RELEASE);
    *route = {};
    if (paired) bamboo_peer_owners = {};
    return 0;
  }
  if (route->guest_entries || (paired ? current_table != bamboo_host_table
                                      : !bamboo_same_functions(current_table, bamboo_host_table))) return EBUSY;
  uintptr_t owner = (uintptr_t)__builtin_thread_pointer();
  if (paired && (peer_tp == 0 || peer_tp == owner)) return EINVAL;
  if (low == 0 || low >= high || ((low | high) & 15) != 0 ||
      (low < (uintptr_t)jt->stack_base() && high > (uintptr_t)(jt->stack_base() - jt->stack_size())) ||
      guest_entries == nullptr || guest_entries == env ||
      slots != sizeof(JNINativeInterface_) / sizeof(void*) ||
      ((uintptr_t)guest_entries & (sizeof(void*) - 1)) != 0 ||
      guest_entries == bamboo_host_table || guest_entries == &bamboo_env_table ||
      guest_entries == &bamboo_peer_table ||
      bamboo_contains_router(static_cast<const JNINativeInterface_*>(guest_entries))) return EINVAL;
  JNINativeInterface_* table = &bamboo_peer_table;
  if (paired) {
    bamboo_peer_owners = {owner, peer_tp};
    owner = (uintptr_t)&bamboo_peer_owners;
  } else {
    BambooLocalTable& local = bamboo_local_table;
    local.original = current_table;
    table = &local.view;
    memcpy(local.reserved, current_table, reserved);
    memcpy(table, local.reserved, reserved);
    memcpy((char*)table + reserved, (const char*)&bamboo_env_table + reserved,
           sizeof(*table) - reserved);
  }
  *route = {low, high, guest_entries, owner, active_context, slot_table, vm_array_cache};
  __atomic_store_n(&env->functions, table, __ATOMIC_RELEASE);
  return 0;
}

static int bamboo_change_slot_route(JNIEnv* env, uintptr_t low, uintptr_t high,
                            const void* guest_entries, size_t slots, void* const* active_context,
                            const gw_jni_route_slot_v1* slot_table, bool cache) {
  const bool remove = low == 0 && high == 0 && guest_entries == nullptr && slots == 0;
  if (remove ? (active_context != nullptr || slot_table != nullptr)
             : (active_context == nullptr || slot_table == nullptr)) return EINVAL;
  return bamboo_change_route(env, low, high, guest_entries, slots, false, 0, active_context, slot_table, cache);
}

extern "C" JNIEXPORT int JNICALL
JVM_BambooChangeSlotRouterV1(JNIEnv* env, uintptr_t low, uintptr_t high,
                            const void* guest_entries, size_t slots, void* const* active_context,
                            const gw_jni_route_slot_v1* slot_table) {
  return bamboo_change_slot_route(env, low, high, guest_entries, slots, active_context, slot_table, false);
}

extern "C" JNIEXPORT int JNICALL
JVM_BambooChangeArrayRouterV1(JNIEnv* env, uintptr_t low, uintptr_t high,
                            const void* guest_entries, size_t slots, void* const* active_context,
                            const gw_jni_route_slot_v1* slot_table) {
  return bamboo_change_slot_route(env, low, high, guest_entries, slots, active_context, slot_table, true);
}

extern "C" JNIEXPORT int JNICALL
JVM_BambooChangePeerRouterV1(JNIEnv* env, uintptr_t low, uintptr_t high,
                             const void* guest_entries, size_t slots, uintptr_t peer_tp) {
  return bamboo_change_route(env, low, high, guest_entries, slots, true, peer_tp);
}
#endif
