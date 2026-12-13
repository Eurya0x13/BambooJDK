#include "bambooVersion.h"
#include "bambooGuestLoader.h"
#include <pthread.h>
#if defined(__ANDROID__) && defined(__aarch64__)
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>

_Static_assert(GUEST_API_SIZE == 56 && sizeof(struct gw_loader_error) == 516 &&
               sizeof(struct gw_loader_library) == 16, "Guest loader ABI v1");

struct gw_host_runtime_config;
struct gw_jni_guest_stubs_v1 {
    uint32_t version, size;
    const void *stubs, *slots, *dispatch;
};
struct gw_jni_guest_stubs_v3 {
    struct gw_jni_guest_stubs_v1 base;
    void *enter, *leave;
};
_Static_assert(sizeof(struct gw_jni_guest_stubs_v3) == 48, "Guest stub ABI v3");
typedef const struct gw_jni_guest_stubs_v3 *(*GuestStubsV3)(void);
typedef const struct gw_loader_api_v1 *(*GuestQuery)(uint32_t, size_t);
typedef const struct gw_jni_guest_stubs_v1 *(*GuestStubs)(void);
typedef int (*GuestStart)(JNIEnv *, const struct gw_host_runtime_config *);
typedef int (*GuestShutdown)(void);
typedef int (*GuestDetach)(JNIEnv *);
typedef int (*GuestEnvRouter)(JNIEnv *, uintptr_t, uintptr_t, JNIEnv *, size_t);
typedef int (*GuestSetEnvRouter)(GuestEnvRouter);
struct gw_jni_route_slot_v1;
typedef int (*GuestSlotRouter)(JNIEnv *, uintptr_t, uintptr_t, JNIEnv *, size_t,
                                void *const *, const struct gw_jni_route_slot_v1 *);
typedef int (*GuestSetSlotRouter)(GuestSlotRouter);
extern int JNICALL JVM_BambooChangeSlotRouterV1(
    JNIEnv *, uintptr_t, uintptr_t, JNIEnv *, size_t, void *const *, const struct gw_jni_route_slot_v1 *);
extern int JNICALL JVM_BambooChangeArrayRouterV1(
    JNIEnv *, uintptr_t, uintptr_t, JNIEnv *, size_t, void *const *, const struct gw_jni_route_slot_v1 *);
typedef int (*GuestPeerRouter)(JNIEnv *, uintptr_t, uintptr_t, JNIEnv *, size_t, uintptr_t);
typedef int (*GuestSetPeerRouter)(GuestPeerRouter);
extern int JNICALL JVM_BambooChangePeerRouterV1(
    JNIEnv *, uintptr_t, uintptr_t, JNIEnv *, size_t, uintptr_t);
extern int JNICALL JVM_BambooChangeEnvRouterV1(
    JNIEnv *, uintptr_t, uintptr_t, JNIEnv *, size_t);
typedef jint (JNICALL *GuestExit)(JNIEnv *);
extern void JNICALL JVM_BambooSetGuestDetachV1(GuestDetach);
extern jint JNICALL JVM_BambooSetGuestExitV1(GuestExit);
extern jint JNICALL JVM_BambooExchangeGuestStubsV1(
    const struct gw_jni_guest_stubs_v1 *, const struct gw_jni_guest_stubs_v1 *);

// Serialize lifecycle and legacy ownership changes, never JNI dispatch.
// A bridge callback re-entering the lifecycle must fail instead of blocking.
static pthread_mutex_t guestLock = PTHREAD_MUTEX_INITIALIZER;
static const struct gw_jni_guest_stubs_v1 *guestStubs;
static int guestStarted;
#endif

// Install only into an empty slot and only remove the caller's own table.
JNIEXPORT jint JNICALL
BambooJDK_ExchangeGuestLoaderV1(const BambooGuestLoader *expected,
                                const BambooGuestLoader *next)
{
#if defined(__ANDROID__) && defined(__aarch64__)
    if (pthread_mutex_trylock(&guestLock)) return JNI_ERR;
#endif
    jint result = JVM_BambooExchangeGuestLoaderV1(expected, next);
#if defined(__ANDROID__) && defined(__aarch64__)
    pthread_mutex_unlock(&guestLock);
#endif
    return result;
}

#if BAMBOO_JAVA == 8
static jfieldID loadedID;
#endif
static jfieldID handleID;
static jfieldID jniVersionID;
static void *procHandle;

static jboolean initIDs(JNIEnv *env)
{
    if (__atomic_load_n(&handleID, __ATOMIC_ACQUIRE) == NULL) {
#if BAMBOO_JAVA == 8
        jclass nlClz = (*env)->FindClass(env, "java/lang/ClassLoader$NativeLibrary");
        if (!nlClz) return JNI_FALSE;
        jfieldID loaded = (*env)->GetFieldID(env, nlClz, "loaded", "Z");
        if (!loaded) return JNI_FALSE;
#else
        jclass nlClz =
            (*env)->FindClass(env, "jdk/internal/loader/NativeLibraries$NativeLibraryImpl");
#endif
        if (nlClz == 0)
            return JNI_FALSE;
        jfieldID handle = (*env)->GetFieldID(env, nlClz, "handle", "J");
        if (handle == 0)
            return JNI_FALSE;
        jfieldID version = (*env)->GetFieldID(env, nlClz, "jniVersion", "I");
        if (!version) return JNI_FALSE;
        void *process = getProcessHandle();
        // Loads of different names can race. Publish once, outside JNI calls.
        static pthread_mutex_t idsLock = PTHREAD_MUTEX_INITIALIZER;
        pthread_mutex_lock(&idsLock);
        if (__atomic_load_n(&handleID, __ATOMIC_RELAXED) == NULL) {
#if BAMBOO_JAVA == 8
            loadedID = loaded;
#endif
            procHandle = process;
            jniVersionID = version;
            __atomic_store_n(&handleID, handle, __ATOMIC_RELEASE);
        }
        pthread_mutex_unlock(&idsLock);
    }
    return JNI_TRUE;
}


#if defined(__ANDROID__) && defined(__aarch64__)
static void guestFailure(JNIEnv *env, const char *message)
{
    if ((*env)->ExceptionCheck(env)) return;
    // Diagnostics use the platform encoding, not JNI modified UTF-8.
    jstring text = JNU_NewStringPlatform(env, *message ? message : "Guest operation failed");
    if (text == NULL) return;
    jthrowable error = JNU_NewObjectByName(env, "java/lang/UnsatisfiedLinkError",
                                          "(Ljava/lang/String;)V", text);
    if (error != NULL) (*env)->Throw(env, error);
}

// Only libjava knows the Java field IDs and platform string helpers.
// Keep the first exception if a field store fails during publication.
static jboolean guestPublish(JNIEnv *env, jobject lib, jlong handle, jint version)
{
    if (!initIDs(env)) return JNI_FALSE;
    (*env)->SetIntField(env, lib, jniVersionID, version);
    if (!(*env)->ExceptionCheck(env)) (*env)->SetLongField(env, lib, handleID, handle);
#if BAMBOO_JAVA == 8
    if (!(*env)->ExceptionCheck(env)) (*env)->SetBooleanField(env, lib, loadedID, JNI_TRUE);
#endif
    jthrowable cause = (*env)->ExceptionOccurred(env);
    if (!cause) return JNI_TRUE;
    (*env)->ExceptionClear(env);
    (*env)->SetLongField(env, lib, handleID, 0);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->SetIntField(env, lib, jniVersionID, 0);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->Throw(env, cause);
    return JNI_FALSE;
}

static int startGuest(JNIEnv *env, void *bridge, const void *config)
{
    // HotSpot FindClass initializes the class. Run ProcessImpl's normal
    // SIGCHLD setup before any SDK call can snapshot signal dispositions.
    // The owner forwards initialization exceptions to the requester.
#if BAMBOO_JAVA == 8
    jclass process = (*env)->FindClass(env, "java/lang/UNIXProcess");
#else
    jclass process = (*env)->FindClass(env, "java/lang/ProcessImpl");
#endif
    if (!process) return EIO;
    (*env)->DeleteLocalRef(env, process);
    if ((*env)->ExceptionCheck(env)) return EIO;

    GuestQuery query = (GuestQuery)dlsym(bridge, "gw_loader_query");
    GuestStart start = (GuestStart)dlsym(bridge, "gw_host_runtime_start");
    GuestShutdown stop = (GuestShutdown)dlsym(bridge, "gw_host_runtime_shutdown");
    GuestDetach detach = (GuestDetach)dlsym(bridge, "gw_host_runtime_detach_v1");
    GuestStubs getV1 = (GuestStubs)dlsym(bridge, "gw_jni_get_guest_stubs_v1");
    GuestStubs getV2 = (GuestStubs)dlsym(bridge, "gw_jni_get_guest_stubs_v2");
    GuestStubsV3 getV3 = (GuestStubsV3)dlsym(bridge, "gw_jni_get_guest_stubs_v3");
    GuestStubsV3 getV5 = (GuestStubsV3)dlsym(bridge, "gw_jni_get_guest_stubs_v5");
    if (!query || !start || !stop || !getV1) return ENOSYS;

    const struct gw_loader_api_v1 *api = query(GW_LOADER_ABI_V1, GUEST_API_SIZE);
    if (!api || api->abi_version != GW_LOADER_ABI_V1 || api->struct_size < GUEST_API_SIZE ||
        !api->open || !api->find || !api->close || !api->owns_handle ||
        !api->module_state || !api->retire) return EPROTO;
    // A present getter is authoritative, including NULL (ordinary JNI).
    GuestStubsV3 latest = getV5 ? getV5 : getV3;
    const struct gw_jni_guest_stubs_v3 *wide = latest ? latest() : NULL;
    const struct gw_jni_guest_stubs_v1 *stubs = latest ? (wide ? &wide->base : NULL)
                                                      : (getV2 ? getV2() : getV1());
    if (stubs) {
        if (wide) {
            if (stubs->version != (getV5 ? 5u : 3u) || stubs->size != sizeof(*wide) ||
                !wide->enter || !wide->leave) return EPROTO;
        } else if (stubs->version != (getV2 ? 2u : 1u) || stubs->size != sizeof(*stubs)) {
            return EPROTO;
        }
        if (JVM_BambooExchangeGuestStubsV1(NULL, stubs) != JNI_OK) return EBUSY;
    }
    const BambooGuestRuntime runtime = {
#if BAMBOO_JAVA >= 21
        api, start, stop, JNU_GetStringPlatformCharsStrict,
#else
        api, start, stop, JNU_GetStringPlatformChars,
#endif
        JNU_ReleaseStringPlatformChars, guestPublish, guestFailure
    };
    // The SDK may opt into the resident VM callback before it creates any
    // carriers. A setter failure follows the same rollback as failed start.
    GuestSetEnvRouter offer = (GuestSetEnvRouter)dlsym(bridge, "gw_jni_set_env_router_v1");
    GuestSetPeerRouter peer = (GuestSetPeerRouter)dlsym(bridge, "gw_jni_set_peer_router_v1");
    int rc = offer ? offer(JVM_BambooChangeEnvRouterV1) : 0;
    if (!rc && peer) rc = peer(JVM_BambooChangePeerRouterV1);
    if (!rc && offer) {
        GuestSetSlotRouter offerSlots =
            (GuestSetSlotRouter)dlsym(bridge, "gw_jni_set_slot_router_v1");
        if (offerSlots) rc = offerSlots(JVM_BambooChangeSlotRouterV1);
        if (!rc && offerSlots) {
            GuestSetSlotRouter offerArrays =
                (GuestSetSlotRouter)dlsym(bridge, "gw_jni_set_array_router_v1");
            if (offerArrays) rc = offerArrays(JVM_BambooChangeArrayRouterV1);
        }
    }
    if (!rc) rc = JVM_BambooStartLoaderV1(env, &runtime, config);
    if (rc) {
        if (stubs && JVM_BambooExchangeGuestStubsV1(stubs, NULL) != JNI_OK) return EIO;
        return rc;
    }
    guestStubs = stubs;
    guestStarted = 1;
    if (detach) JVM_BambooSetGuestDetachV1(detach);
    return 0;
}

// guestLock is a try-only admission gate held by the requesting thread.
// The daemon never needs that lock. The condition mutex only protects a
// single synchronous handoff and is released for JNI, bridge calls and join.
typedef enum { GUEST_EXITED, GUEST_STARTING, GUEST_READY, GUEST_STOPPING } GuestState;
static pthread_mutex_t ownerLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ownerChanged = PTHREAD_COND_INITIALIZER;
static struct {
    pthread_t thread;
    JavaVM *vm;
    void *bridge;
    const void *config;
    GuestState state;
    int result;
    jthrowable failure;
    int lostFailure;
} guestOwner;

static int stopGuest(void)
{
    // In particular, EBUSY leaves the owner, loader and stubs available.
    int rc = JVM_BambooStopLoaderV1();
    if (!rc) {
        JVM_BambooSetGuestDetachV1(NULL);
        JVM_BambooSetGuestExitV1(NULL);
        if (guestStubs && JVM_BambooExchangeGuestStubsV1(guestStubs, NULL) != JNI_OK) rc = EIO;
    }
    return rc;
}

// Local references and JNIEnv never cross the pthread boundary.
static int captureGuestFailure(JNIEnv *env, int rc)
{
    if (!(*env)->ExceptionCheck(env)) return rc;
    jthrowable cause = (*env)->ExceptionOccurred(env);
    (*env)->ExceptionClear(env);
    guestOwner.failure = (*env)->NewGlobalRef(env, cause);
    (*env)->DeleteLocalRef(env, cause);
    if (!guestOwner.failure) {
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        guestOwner.lostFailure = 1;
        return ENOMEM;
    }
    return rc ? rc : EIO;
}

static void *guestOwnerMain(void *unused)
{
    JavaVM *vm = guestOwner.vm;
    JNIEnv *env = NULL;
    JavaVMAttachArgs args = { JNI_VERSION_1_8, "BambooGuestOwner", NULL };
    jint attached = (*vm)->AttachCurrentThreadAsDaemon(vm, (void **)&env, &args);
    int rc = attached == JNI_ENOMEM ? ENOMEM : EIO;
    if (attached == JNI_OK) {
        rc = startGuest(env, guestOwner.bridge, guestOwner.config);
        if (!rc && (*env)->ExceptionCheck(env)) {
            // Even a misbehaving successful start must not lose its exception.
            rc = captureGuestFailure(env, EIO);
            int rollback = stopGuest();
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
            if (rollback) rc = rollback;
        } else {
            rc = captureGuestFailure(env, rc);
        }
        while (JVM_BambooGuestLoaderStateV1() == BAMBOO_DIRECT) {
            pthread_mutex_lock(&ownerLock);
            guestOwner.result = rc;
            guestOwner.state = GUEST_READY;
            pthread_cond_signal(&ownerChanged);
            while (guestOwner.state != GUEST_STOPPING) {
                pthread_cond_wait(&ownerChanged, &ownerLock);
            }
            pthread_mutex_unlock(&ownerLock);
            rc = captureGuestFailure(env, stopGuest());
        }
        if ((*vm)->DetachCurrentThread(vm) != JNI_OK) rc = EIO;
    }

    pthread_mutex_lock(&ownerLock);
    guestOwner.result = rc;
    guestOwner.state = GUEST_EXITED;
    pthread_cond_signal(&ownerChanged);
    pthread_mutex_unlock(&ownerLock);
    return NULL;
}

static int guestRequest(JNIEnv *env, void *bridge, const void *config)
{
    JavaVM *vm = NULL;
    if ((*env)->ExceptionCheck(env) || (*env)->GetJavaVM(env, &vm) != JNI_OK) return EINVAL;
    if (bridge) {
        if (guestStarted) return EALREADY;
        if (JVM_BambooGuestLoaderStateV1()) return EBUSY;
    } else {
        if (JVM_BambooGuestLoaderStateV1() != BAMBOO_DIRECT) return EALREADY;
        if (vm != guestOwner.vm) return EINVAL;
        if (pthread_equal(pthread_self(), guestOwner.thread)) return EBUSY;
    }

    pthread_mutex_lock(&ownerLock);
    if (bridge) {
        guestOwner.vm = vm;
        guestOwner.bridge = bridge;
        guestOwner.config = config;
        guestOwner.state = GUEST_STARTING;
        int err = pthread_create(&guestOwner.thread, NULL, guestOwnerMain, NULL);
        if (err) {
            guestOwner.state = GUEST_EXITED;
            guestOwner.bridge = NULL;
            guestOwner.config = NULL;
            pthread_mutex_unlock(&ownerLock);
            return err;
        }
    } else {
        guestOwner.state = GUEST_STOPPING;
        pthread_cond_signal(&ownerChanged);
    }
    while (guestOwner.state == GUEST_STARTING || guestOwner.state == GUEST_STOPPING) {
        pthread_cond_wait(&ownerChanged, &ownerLock);
    }
    // No borrowed bootstrap pointers survive the return to the caller.
    guestOwner.bridge = NULL;
    guestOwner.config = NULL;
    int exited = guestOwner.state == GUEST_EXITED;
    int rc = guestOwner.result;
    jthrowable failure = guestOwner.failure;
    int lost = guestOwner.lostFailure;
    guestOwner.failure = NULL;
    guestOwner.lostFailure = 0;
    pthread_mutex_unlock(&ownerLock);

    if (exited && pthread_join(guestOwner.thread, NULL)) rc = EIO;
    if (failure) {
        if ((*env)->Throw(env, failure) != JNI_OK) rc = EIO;
        (*env)->DeleteGlobalRef(env, failure);
    } else if (lost) {
        JNU_ThrowOutOfMemoryError(env, "Cannot retain Guest lifecycle exception");
    }
    return rc;
}

JNIEXPORT jint JNICALL
BambooJDK_StartGuestV1(JNIEnv *env, void *bridge, const void *config)
{
    if (!env || !bridge || bridge == RTLD_NEXT || !config) return EINVAL;
    if (pthread_mutex_trylock(&guestLock)) return EBUSY;
    int rc = guestRequest(env, bridge, config);
    pthread_mutex_unlock(&guestLock);
    return rc;
}

JNIEXPORT jint JNICALL
BambooJDK_StopGuestV1(JNIEnv *env)
{
    if (!env) return EINVAL;
    if (pthread_mutex_trylock(&guestLock)) return EBUSY;
    int rc = guestRequest(env, NULL, NULL);
    pthread_mutex_unlock(&guestLock);
    return rc;
}

// The host must first close admission and ensure even shutdown hooks will
// make no new Guest calls. This request applies only to DestroyJavaVM.
JNIEXPORT jint JNICALL
BambooJDK_ArmGuestExitV1(JNIEnv *env)
{
    if (!env) return EINVAL;
    if (pthread_mutex_trylock(&guestLock)) return EBUSY;
    JavaVM *vm = NULL;
    int rc;
    if ((*env)->ExceptionCheck(env) || (*env)->GetJavaVM(env, &vm) != JNI_OK) {
        rc = EINVAL;
    } else if (JVM_BambooGuestLoaderStateV1() != BAMBOO_DIRECT) {
        rc = EALREADY;
    } else if (vm != guestOwner.vm) {
        rc = EINVAL;
    } else if (pthread_equal(pthread_self(), guestOwner.thread)) {
        rc = EBUSY;
    } else {
        rc = JVM_BambooSetGuestExitV1(BambooJDK_StopGuestV1) == JNI_OK ? 0 : EALREADY;
    }
    pthread_mutex_unlock(&guestLock);
    return rc;
}
#endif
