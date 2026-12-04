#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

using intx = intptr_t;
static const intx max_intx = std::numeric_limits<intx>::max();
static const int BitsPerByte = 8;
static bool g_isnan(double value) { return std::isnan(value); }
static bool g_isfinite(double value) { return std::isfinite(value); }
#define assert(condition, message) ((void)0)
struct CompilerConfig {
  static intx scaled_compile_threshold(intx threshold, double scale);
};
#include "threshold_under_test.inc"

int main() {
  double boundary = std::ldexp(1.0, sizeof(intx) * BitsPerByte - 1);
  double below = std::nextafter(boundary, 0.0);
  struct Test { intx threshold; double scale; intx expected; } tests[] = {
    {10, 1.0, 10}, {10, -1.0, 10}, {10, 0.5, 5}, {0, 100.0, 0},
    {1, below, static_cast<intx>(below)}, {1, boundary, max_intx},
    {max_intx, 2.0, max_intx}, {1, std::numeric_limits<double>::infinity(), max_intx},
    {1, std::numeric_limits<double>::quiet_NaN(), max_intx},
  };
  for (const Test& test : tests) {
    intx actual = CompilerConfig::scaled_compile_threshold(test.threshold, test.scale);
    if (actual != test.expected) {
      std::fprintf(stderr, "threshold=%lld scale=%g got=%lld expected=%lld\n",
                   static_cast<long long>(test.threshold), test.scale,
                   static_cast<long long>(actual), static_cast<long long>(test.expected));
      return 1;
    }
  }
  std::puts("PASS compile threshold scaling, including overflow and non-finite values");
}
