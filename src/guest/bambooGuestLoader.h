// Internal libjava / HotSpot interface. All entry points run in JNI native state.
#ifndef SHARE_INCLUDE_BAMBOOGUESTLOADER_H
#define SHARE_INCLUDE_BAMBOOGUESTLOADER_H
#include "jni.h"
#include <stddef.h>
#include <stdint.h>

// Use android-jni's public declarations when building with its SDK. The
// standalone JDK build needs only this prefix through the V1 retire slot.
#if __has_include("loader_backend.h")
#include "loader_backend.h"
#else
enum { GW_LOADER_ABI_V1 = 1, GW_OPEN_AUTO = 0, GW_LOADER_PATH = 4096,
       GW_ERROR = -1, GW_PASS = 0, GW_OK = 1, GW_NOT_FOUND = 2,
       GW_E_LOAD = 6, GW_MODULE_LIVE = 2 };
struct gw_loader_error { int code; char message[512]; };
struct gw_loader_library { uint64_t handle; jint jni_version; };
struct gw_loader_api_v1 {
    uint32_t abi_version, struct_size;
    int (*open)(JNIEnv *, const char *, uint32_t, struct gw_loader_library *,
                struct gw_loader_error *);
    int (*find)(JNIEnv *, uint64_t, const char *, const char *, void **,
                struct gw_loader_error *);
    int (*close)(JNIEnv *, uint64_t, struct gw_loader_error *);
    int (*owns_handle)(uint64_t);
    int (*module_state)(uint64_t);
    int (*retire)(JNIEnv *, uint64_t, struct gw_loader_error *);
};
#endif

#define GUEST_API_SIZE (offsetof(struct gw_loader_api_v1, retire) + sizeof(void *))

#ifdef __cplusplus
extern "C" {
#endif

// Optional glibc-worker integration. The embedder owns this immutable
// table and must quiesce native loading before installation and removal.
typedef struct {
    jint version;
    jint size;
    jint (*load)(JNIEnv *, jobject, jstring, jboolean);
    jint (*owns)(jlong);
    jlong (*find)(JNIEnv *, jlong, jstring, jstring);
    void (*unload)(JNIEnv *, jlong);
} BambooGuestLoader;

struct gw_host_runtime_config;
typedef struct {
    const struct gw_loader_api_v1 *api;
    int (*start)(JNIEnv *, const struct gw_host_runtime_config *);
    int (*shutdown)(void);
    const char *(*path)(JNIEnv *, jstring, jboolean *);
    void (*release)(JNIEnv *, jstring, const char *);
    jboolean (*publish)(JNIEnv *, jobject, jlong, jint);
    void (*failure)(JNIEnv *, const char *);
} BambooGuestRuntime;

enum { BAMBOO_EMPTY, BAMBOO_LEGACY, BAMBOO_DIRECT };
JNIEXPORT jint JNICALL JVM_BambooGuestLoaderStateV1(void);
JNIEXPORT jint JNICALL JVM_BambooExchangeGuestLoaderV1(
    const BambooGuestLoader *expected, const BambooGuestLoader *next);
JNIEXPORT jint JNICALL JVM_BambooStartLoaderV1(
    JNIEnv *, const BambooGuestRuntime *, const struct gw_host_runtime_config *);
JNIEXPORT jint JNICALL JVM_BambooStopLoaderV1(void);

// Load returns GW_PASS, GW_OK or GW_ERROR. Find and unload return false
// only for platform handles. A handled symbol miss has a zero result.
JNIEXPORT jint JNICALL JVM_BambooLoadGuestV1(JNIEnv *, jobject, jstring, jboolean);
JNIEXPORT jboolean JNICALL JVM_BambooFindGuestV1(JNIEnv *, jlong, jstring, jlong *);
JNIEXPORT jboolean JNICALL JVM_BambooUnloadGuestV1(JNIEnv *, jlong);

#ifdef __cplusplus
}
#endif
#endif
