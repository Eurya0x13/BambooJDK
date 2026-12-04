#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
static bool fail_exec = false;
static int test_execve(const char* path, char* const argv[], char* const env[]) {
  if (strcmp(path, "/system/bin/sh") != 0) _exit(98);
  if (fail_exec) { errno = ENOENT; return -1; }
#ifdef BAMBOO_HOST_TEST
  return ::execve("/bin/sh", argv, env);
#else
  return ::execve(path, argv, env);
#endif
}
class os {
public:
  static char** get_environ() { return environ; }
  [[noreturn]] static void _exit(int code) { ::_exit(code); }
#if MAJOR == 8
  static int fork_and_exec(char* cmd, bool prefer_vfork);
#elif MAJOR == 17
  static int fork_and_exec(const char* cmd, bool prefer_vfork);
#else
  static int fork_and_exec(const char* cmd);
#endif
};
#define AIX_ONLY(x)
#define execve test_execve
#ifndef __ANDROID__
#define __ANDROID__
#endif
#include "fork_exec_under_test.inc"
#undef execve

static int run(char* command, bool prefer_vfork) {
#if MAJOR == 8 || MAJOR == 17
  return os::fork_and_exec(command, prefer_vfork);
#else
  (void)prefer_vfork;
  return os::fork_and_exec(command);
#endif
}
int main() {
  char success[] = "exit 0";
  char failure[] = "exit 42";
  assert(run(success, false) == 0);
  assert(run(failure, false) == 42);
#if MAJOR == 8 || MAJOR == 17
  assert(run(failure, true) == 42);
#endif
  fail_exec = true;
  assert(run(success, false) == 255);
  puts("PASS Android shell path, child exit status and exec failure");
}
