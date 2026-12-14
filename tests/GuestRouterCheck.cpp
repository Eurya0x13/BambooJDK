// Exercise the production AArch64 router with this JDK's actual JNI layout.
// Only the thread accessors normally supplied by HotSpot are simulated.
#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <jni.h>
#include <pthread.h>
#include <ucontext.h>

using address = unsigned char*;
constexpr size_t in_bytes(size_t value) { return value; }

struct JavaThread {
    struct BambooEnvRoute {
        uintptr_t low, high;
        const void* guest_entries;
        uintptr_t owner_tp;
        void* const* active_context;
        const void* slot_table;
        bool vm_array_cache;
    };
    address base;
    size_t size;
    JNIEnv env;
    BambooEnvRoute route;

    static JavaThread* current_or_null();
    bool is_Java_thread() { return true; }
    address stack_base() { return base; }
    size_t stack_size() { return size; }
    JNIEnv* jni_environment() { return &env; }
    BambooEnvRoute* bamboo_env_route() { return &route; }
    static constexpr size_t stack_base_offset() { return offsetof(JavaThread, base); }
    static constexpr size_t stack_size_offset() { return offsetof(JavaThread, size); }
    static constexpr size_t jni_environment_offset() { return offsetof(JavaThread, env); }
    static constexpr size_t bamboo_env_route_offset() { return offsetof(JavaThread, route); }
};
using Thread = JavaThread;
static thread_local JavaThread jt;
JavaThread* JavaThread::current_or_null() { return &jt; }

#define __ANDROID__ 1
#define AARCH64 1
#include "router.inc"

static constexpr size_t slots = sizeof(JNINativeInterface_) / sizeof(void*);
static JNINativeInterface_ host, guest;
static gw_jni_route_slot_v1 descriptors[slots];
alignas(16) static unsigned char guest_stack[65536];
static int data, caps, other_caps;

static jint host_version(JNIEnv*) { return 1; }
static jint intercepted(JNIEnv*) { return 2; }
static jint guest_version(JNIEnv* env) {
    assert(env == &jt.env && env->functions->reserved3 == &other_caps);
    return 3;
}

static int install() {
    uintptr_t low = (uintptr_t)guest_stack;
    static thread_local void* active;
    return JVM_BambooChangeArrayRouterV1(&jt.env, low, low + sizeof(guest_stack),
                                         &guest, slots, &active, descriptors);
}
static int withdraw() {
    return JVM_BambooChangeArrayRouterV1(&jt.env, 0, 0, nullptr, 0, nullptr, nullptr);
}
static void on_guest_stack() { assert(jt.env.GetVersion() == 3); }

static void init_thread() {
    pthread_attr_t attr;
    void* stack;
    assert(pthread_getattr_np(pthread_self(), &attr) == 0);
    assert(pthread_attr_getstack(&attr, &stack, &jt.size) == 0);
    pthread_attr_destroy(&attr);
    jt.base = (address)stack + jt.size;
    jt.env.functions = &host;
}

static void* second_thread(void* first) {
    init_thread();
    assert(install() == 0);
    assert(jt.env.functions != first && !jt.env.functions->reserved3);
    const_cast<JNINativeInterface_*>(jt.env.functions)->reserved3 = &caps;
    assert(withdraw() == 0 && jt.env.functions->reserved3 == &caps);
    return nullptr;
}

int main() {
    init_thread();
    host.GetVersion = host_version;
    guest.GetVersion = guest_version;
    bamboo_host_table = &host;
    assert(install() == 0 && jt.route.vm_array_cache);
    auto cached = jt.env.functions->GetVersion;
    assert(cached(&jt.env) == 1);
    assert(withdraw() == 0 && jt.env.functions == &host && !jt.route.vm_array_cache);

    JNINativeInterface_ copy = host;
    copy.reserved2 = &data;
    copy.reserved3 = &caps;
    jt.env.functions = &copy;
    // Never accept an interceptor, even in the last version-specific slot.
    for (size_t i = 4; i < slots; ++i) {
        memcpy((char*)&copy + i * sizeof(void*), &cached, sizeof(cached));
        assert(install() == EBUSY && !jt.route.guest_entries && jt.env.functions == &copy);
        memcpy((char*)&copy + i * sizeof(void*), (char*)&host + i * sizeof(void*), sizeof(void*));
    }
    assert(install() == 0 && install() == EBUSY);
    assert(JVM_BambooChangePeerRouterV1(&jt.env, 0, 0, nullptr, 0, 0) == ENOENT);
    assert(jt.env.functions->reserved2 == &data && jt.env.functions->reserved3 == &caps);
    assert(withdraw() == 0 && jt.env.functions == &copy && cached(&jt.env) == 1);
    assert(withdraw() == ENOENT);

    assert(install() == 0);
    auto* view = const_cast<JNINativeInterface_*>(jt.env.functions);
    view->reserved3 = &other_caps;
    pthread_t other;
    assert(pthread_create(&other, nullptr, second_thread, view) == 0);
    assert(pthread_join(other, nullptr) == 0);
    assert(view->reserved3 == &other_caps && copy.reserved3 == &caps && !host.reserved3);

    // LWJGL can copy the active table again. Neither the Host dispatcher
    // nor the Guest dispatcher may rely on the address of our view.
    JNINativeInterface_ again = *view;
    jt.env.functions = &again;
    assert(bamboo_contains_router(&again));
    host.GetVersion = intercepted;
    assert(jt.env.GetVersion() == 2 && cached(&jt.env) == 2);
    ucontext_t from, to;
    assert(getcontext(&to) == 0);
    to.uc_stack = {guest_stack, 0, sizeof(guest_stack)};
    to.uc_link = &from;
    makecontext(&to, on_guest_stack, 0);
    assert(swapcontext(&from, &to) == 0);
    assert(withdraw() == 0 && !bamboo_contains_router(jt.env.functions));
    assert(jt.env.functions->reserved2 == &data && jt.env.functions->reserved3 == &other_caps);
    assert(cached(&jt.env) == 2 && jt.env.GetVersion() == 2);
    assert(install() == 0 && withdraw() == 0 && jt.env.GetVersion() == 2);
    printf("PASS JDK %d, %zu JNI functions, copied tables and carrier teardown\n",
           BAMBOO_JAVA, slots - 4);
}
