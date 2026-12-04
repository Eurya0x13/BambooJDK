#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#define ATTRIBUTE_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
struct Thread {};
static char captured[256];
struct VMError {
  static void report_and_die(Thread*, void*, const char*, int, const char* message,
                             const char* fmt, va_list args) ATTRIBUTE_PRINTF(6, 0);
};
void VMError::report_and_die(Thread*, void*, const char*, int, const char* message,
                             const char* fmt, va_list args) {
  assert(strcmp(message, "stop") == 0);
  vsnprintf(captured, sizeof(captured), fmt, args);
}
#include "stop_report_under_test.inc"
int main() {
  Thread* thread = NULL;
  void* uc = NULL;
  const char* msg = "stop";
  const char* detail_msg = "details containing %s, %p and %n";
#include "stop_report_call.inc"
  assert(strcmp(captured, detail_msg) == 0);
}
