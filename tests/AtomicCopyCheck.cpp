// Exercise the three Android AArch64 copy entry points using their C ABI.
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

extern "C" {
void _Copy_conjoint_jshorts_atomic(const int16_t*, int16_t*, size_t);
void _Copy_conjoint_jints_atomic(const int32_t*, int32_t*, size_t);
void _Copy_conjoint_jlongs_atomic(const int64_t*, int64_t*, size_t);
}

static const size_t page = sysconf(_SC_PAGESIZE);

template <typename T>
using Copy = void (*)(const T*, T*, size_t);

template <typename T>
static T* tagged(T* ptr, unsigned tag) {
  return reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(ptr) | (uintptr_t(tag) << 56));
}

// Exercise ordinary addresses and force each numerical ordering with top-byte tags.
static const struct Tags {
  unsigned src, dst;
} tags[] = {{0, 0}, {0x47, 0xb4}, {0xb4, 0x47}};

template <typename T>
struct Guarded {
  size_t bytes;
  char* base;
  T* data;
  explicit Guarded(size_t size) : bytes(size) {
    base = static_cast<char*>(
        mmap(nullptr, bytes + 2 * page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(base != MAP_FAILED);
    data = reinterpret_cast<T*>(base + page);
    assert(mprotect(data, bytes, PROT_READ | PROT_WRITE) == 0);
  }
  ~Guarded() { assert(munmap(base, bytes + 2 * page) == 0); }
};

static uint64_t random_word() {
  static uint64_t x = 0xca73d309fade8041ULL;
  x ^= x << 13;
  x ^= x >> 7;
  x ^= x << 17;
  return x;
}

template <typename T>
static void aliases(Copy<T> copy) {
  const size_t n = page / sizeof(T);
  Guarded<T> buf(page);
  std::vector<T> ref(n);
  size_t cases = 0;
  auto check = [&](size_t src, size_t dst, size_t len, Tags tag) {
    assert(src + len <= n && dst + len <= n);
    for (size_t i = src; i < src + len; ++i) buf.data[i] = ref[i] = T(random_word());
    memmove(ref.data() + dst, ref.data() + src, len * sizeof(T));
    copy(tagged(buf.data + src, tag.src), tagged(buf.data + dst, tag.dst), len);
    assert(memcmp(buf.data, ref.data(), page) == 0);
    ++cases;
  };
  T* guard = reinterpret_cast<T*>(buf.base);
  copy(nullptr, nullptr, 0);
  copy(nullptr, guard, 0);
  copy(guard, nullptr, 0);
  copy(buf.data + n, guard, 0);
  copy(guard, buf.data + n, 0);
  for (auto tag : tags) {
    for (size_t len = 0; len <= n; ++len) {
      check(0, n - len, len, tag);
      check(n - len, 0, len, tag);
      if (len < n) {
        check(0, 1, len, tag);
        check(1, 0, len, tag);
      }
    }
    // All natural alignments, both sides of 32/64/128-byte thresholds,
    // self-copy, exact adjacency and true overlaps in both directions.
    for (size_t len = 0; len <= 128 / sizeof(T) + 1; ++len) {
      check(0, len, len, tag);
      check(len, 0, len, tag);
      for (size_t a = 0; a < 16; ++a) {
        for (size_t b = 0; b < 16; ++b) {
          check(a, b, len, tag);
          check(n - len - a, n - len - b, len, tag);
          check(a, n / 2 + b, len, tag);
          check(n / 2 + b, a, len, tag);
        }
      }
    }
  }
  for (int i = 0; i < 75000; ++i) {
    size_t len = random_word() % (n + 1);
    size_t positions = n - len + 1;
    size_t a = random_word() % positions;
    size_t b = random_word() % positions;
    check(a, b, len, tags[i % 3]);
  }
  printf("PASS %zu-bit aliases and guards, %zu memmove comparisons\n", 8 * sizeof(T), cases);
}

template <typename T>
static void boundaries(Copy<T> copy) {
  constexpr size_t bytes = 1024 * 1024;
  const size_t n = bytes / sizeof(T);
  Guarded<T> src(bytes), dst(bytes);
  for (size_t i = 0; i < n; ++i) src.data[i] = T(random_word());
  assert(mprotect(src.data, bytes, PROT_READ) == 0);
  for (auto tag : tags) {
    for (unsigned ends = 0; ends < 4; ++ends) {
      for (size_t limit : {size_t(1024), size_t(65536), bytes}) {
        for (size_t i = 0; i <= 64 / sizeof(T); ++i) {
          size_t len = limit / sizeof(T) - i;
          size_t a = ends & 1 ? n - len : 0;
          size_t b = ends & 2 ? n - len : 0;
          if (b) dst.data[b - 1] = T(0x1234);
          if (b + len < n) dst.data[b + len] = T(0x5678);
          copy(tagged(src.data + a, tag.src), tagged(dst.data + b, tag.dst), len);
          assert(memcmp(src.data + a, dst.data + b, len * sizeof(T)) == 0);
          if (b) assert(dst.data[b - 1] == T(0x1234));
          if (b + len < n) assert(dst.data[b + len] == T(0x5678));
        }
      }
    }
  }
  printf("PASS %zu-bit read-only source, guarded 1 KiB, 64 KiB and 1 MiB tails\n", sizeof(T) * 8);
}

// Different high and low halves make a torn word distinguishable from both inputs.
// Only element atomicity is required. A snapshot may contain both input patterns.
template <typename T>
static void concurrent(Copy<T> copy, Tags tag, size_t a, size_t b, int shift) {
  constexpr size_t n = 259;
  const T first = T(0x55aa33cc6996f00fULL);
  const T second = T(~first);
  alignas(64) T left[n + 16], right[n + 16], shared[n + 32], snapshot[n + 16];
  for (T& v : left) v = first;
  for (T& v : right) v = second;
  for (T& v : shared) v = first;
  T* mid = shared + 16 + b;
  std::atomic<bool> stop{false}, ready{false};
  std::thread writer([&] {
    do {
      copy(tagged(left + a, tag.src), tagged(mid, tag.dst), n);
      copy(tagged(right + a, tag.src), tagged(mid, tag.dst), n);
      ready.store(true, std::memory_order_release);
    } while (!stop.load(std::memory_order_acquire));
  });
  while (!ready.load(std::memory_order_acquire)) std::this_thread::yield();
  for (int round = 0; round < 2000; ++round) {
    if (shift) copy(mid, mid + shift, n);
    copy(tagged(mid, tag.src), tagged(snapshot + a, tag.dst), n);
    for (size_t i = 0; i < n; ++i) {
      T v = __atomic_load_n(mid + i, __ATOMIC_RELAXED);
      assert(v == first || v == second);
      assert(snapshot[a + i] == first || snapshot[a + i] == second);
    }
    if (round % 64 == 0) std::this_thread::yield();
  }
  stop.store(true, std::memory_order_release);
  writer.join();
}

template <typename T>
static void run(Copy<T> copy) {
  aliases(copy);
  boundaries(copy);
  int runs = 0;
  for (auto tag : tags) {
    for (size_t a = 0; a < 16 / sizeof(T); ++a) {
      for (size_t b = 0; b < 16 / sizeof(T); ++b) {
        for (int shift : {-1, 0, 1}) {
          concurrent(copy, tag, a, b, shift);
          ++runs;
        }
      }
    }
  }
  printf("PASS %zu-bit concurrent disjoint and overlapping copies, %d runs\n", 8 * sizeof(T), runs);
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  run(_Copy_conjoint_jshorts_atomic);
  run(_Copy_conjoint_jints_atomic);
  run(_Copy_conjoint_jlongs_atomic);
}
