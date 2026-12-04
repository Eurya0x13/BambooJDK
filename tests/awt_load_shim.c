#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
int dladdr(const void *addr, Dl_info *info) {
    int (*original)(const void *, Dl_info *) = dlsym(RTLD_NEXT, "dladdr");
    int result = original(addr, info);
    const char *mode = getenv("BAMBOO_TEST_AWT_FAILURE");
    if (result && info->dli_fname && strstr(info->dli_fname, "libawt.so") && mode) {
        if (strcmp(mode, "dladdr") == 0) {
            fprintf(stderr, "TEST AWT dladdr failed\n");
            return 0;
        }
        if (strcmp(mode, "relative") == 0) {
            fprintf(stderr, "TEST AWT maps fallback relative\n");
            info->dli_fname = "libawt.so";
        } else if (strcmp(mode, "maps") == 0 || strcmp(mode, "malformed") == 0) {
            fprintf(stderr, "TEST AWT maps fallback %s\n", mode);
            info->dli_fname = "bamboo-awt-missing.so";
        }
    }
    return result;
}
char *realpath(const char *path, char *resolved) {
    const char *mode = getenv("BAMBOO_TEST_AWT_FAILURE");
    if (mode && strcmp(mode, "realpath") == 0 && strstr(path, "libawt.so")) {
        fprintf(stderr, "TEST AWT realpath failed\n");
        errno = ENOENT; return NULL;
    }
    if (mode && strcmp(mode, "long") == 0 && strstr(path, "libawt.so")) {
        fprintf(stderr, "TEST AWT path too long\n");
        memset(resolved, 'a', MAXPATHLEN - 2);
        resolved[0] = '/';
        resolved[MAXPATHLEN - 6] = '/';
        resolved[MAXPATHLEN - 2] = '\0';
        return resolved;
    }
    char *(*original)(const char *, char *) = dlsym(RTLD_NEXT, "realpath");
    return original(path, resolved);
}
FILE *fopen(const char *path, const char *mode) {
    const char *failure = getenv("BAMBOO_TEST_AWT_FAILURE");
    if (failure && strcmp(failure, "malformed") == 0 && strcmp(path, "/proc/self/maps") == 0) {
        static char line[] = "00400000-00500000 r-xp 00000000 00:00 0 bamboo-awt-missing.so\n";
        return fmemopen(line, sizeof(line)-1, "r");
    }
    FILE *(*original)(const char *, const char *) = dlsym(RTLD_NEXT, "fopen");
    return original(path, mode);
}
