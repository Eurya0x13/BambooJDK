#if defined(__ANDROID__) && defined(AARCH64)
// Only native buffers are cached. No oop, handle, SDK state or JavaThread
// survives the JNI entry. A lease belongs to its pointer, not its caller.
// No VM transition, lock, unbounded wait or callback while holding a lease.
namespace BambooArrayCache {
  static constexpr size_t small_size = 1024;
  static constexpr size_t min_large = 1024 * 1024;
  static constexpr size_t max_large = 8 * min_large;
  static constexpr size_t budget = 32 * min_large;
  static size_t reserved;
  static bool enabled;

  // The loader admits a single successful Start. Stop sets the closed bit
  // permanently. Either Stop claims an idle slot or the last user sees
  // closed when returning it. Only that winner can dispose of the buffer.
  enum : unsigned { idle = 0, leased = 1, closed = 2 };
  struct Slot {
    void* data;
    size_t capacity;  // Large slots only. Access exclusively while claimed.
    unsigned state;

    bool claim() {
      unsigned expected = idle;
      return __atomic_compare_exchange_n(&state, &expected, leased, false,
                                         __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
    }

    void discard() {
      void* p = __atomic_exchange_n(&data, nullptr, __ATOMIC_ACQ_REL);
      if (p != nullptr) FreeHeap(p);
      if (capacity != 0) {
        __atomic_fetch_sub(&reserved, capacity, __ATOMIC_RELAXED);
        capacity = 0;
      }
    }

    void give_back() {
      unsigned expected = leased;
      if (!__atomic_compare_exchange_n(&state, &expected, idle, false,
                                       __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        assert(expected == (leased | closed), "invalid array lease");
        discard();
      }
    }

    void stop() {
      if (__atomic_fetch_or(&state, closed, __ATOMIC_ACQ_REL) == idle) discard();
    }
  };
  static Slot large[8];

  // A disjoint, process-lifetime range makes foreign releases O(1), even
  // after withdrawal. The contents are overwritten before every handout.
  // Keep contended states off both the data lines and each other's lines.
  static constexpr size_t count = 16;
  alignas(small_size) static unsigned char storage[count][small_size];
  struct alignas(128) SmallSlot {
    unsigned state;

    bool claim() {
      unsigned expected = idle;
      return __atomic_compare_exchange_n(&state, &expected, leased, false,
                                         __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
    }

    void give_back() {
      // Keep the closed bit if Stop raced the outstanding lease.
      unsigned old = __atomic_fetch_and(&state, ~unsigned(leased), __ATOMIC_RELEASE);
      assert((old & leased) != 0, "invalid static array lease");
      (void)old;
    }

    void stop() {
      __atomic_fetch_or(&state, closed, __ATOMIC_ACQ_REL);
    }
  };
  static SmallSlot small[count];

  static ALWAYSINLINE size_t first_slot(JavaThread* thread) {
    // Mix the aligned JavaThread address before probing the selected pool.
    static_assert(count == 16, "update the four-bit hash");
    return (reinterpret_cast<uintptr_t>(thread) * 0x9e3779b97f4a7c15ULL) >> 60;
  }

  static void* acquire_small(JavaThread* thread) {
    const size_t first = first_slot(thread);
    for (size_t n = 0; n < count; ++n) {
      size_t i = (first + n) & (count - 1);
      if (small[i].claim()) return storage[i];
    }
    return nullptr;
  }

  static bool release_small(void* buf) {
    const uintptr_t off = reinterpret_cast<uintptr_t>(buf) - reinterpret_cast<uintptr_t>(storage);
    if (off >= sizeof(storage) || off % small_size != 0) return false;
    small[off / small_size].give_back();
    return true;
  }

  // A separate demand-zero range keeps medium leases from evicting small
  // ones. Offset successive buffers by an extra cache line pair so the
  // starts do not all have the same page offset. No payload writes at Stop.
  static constexpr size_t medium_size = 16 * 1024;
  static constexpr size_t medium_stride = medium_size + 128;
  alignas(128) static unsigned char medium_storage[count][medium_stride];
  static SmallSlot medium[count];

  static NOINLINE void* acquire_medium(JavaThread* thread) {
    const size_t first = first_slot(thread);
    // Keep the bounded collision path out of the per-type entry points.
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    for (size_t n = 0; n < count; ++n) {
      const size_t i = (first + n) & (count - 1);
      if (medium[i].claim()) return medium_storage[i];
    }
    return nullptr;
  }

  static bool release_medium(void* buf) {
    // Total padding is less than one payload, so a shift gives the exact
    // slot for valid starts. Reject foreign, interior and padding pointers.
    static_assert(count * (medium_stride - medium_size) < medium_size, "too much padding");
    const uintptr_t off = reinterpret_cast<uintptr_t>(buf) - reinterpret_cast<uintptr_t>(medium_storage);
    const size_t i = off / medium_size;
    if (i >= count || off != i * medium_stride) return false;
    medium[i].give_back();
    return true;
  }

  static void* acquire_large(size_t bytes) {
    // Reuse first. On a miss, replace only idle buffers. Count reservations
    // before allocating and keep live leases in the budget until freed.
    for (Slot& slot : large) {
      if (!slot.claim()) continue;
      if (slot.capacity >= bytes) return __atomic_load_n(&slot.data, __ATOMIC_RELAXED);
      slot.give_back();
    }
    for (Slot& slot : large) {
      if (!slot.claim()) continue;
      if (slot.capacity >= bytes) return __atomic_load_n(&slot.data, __ATOMIC_RELAXED);
      slot.discard();
      size_t used = __atomic_load_n(&reserved, __ATOMIC_RELAXED);
      if (used <= budget - bytes &&
          __atomic_compare_exchange_n(&reserved, &used, used + bytes, false,
                                      __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
        slot.capacity = bytes;
        void* p = NEW_C_HEAP_ARRAY_RETURN_NULL(jbyte, bytes, mtInternal);
        if (p == nullptr) {
          slot.discard();
          slot.give_back();
          return nullptr;
        }
        __atomic_store_n(&slot.data, p, __ATOMIC_RELEASE);
        return p;
      }
      slot.give_back();
    }
    return nullptr;
  }

  template<size_t N>
  static bool release(Slot (&slots)[N], void* buf) {
    for (Slot& slot : slots) {
      if (__atomic_load_n(&slot.data, __ATOMIC_ACQUIRE) == buf) {
        slot.give_back();
        return true;
      }
    }
    return false;
  }
}

void bamboo_start_array_cache() {
  __atomic_store_n(&BambooArrayCache::enabled, true, __ATOMIC_RELEASE);
}

void bamboo_stop_array_cache() {
  using namespace BambooArrayCache;
  __atomic_store_n(&enabled, false, __ATOMIC_RELEASE);
  for (SmallSlot& slot : small) slot.stop();
  for (SmallSlot& slot : medium) slot.stop();
  for (Slot& slot : large) slot.stop();
}
#endif

template<typename T>
static T* bamboo_elements_alloc(JavaThread* thread, int len) {
#if defined(__ANDROID__) && defined(AARCH64)
  using namespace BambooArrayCache;
  if (thread->bamboo_env_route()->vm_array_cache && __atomic_load_n(&enabled, __ATOMIC_ACQUIRE)) {
    size_t bytes = sizeof(T) * (size_t)len;
    void* p = nullptr;
    if (bytes <= small_size) p = acquire_small(thread);
    else if (bytes <= medium_size) p = acquire_medium(thread);
    else if (bytes >= min_large && bytes <= max_large) p = acquire_large(bytes);
    if (p != nullptr) return static_cast<T*>(p);
  }
#endif
  return NEW_C_HEAP_ARRAY_RETURN_NULL(T, len, mtInternal);
}

template<typename T>
static void bamboo_elements_free(T* buf, int len) {
#if defined(__ANDROID__) && defined(AARCH64)
  // Release may run on a different thread or after route removal or Stop.
  using namespace BambooArrayCache;
  size_t bytes = sizeof(T) * (size_t)len;
  if (bytes <= small_size) {
    if (release_small(buf)) return;
  } else if (bytes <= medium_size && release_medium(buf)) return;
  if (bytes >= min_large && bytes <= max_large && release(large, buf)) return;
#endif
  FreeHeap(buf);
}
