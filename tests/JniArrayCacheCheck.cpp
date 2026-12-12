// Compile the patched HotSpot allocator and JNI macros with host stand-ins for GC handles,
// ArrayAccess and C-heap allocation. The test runner supplies the extracted .inc files.
#include <cerrno>
#include <pthread.h>
#include <cassert>
#include <cstdint>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <vector>
#include <thread>
#include <algorithm>
#define AARCH64 1
#define __ANDROID__ 1
using jbyte = signed char;
using jboolean = unsigned char;
using jint = int;
struct JavaThread {
  bool vm_array_cache;
  JavaThread* bamboo_env_route() { return this; }
};
using JNIEnv = JavaThread;
static std::atomic<int> live{0}, fail{0}, stall{0};
static void* alloc(size_t n) {
  if (fail.load() > 0 && fail.fetch_sub(1) > 0) return nullptr;
  if (n == 7000000 && stall == 1) {
    stall = 2;
    while (stall == 2) std::this_thread::yield();
  }
  auto p = malloc(n);
  if (p) ++live;
  return p;
}
#define NEW_C_HEAP_ARRAY_RETURN_NULL(T, len, tag) static_cast<T*>(alloc((len) * sizeof(T)))
static void FreeHeap(void* p) {
  assert(p);
  --live;
  free(p);
}
#undef assert
#define assert(cond, ...)                           \
  do {                                              \
    if (!(cond)) {                                  \
      fprintf(stderr, "%d: %s\n", __LINE__, #cond); \
      abort();                                      \
    }                                               \
  } while (0)
#include "pool.inc"
struct Arr {
  int n;
  void* data;
  int length() { return n; }
};
using typeArrayOop = Arr*;
struct JNIHandles {
  static Arr* resolve_non_null(Arr* a) { return a; }
};
struct typeArrayOopDesc {
  template <class T>
  static int element_offset(int i) {
    return i;
  }
};
template <class = void>
struct ArrayAccess {
  template <class T>
  static void arraycopy_to_native(Arr* a, int, T* p, int n) {
    memcpy(p, a->data, n * sizeof(T));
  }
  template <class T>
  static void arraycopy_from_native(T* p, Arr* a, int, int n) {
    memcpy(a->data, p, n * sizeof(T));
  }
};
#define JNI_ENTRY_NO_PRESERVE(type, fn) \
  type fn {                             \
    [[maybe_unused]] JavaThread* thread = env;
#define JNI_END }
#define JNI_COMMIT 1
#define JNI_ABORT 2
#define JNI_TRUE 1
#define JNI_FALSE 0
void* get_bad_address() {
  return (void*)0x123000;
}
#include "macros.inc"
#define MAKE(T, N)                                                   \
  using T##Array = Arr*;                                             \
  DEFINE_GETSCALARARRAYELEMENTS(ignore, T, N, tag, (void)0, (void)0) \
  DEFINE_RELEASESCALARARRAYELEMENTS(ignore, T, N, tag, (void)0, (void)0)
using jchar = unsigned short;
using jshort = short;
using jlong = long;
using jfloat = float;
using jdouble = double;
MAKE(jint, Int)
MAKE(jbyte, Byte)
MAKE(jboolean, Boolean)
MAKE(jchar, Char)
MAKE(jshort, Short)
MAKE(jlong, Long)
MAKE(jfloat, Float)
MAKE(jdouble, Double)

// Exercise the real CheckJNI wrapper. Fail the second allocation only,
// after the unchecked Get has already returned a buffer.
static jint* original;
static int guard_attempts, aborts;
static void* check_jni_wrap_copy_array(JavaThread*, Arr*, void* copy) {
  original = static_cast<jint*>(copy);
  ++guard_attempts;
  return nullptr;
}
static void check_abort(JNIEnv* env, jintArray array, jint* copy, jint mode) {
  assert(copy == original && mode == JNI_ABORT);
  ++aborts;
  jni_ReleaseIntArrayElements(env, array, copy, mode);
}
static struct {
  decltype(&jni_GetIntArrayElements) GetIntArrayElements = jni_GetIntArrayElements;
  decltype(&jni_ReleaseIntArrayElements) ReleaseIntArrayElements = check_abort;
} unchecked;
#define JNI_ENTRY_CHECKED(type, fn) type fn { JavaThread* thr = env;
#define IN_VM(code)
#define functionEnter(thr)
#define functionExit(thr)
#define UNCHECKED() (&unchecked)
#include "checked.inc"
WRAPPER_GetScalarArrayElements(T_INT, jint, Int)
#undef UNCHECKED
#undef functionExit
#undef functionEnter
#undef IN_VM
#undef JNI_ENTRY_CHECKED

// Exercise the production loader's Start and Stop functions with mock SDK callbacks.
#define JNIEXPORT
#define JNICALL
struct BambooGuestLoader {};
struct gw_host_runtime_config {};
constexpr int GW_LOADER_ABI_V1 = 1;
struct gw_loader_api_v1 {
  int abi_version = GW_LOADER_ABI_V1, struct_size = sizeof(gw_loader_api_v1);
  bool open = true, find = true, close = true, owns_handle = true, module_state = true,
       retire = true;
};
constexpr int GUEST_API_SIZE = sizeof(gw_loader_api_v1);
struct BambooGuestRuntime {
  const gw_loader_api_v1* api;
  int (*start)(JNIEnv*, const gw_host_runtime_config*);
  int (*shutdown)();
  bool path = true, release = true, publish = true, failure = true;
};
#include "loader.inc"

static int start_result = EINVAL, stop_result = EBUSY;
static gw_loader_api_v1 api;
static gw_host_runtime_config config;
static BambooGuestRuntime runtime{
    &api, [](JNIEnv*, const gw_host_runtime_config*) { return start_result; },
    [] { return stop_result; }};

static void start(JavaThread* t) {
  assert(JVM_BambooStartLoaderV1(t, &runtime, &config) == EINVAL);
  assert(!BambooArrayCache::enabled);
  start_result = 0;
  assert(JVM_BambooStartLoaderV1(t, &runtime, &config) == 0);
  assert(JVM_BambooStartLoaderV1(t, &runtime, &config) == EBUSY);
  assert(BambooArrayCache::enabled);
}
static void stop(JavaThread* t) {
  assert(JVM_BambooStopLoaderV1() == EBUSY);
  assert(__atomic_load_n(&BambooArrayCache::enabled, __ATOMIC_ACQUIRE));
  stop_result = 0;
  assert(JVM_BambooStopLoaderV1() == 0);
  assert(JVM_BambooStopLoaderV1() == EBUSY);
  assert(JVM_BambooStartLoaderV1(t, &runtime, &config) == EBUSY);
  assert(!__atomic_load_n(&BambooArrayCache::enabled, __ATOMIC_ACQUIRE));
}

using namespace BambooArrayCache;
template <class T, class Get, class Release>
void test(Get get, Release put) {
  JavaThread a{true}, b{false};
  jboolean c = 9;
  T data[1025] = {};
  Arr t{0, data};
  auto p = get(&a, &t, &c);
  assert(p == get_bad_address() && !c);
  put(&b, &t, p, 0);
  for (int n : {1, 1024 / int(sizeof(T)), 1024 / int(sizeof(T)) + 1}) {
    t.n = n;
    data[n - 1] = 5;
    p = get(&a, &t, &c);
    assert(p && c && p[n - 1] == 5);
    p[n - 1] = 7;
    put(&a, &t, p, JNI_COMMIT);
    assert(data[n - 1] == 7);
    p[n - 1] = 8;
    T* q = get(&a, &t, nullptr);
    assert(q && p != q && q[n - 1] == 7);
    q[n - 1] = 9;
    put(&b, &t, q, 0);
    assert(data[n - 1] == 9);
    a.vm_array_cache = false;
    std::thread th([&] {
      JavaThread host{false};
      put(&host, &t, p, JNI_ABORT);
    });
    th.join();
    assert(data[n - 1] == 9);
    a.vm_array_cache = true;
  }
}
static void test_guard_oom(JavaThread* owner) {
  std::vector<jint> data(min_large / sizeof(jint), 51);
  Arr array{257, data.data()};
  fail = 1;
  assert(!checked_jni_GetIntArrayElements(owner, &array, nullptr));
  assert(!guard_attempts && !aborts && !live);
  for (int len : {0, 256, 257, static_cast<int>(data.size())}) {
    array.n = len;
    int before = aborts;
    assert(!checked_jni_GetIntArrayElements(owner, &array, nullptr));
    assert(aborts == before + 1 && aborts == guard_attempts);
    for (auto& slot : small) assert(slot.state == idle);
    for (auto& slot : large) assert(slot.state == idle);
  }
  stop(owner);
  assert(!reserved && !live);
  puts("PASS CheckJNI guard OOM rolls back empty, cached and ordinary copies exactly once");
}

int main(int argc, char** argv) {
  JavaThread t{true}, plain{false};
  auto raw = bamboo_elements_alloc<int>(&t, 128);
  assert(live == 1);
  bamboo_elements_free(raw, 128);
  assert(!live);
  start(&t);
  if (argc > 1 && !strcmp(argv[1], "guard-oom")) {
    test_guard_oom(&t);
    return 0;
  }
  if (argc > 1) {
    assert(!strcmp(argv[1], "stop-during-allocation"));
    stall = 1;
    jbyte* pointer = nullptr;
    std::thread allocating([&] {
      JavaThread tt{true};
      pointer = bamboo_elements_alloc<jbyte>(&tt, 7000000);
    });
    while (stall != 2) std::this_thread::yield();
    assert(reserved == 7000000 && !live);
    stop(&t);
    stall = 3;
    allocating.join();
    assert(pointer && live == 1 && reserved == 7000000);
    pointer[6999999] = 12;
    bamboo_elements_free(pointer, 7000000);
    assert(!live && !reserved);
    puts("PASS Stop during pending 7,000,000-byte allocation, completion and final release");
    return 0;
  }
  raw = bamboo_elements_alloc<int>(&plain, 128);
  assert(live == 1);
  bamboo_elements_free(raw, 128);
  assert(!live);
  int xs[257] = {};
  Arr arr{257, xs};
  jboolean copied = 9;
  fail = 1;
  assert(!jni_GetIntArrayElements(&t, &arr, &copied) && copied == 9);
  assert(!live);
  fail = 2;
  assert(!bamboo_elements_alloc<jbyte>(&t, min_large));
  assert(!reserved && !live);
  fail = 1;
  auto miss = bamboo_elements_alloc<jbyte>(&t, min_large);
  assert(miss && !reserved && live == 1);
  bamboo_elements_free(miss, min_large);
#define TST(T, N) test<T>(jni_Get##N##ArrayElements, jni_Release##N##ArrayElements)
  TST(jint, Int);
  TST(jbyte, Byte);
  TST(jboolean, Boolean);
  TST(jchar, Char);
  TST(jshort, Short);
  TST(jlong, Long);
  TST(jfloat, Float);
  TST(jdouble, Double);
  puts(
      "PASS extracted 8 JNI macro pairs: empty, isCopy, COMMIT, ABORT, 0, cross thread, "
      "withdrawal, OOM + fallback");
  // A borrowed thread can disappear before a different Host thread releases the pointer.
  // Model a JVMTI interceptor forwarding the original pointer through the Host table.
  jint* foreign = nullptr;
  arr.n = 32;
  std::thread producer([&] {
    JavaThread owner{true};
    foreign = jni_GetIntArrayElements(&owner, &arr, nullptr);
  });
  producer.join();
  assert(foreign && !live);
  foreign[1] = 38;
  static int intercepted = 0;
  auto forward_release = [](JNIEnv* env, jintArray a, jint* buf, jint mode) {
    ++intercepted;
    jni_ReleaseIntArrayElements(env, a, buf, mode);
  };
  forward_release(&plain, &arr, foreign, 0);
  assert(intercepted == 1 && xs[1] == 38 && !live);

  int* p[17];
  for (int i = 0; i < 17; i++) {
    p[i] = bamboo_elements_alloc<int>(&t, 256);
    assert(std::find(p, p + i, p[i]) == p + i);
  }
  assert(live == 1);
  assert(!release_small((char*)p[0] + 1));
  assert(!release_small(p[16]));
  assert(sizeof(SmallSlot) == 128 && !(uintptr_t(storage) % 1024));
  for (auto q : p) bamboo_elements_free(q, 256);
  assert(!live);
  jbyte* l[9];
  for (int i = 0; i < 9; i++) l[i] = bamboo_elements_alloc<jbyte>(&t, min_large);
  assert(reserved == 8 * min_large && live == 9);
  for (auto q : l) bamboo_elements_free(q, min_large);
  assert(live == 8);
  for (int i = 0; i < 5; i++) l[i] = bamboo_elements_alloc<jbyte>(&t, max_large);
  assert(reserved == budget && live == 5);
  for (int i = 0; i < 5; i++) bamboo_elements_free(l[i], max_large);
  auto big = bamboo_elements_alloc<jbyte>(&t, 2 * min_large);
  assert(std::find(l, l + 4, big) != l + 4 && reserved == budget);
  auto outside = bamboo_elements_alloc<jbyte>(&t, max_large + 1);
  assert(live == 5);
  bamboo_elements_free(outside, max_large + 1);
  puts("PASS 16+1 small, 8+1 large, 32MiB limit, growth and reuse, 8MiB+1 fallback");
  arr.n = 64;
  auto late = jni_GetIntArrayElements(&t, &arr, nullptr);
  late[63] = 42;
  std::atomic<int> ready{0}, runs{0};
  std::vector<std::thread> w;
  for (int n = 0; n < 24; n++)
    w.emplace_back([&, n] {
      JavaThread tt{true};
      ++ready;
      for (int i = 0; i < 4000; i++) {
        auto b = bamboo_elements_alloc<int>(&tt, 64);
        b[0] = n;
        b[63] = i;
        if ((i % 16) == 0) std::this_thread::yield();
        assert(b[0] == n && b[63] == i);
        bamboo_elements_free(b, 64);
        ++runs;
      }
    });
  while (ready < 24 || runs < 4000) std::this_thread::yield();
  stop(&t);
  for (auto& th : w) th.join();
  assert(live == 1 && reserved == max_large && late[63] == 42);
  std::thread last([&] {
    JavaThread host{false};
    jni_ReleaseIntArrayElements(&host, &arr, late, 0);
    bamboo_elements_free(big, 2 * min_large);
  });
  last.join();
  assert(xs[63] == 42);
  assert(!live && !reserved);
  for (auto& slot : small) assert(slot.state == closed);
  raw = bamboo_elements_alloc<int>(&t, 64);
  assert(live == 1);
  bamboo_elements_free(raw, 64);
  assert(!live);
  puts("PASS 24 threads x4000, Stop racing, late return, no live allocations");
  return 0;
}
