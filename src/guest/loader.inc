// JNI library routing for ClassLoader. The ordinary os::dll_* functions
// serve VM libraries and agents too. They never receive Guest handles.

#include "bambooGuestLoader.h"
#include "bambooVersion.h"
#if BAMBOO_JAVA == 8
#include "prims/jvm.h"
#else
#include "jvm.h"
#endif
#include "runtime/os.hpp"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#if defined(__ANDROID__) && defined(AARCH64)
void bamboo_start_array_cache();
void bamboo_stop_array_cache();
#endif

static pthread_mutex_t loader_lock = PTHREAD_MUTEX_INITIALIZER;
static const BambooGuestLoader* legacy_loader;
static BambooGuestRuntime runtime_api;
static bool active;
static bool changing;
static unsigned int readers;

// Snapshot the selected route and pin the legacy table across callbacks.
// No lock is held over JNI, the bridge, or recursive ClassLoader activity.
// The direct SDK stays mapped for the VM lifetime. Even after Stop, its
// pure tag predicate must prevent stale handles from reaching Bionic.
class BambooGuestAccess : public StackObj {
 public:
  const BambooGuestLoader* legacy;
  const BambooGuestRuntime* direct;
  bool running;
  bool stopping;

  BambooGuestAccess() {
    pthread_mutex_lock(&loader_lock);
    legacy = legacy_loader;
    direct = runtime_api.api != nullptr ? &runtime_api : nullptr;
    running = active;
    stopping = active && changing;
    if (legacy != nullptr || running) ++readers;
    pthread_mutex_unlock(&loader_lock);
  }

  ~BambooGuestAccess() {
    if (legacy != nullptr || running) {
      pthread_mutex_lock(&loader_lock);
      --readers;
      pthread_mutex_unlock(&loader_lock);
    }
  }

  bool owns(jlong handle) const {
    return legacy != nullptr && legacy->owns(handle);
  }

  bool tagged(jlong handle) const {
    return direct != nullptr && direct->api->owns_handle((uint64_t)handle);
  }
};

JNIEXPORT jint JNICALL JVM_BambooGuestLoaderStateV1() {
  pthread_mutex_lock(&loader_lock);
  jint state = active ? BAMBOO_DIRECT : legacy_loader != nullptr ? BAMBOO_LEGACY : BAMBOO_EMPTY;
  pthread_mutex_unlock(&loader_lock);
  return state;
}

JNIEXPORT jint JNICALL JVM_BambooExchangeGuestLoaderV1(const BambooGuestLoader* expected,
                                                       const BambooGuestLoader* next) {
  if ((expected == nullptr) == (next == nullptr)) return JNI_ERR;
  if (next != nullptr && (next->version != 1 || next->size != sizeof(*next) ||
      !next->load || !next->owns || !next->find || !next->unload)) return JNI_ERR;
  pthread_mutex_lock(&loader_lock);
  bool allowed = !changing && !active && readers == 0 && legacy_loader == expected;
  if (allowed) legacy_loader = next;
  pthread_mutex_unlock(&loader_lock);
  return allowed ? JNI_OK : JNI_ERR;
}

JNIEXPORT jint JNICALL JVM_BambooStartLoaderV1(JNIEnv* env, const BambooGuestRuntime* runtime,
                                               const gw_host_runtime_config* config) {
  if (!env || !config || !runtime || !runtime->start || !runtime->shutdown ||
      !runtime->path || !runtime->release || !runtime->publish || !runtime->failure) return EINVAL;
  const gw_loader_api_v1* api = runtime->api;
  if (!api || api->abi_version != GW_LOADER_ABI_V1 || api->struct_size < GUEST_API_SIZE ||
      !api->open || !api->find || !api->close || !api->owns_handle ||
      !api->module_state || !api->retire) return EPROTO;
  pthread_mutex_lock(&loader_lock);
  if (changing || legacy_loader != nullptr || runtime_api.api != nullptr) {
    pthread_mutex_unlock(&loader_lock);
    return EBUSY;
  }
  changing = true;
  pthread_mutex_unlock(&loader_lock);
  int rc = runtime->start(env, config);
#if defined(__ANDROID__) && defined(AARCH64)
  if (rc == 0) bamboo_start_array_cache();
#endif
  pthread_mutex_lock(&loader_lock);
  if (rc == 0) {
    runtime_api = *runtime;
    active = true;
  }
  changing = false;
  pthread_mutex_unlock(&loader_lock);
  return rc;
}

JNIEXPORT jint JNICALL JVM_BambooStopLoaderV1() {
  pthread_mutex_lock(&loader_lock);
  if (!active || changing || readers != 0) {
    pthread_mutex_unlock(&loader_lock);
    return EBUSY;
  }
  changing = true;
  pthread_mutex_unlock(&loader_lock);
  int rc = runtime_api.shutdown();
#if defined(__ANDROID__) && defined(AARCH64)
  if (rc == 0) bamboo_stop_array_cache();
#endif
  pthread_mutex_lock(&loader_lock);
  if (rc == 0) active = false;
  changing = false;
  pthread_mutex_unlock(&loader_lock);
  return rc;
}

static void rollback(JNIEnv* env, const gw_loader_api_v1* api, uint64_t handle) {
  jthrowable cause = env->ExceptionOccurred();
  if (cause != nullptr) env->ExceptionClear();
  gw_loader_error error = {};
  if (api->retire(env, handle, &error) != GW_OK) {
    fprintf(stderr, "BambooJDK: Guest rollback failed for %llx, discard process\n",
            (unsigned long long)handle);
  }
  if (cause != nullptr) {
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->Throw(cause);
  }
}

jint os::dll_load_jni(JNIEnv* env, jobject lib, jstring name, jboolean throw_if_fail) {
  BambooGuestAccess guest;
  if (guest.legacy != nullptr) {
    jint status = guest.legacy->load(env, lib, name, throw_if_fail);
    return env->ExceptionCheck() ? GW_ERROR : status;
  }
  if (!guest.running) return GW_PASS;
  const BambooGuestRuntime* rt = guest.direct;
  if (guest.stopping) {
    rt->failure(env, "Guest loader is stopping");
    return GW_ERROR;
  }
  const char* path = rt->path(env, name, nullptr);
  if (path == nullptr) return GW_ERROR;
  if (!*path || strlen(path) >= GW_LOADER_PATH) {
    rt->release(env, name, path);
    rt->failure(env, "Invalid native library path");
    return GW_ERROR;
  }

  // AUTO alone classifies the image. A successful open has already run
  // JNI_OnLoad through the bridge and returned its checked JNI version.
  gw_loader_library image = {};
  gw_loader_error error = {};
  int status = rt->api->open(env, path, GW_OPEN_AUTO, &image, &error);
  rt->release(env, name, path);
  if (status != GW_OK) {
    if (env->ExceptionCheck()) return GW_ERROR;
    if (status == GW_PASS) return GW_PASS;
    if (throw_if_fail || error.code != GW_E_LOAD) rt->failure(env, error.message);
    return GW_ERROR;
  }
  if (!guest.tagged((jlong)image.handle)) {
    rt->failure(env, "Invalid Guest library handle");
    return GW_ERROR;
  }
  if (env->ExceptionCheck() || !rt->publish(env, lib, (jlong)image.handle, image.jni_version)) {
    rollback(env, rt->api, image.handle);
    return GW_ERROR;
  }
  return GW_OK;
}

jlong os::dll_lookup_jni(JNIEnv* env, const BambooGuestAccess& guest, jlong handle,
                         jstring name, jstring descriptor) {
  if (guest.legacy != nullptr) {
    return guest.legacy->find(env, handle, name, descriptor);
  }
  const BambooGuestRuntime* rt = guest.direct;
  if (!guest.running || guest.stopping || rt->api->module_state(handle) != GW_MODULE_LIVE) {
    rt->failure(env, "Guest library is stale or closing");
    return 0;
  }
  const char* symbol = env->GetStringUTFChars(name, nullptr);
  if (symbol == nullptr) return 0;
  const char* sig = env->GetStringUTFChars(descriptor, nullptr);
  void* entry = nullptr;
  if (sig != nullptr) {
    // Only the typed SDK resolver may produce a callable Host trampoline.
    // A miss must allow ClassLoader and the short/long JNI search to continue.
    gw_loader_error error = {};
    int status = rt->api->find(env, handle, symbol, sig, &entry, &error);
    env->ReleaseStringUTFChars(descriptor, sig);
    if (status != GW_OK) entry = nullptr;
    if (status != GW_NOT_FOUND && (status != GW_OK || entry == nullptr)) {
      rt->failure(env, error.message);
    }
  }
  env->ReleaseStringUTFChars(name, symbol);
  return env->ExceptionCheck() ? 0 : (jlong)(uintptr_t)entry;
}

jboolean os::dll_unload_jni(JNIEnv* env, jlong handle) {
  BambooGuestAccess guest;
  if (guest.owns(handle)) {
    guest.legacy->unload(env, handle);
    return JNI_TRUE;
  }
  if (!guest.tagged(handle)) return JNI_FALSE;
  if (!guest.running) {
    guest.direct->failure(env, "Guest loader has stopped");
    return JNI_TRUE;
  }
  // The backend owns JNI_OnUnload, including deferred retirement while
  // borrowed. Never retry a one-shot notification through dlclose.
  gw_loader_error error = {};
  if (guest.direct->api->retire(env, handle, &error) != GW_OK) {
    guest.direct->failure(env, error.message);
  }
  return JNI_TRUE;
}

// Called from libjava in native state. Bridge callbacks may reenter JNI.
// In particular these cannot be JVM_LEAF or run under a VM-state transition.
JNIEXPORT jint JNICALL JVM_BambooLoadGuestV1(JNIEnv* env, jobject lib, jstring name, jboolean fail) {
  return os::dll_load_jni(env, lib, name, fail);
}

JNIEXPORT jboolean JNICALL JVM_BambooFindGuestV1(JNIEnv* env, jlong handle, jstring name, jlong* entry) {
  BambooGuestAccess guest;
  *entry = 0;
  if (!guest.owns(handle)) {
    if (!guest.tagged(handle)) return JNI_FALSE;
    if (!guest.running) {
      guest.direct->failure(env, "Guest loader has stopped");
      return JNI_TRUE;
    }
  }
  // Only NativeLookup's exact String carries a scoped method descriptor.
  // In particular, never resolve a raw symbol for a descriptorless lookup.
  jstring descriptor = JVM_BambooNativeSignature(env, name);
  if (descriptor != nullptr) {
    *entry = os::dll_lookup_jni(env, guest, handle, name, descriptor);
  }
  return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL JVM_BambooUnloadGuestV1(JNIEnv* env, jlong handle) {
  return os::dll_unload_jni(env, handle);
}
