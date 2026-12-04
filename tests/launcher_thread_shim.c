#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start)(void *), void *arg) {
    static int injected;
    if (__atomic_exchange_n(&injected, 1, __ATOMIC_SEQ_CST) == 0) {
        fprintf(stderr, "TEST launcher pthread_create failure\n");
        return EAGAIN;
    }
    int (*original)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *) =
            dlsym(RTLD_NEXT, "pthread_create");
    return original(thread, attr, start, arg);
}
