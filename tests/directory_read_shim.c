#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static DIR *target;

DIR *opendir(const char *path) {
    DIR *(*original)(const char *) = dlsym(RTLD_NEXT, "opendir");
    DIR *dir = original(path);
    if (dir != NULL && strstr(path, "bamboo-dirs-error-") != NULL) target = dir;
    return dir;
}

DIR *fdopendir(int fd) {
    DIR *(*original)(int) = dlsym(RTLD_NEXT, "fdopendir");
    char fd_path[64], target_path[4096];
    snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%d", fd);
    ssize_t len = readlink(fd_path, target_path, sizeof(target_path) - 1);
    if (len >= 0) target_path[len] = '\0';
    DIR *dir = original(fd);
    if (dir != NULL && len >= 0 && strstr(target_path, "bamboo-dirs-error-") != NULL) target = dir;
    return dir;
}

struct dirent *readdir(DIR *dir) {
    if (dir == target && target != NULL) {
        fprintf(stderr, "TEST injected directory EIO\n");
        errno = EIO;
        return NULL;
    }
    struct dirent *(*original)(DIR *) = dlsym(RTLD_NEXT, "readdir");
    return original(dir);
}
