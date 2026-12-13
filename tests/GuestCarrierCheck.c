// Compile the actual libjava negotiation against a minimal host JNI table.
// No JVM, SDK, Android device or live native library is required.
#include <assert.h>
#include <dlfcn.h>
#include <errno.h>
#include <jni.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *lookup(void *, const char *);
static const char *path(JNIEnv *e, jstring name, jboolean *copy) { abort(); }
static void release(JNIEnv *e, jstring name, const char *s) { abort(); }
#define JNU_GetStringPlatformChars path
#define JNU_GetStringPlatformCharsStrict path
#define JNU_ReleaseStringPlatformChars release
#define JNU_NewStringPlatform(...) (abort(), (jstring)NULL)
#define JNU_NewObjectByName(...) (abort(), (jthrowable)NULL)
#define JNU_ThrowOutOfMemoryError(...) abort()
#define getProcessHandle() (abort(), (void *)NULL)
#define dlsym lookup
#define __ANDROID__ 1
#define __aarch64__ 1
#include "runtime.inc"

static struct gw_jni_guest_stubs_v5 stubs = {5, 48, &stubs, &stubs, &stubs, &stubs, &stubs};
static const struct gw_jni_guest_stubs_v5 *published;
static GuestDetach registered_detach;
static const char *missing;
static int empty, offers, starts, offer_error, start_error, stop_error;

static const struct gw_jni_guest_stubs_v5 *get_stubs(void) {
    return empty ? NULL : &stubs;
}
static int detach(JNIEnv *env) { return 0; }
static int start(JNIEnv *env, const struct gw_host_runtime_config *config) {
    assert(published == &stubs && offers && !offer_error);
    starts++;
    return start_error;
}
static int shutdown_guest(void) { return stop_error; }
static int offer(GuestSlotRouter slots, GuestSlotRouter arrays, GuestPeerRouter peer) {
    assert(slots == JVM_BambooChangeSlotRouterV1 && arrays == JVM_BambooChangeArrayRouterV1);
    assert(peer == JVM_BambooChangePeerRouterV1);
    offers++;
    return offer_error;
}
static int unused_handle(uint64_t handle) { abort(); }
static int unused_open(JNIEnv *e, const char *s, uint32_t flags, struct gw_loader_library *lib,
                       struct gw_loader_error *error) { abort(); }
static int unused_find(JNIEnv *e, uint64_t handle, const char *name, const char *signature,
                       void **entry, struct gw_loader_error *error) { abort(); }
static int unused_close(JNIEnv *e, uint64_t handle, struct gw_loader_error *error) { abort(); }
static const struct gw_loader_api_v1 *query(uint32_t version, size_t size) {
    static const struct gw_loader_api_v1 api = {
        GW_LOADER_ABI_V1, GUEST_API_SIZE, unused_open, unused_find, unused_close,
        unused_handle, unused_handle, unused_close
    };
    assert(version == api.abi_version && size == api.struct_size);
    return &api;
}
static void *lookup(void *bridge, const char *name) {
    if (missing && !strcmp(name, missing)) return NULL;
    if (!strcmp(name, "gw_loader_query")) return query;
    if (!strcmp(name, "gw_host_runtime_start")) return start;
    if (!strcmp(name, "gw_host_runtime_shutdown")) return shutdown_guest;
    if (!strcmp(name, "gw_host_runtime_detach_v1")) return detach;
    if (!strcmp(name, "gw_jni_get_guest_stubs_v5")) return get_stubs;
    if (!strcmp(name, "gw_jni_set_carrier_router_v1")) return offer;
    abort(); // Any additional negotiation is unexpected.
}

jint JVM_BambooExchangeGuestStubsV1(const struct gw_jni_guest_stubs_v5 *expected,
                                    const struct gw_jni_guest_stubs_v5 *next) {
    assert(expected == published && !!expected != !!next);
    published = next;
    return JNI_OK;
}
jint JVM_BambooStartLoaderV1(JNIEnv *env, const BambooGuestRuntime *rt,
                             const struct gw_host_runtime_config *config) {
    return rt->start(env, config);
}
jint JVM_BambooStopLoaderV1(void) { return shutdown_guest(); }
void JVM_BambooSetGuestDetachV1(GuestDetach fn) { registered_detach = fn; }
jint JVM_BambooSetGuestExitV1(GuestExit fn) { assert(!fn); return JNI_OK; }
jint JVM_BambooGuestLoaderStateV1(void) { abort(); }
#define SLOT_ARGS JNIEnv *env, uintptr_t lo, uintptr_t hi, const void *entries, size_t slots, \
                  void *const *ctx, const struct gw_jni_route_slot_v1 *table
int JVM_BambooChangeSlotRouterV1(SLOT_ARGS) { abort(); }
int JVM_BambooChangeArrayRouterV1(SLOT_ARGS) { abort(); }
int JVM_BambooChangePeerRouterV1(JNIEnv *env, uintptr_t lo, uintptr_t hi, const void *entries,
                                  size_t slots, uintptr_t tp) { abort(); }

static jclass find_class(JNIEnv *env, const char *name) {
    assert(!strcmp(name, BAMBOO_JAVA == 8 ? "java/lang/UNIXProcess" : "java/lang/ProcessImpl"));
    return (jclass)&stubs;
}
static void delete_ref(JNIEnv *env, jobject ref) {}
static jboolean no_exception(JNIEnv *env) { return JNI_FALSE; }

int main(void) {
    static struct JNINativeInterface_ table = {
        .FindClass = find_class, .DeleteLocalRef = delete_ref, .ExceptionCheck = no_exception
    };
    JNIEnv env = &table;
    const char *required[] = {"gw_jni_set_carrier_router_v1", "gw_jni_get_guest_stubs_v5",
                              "gw_host_runtime_detach_v1", "gw_loader_query",
                              "gw_host_runtime_start", "gw_host_runtime_shutdown"};
    for (size_t i = 0; i < sizeof(required) / sizeof(*required); i++) {
        missing = required[i];
        assert(startGuest(&env, &table, &table) == ENOSYS);
    }
    missing = NULL;
    empty = 1;
    assert(startGuest(&env, &table, &table) == EPROTO);
    empty = 0;
    stubs.version = 3;
    assert(startGuest(&env, &table, &table) == EPROTO);
    stubs.version = 5;
    assert(!offers && !starts && !published);
    offer_error = EINVAL;
    assert(startGuest(&env, &table, &table) == EINVAL);
    assert(offers == 1 && !starts && !published && !registered_detach);
    offer_error = 0;
    start_error = EIO;
    assert(startGuest(&env, &table, &table) == EIO);
    assert(offers == 2 && starts == 1 && !published && !registered_detach);
    start_error = 0;
    assert(startGuest(&env, &table, &table) == 0);
    assert(offers == 3 && starts == 2 && registered_detach == detach);
    stop_error = EBUSY;
    assert(stopGuest() == EBUSY && published == &stubs && registered_detach == detach);
    stop_error = 0;
    assert(stopGuest() == 0 && !published && !registered_detach);
    puts("PASS mandatory carrier registration, rollback, busy Stop and retry");
}
