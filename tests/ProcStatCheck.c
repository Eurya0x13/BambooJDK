#define _GNU_SOURCE
#include <inttypes.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEC_64 "%" SCNu64
typedef struct { uint64_t used, usedKernel, total; } ticks;
static int get_totalticks(int cpu, ticks *out) {
    if (cpu != -1) abort();
    out->total = 1;
    return 0;
}
#include "proc_stat_under_test.inc"

static void check(const char *path, const char *content, int expected,
                  uint64_t expected_user, uint64_t expected_system) {
    FILE *f = fopen(path, "w");
    if (f == NULL || fputs(content, f) == EOF || fclose(f) != 0) abort();
    uint64_t user = 0, system = 0;
    int result = read_ticks(path, &user, &system);
    if (result != expected || (result == 2 && (user != expected_user || system != expected_system))) {
        fprintf(stderr, "parse result=%d user=%" PRIu64 " system=%" PRIu64 " for %s\n",
                result, user, system, content);
        abort();
    }
}

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    char path[512];
    if (snprintf(path, sizeof(path), "%s/proc-stat-XXXXXX", argv[1]) >= (int)sizeof(path)) return 1;
    int fd = mkstemp(path);
    if (fd < 0 || close(fd) != 0) return 1;
    check(path, "", -1, 0, 0);
    check(path, "123 (name without end", -1, 0, 0);
    check(path, "123 (name) ", -1, 0, 0);
    check(path, "123 (name) R 1 2 3", -1, 0, 0);
    char long_record[4096];
    memset(long_record, 'x', sizeof(long_record) - 1);
    long_record[sizeof(long_record) - 1] = '\0';
    check(path, long_record, -1, 0, 0);
    check(path, "123 (name) R 1 2 3 4 5 6 7 8 9 10 123", -1, 0, 0);
    check(path, "123 (name with ) parentheses) R 1 2 3 4 5 6 7 8 9 10 123 456\n", 2, 123, 456);
    check(path, "123 (name) R 1 2 3 4 5 6 7 8 9 10 18446744073709551615 0", 2, UINT64_MAX, 0);
    uint64_t user, system;
    if (read_ticks("/proc/self/stat", &user, &system) != 2) abort();
    ticks vm;
    if (get_jvmticks(&vm) != 0 || vm.total != 1) abort();
    if (unlink(path) != 0) abort();
    puts("PASS process stat parsing: real, empty, malformed, incomplete and 64-bit counters");
    return 0;
}
