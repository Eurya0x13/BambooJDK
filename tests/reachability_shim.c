#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>
static int test_fd = -1;
int JVM_Socket(int domain, int type, int protocol) {
    if (domain == AF_INET6 && type == SOCK_RAW) { errno = EPERM; return -1; }
    int (*original)(int,int,int) = dlsym(RTLD_NEXT, "JVM_Socket");
    return original(domain,type,protocol);
}
int JVM_Connect(int fd, const struct sockaddr *addr, int len) {
    if (addr->sa_family == AF_INET6 && ((const struct sockaddr_in6 *)addr)->sin6_port == htons(7)) {
        test_fd = fd; errno = EINPROGRESS; return -1;
    }
    int (*original)(int,const struct sockaddr*,int) = dlsym(RTLD_NEXT, "JVM_Connect");
    return original(fd,addr,len);
}
int NET_Wait(void *env, int fd, int flags, int timeout) {
    if (fd == test_fd) return 1;
    int (*original)(void*,int,int,int) = dlsym(RTLD_NEXT, "NET_Wait");
    return original(env,fd,flags,timeout);
}
int JVM_GetSockOpt(int fd, int level, int name, char *value, int *length) {
    if (fd == test_fd && level == SOL_SOCKET && name == SO_ERROR && *length >= (int)sizeof(int)) {
        *(int *)value = atoi(getenv("BAMBOO_TEST_SO_ERROR"));
        *length = sizeof(int);
        fprintf(stderr,"TEST injected SO_ERROR=%d\n", *(int *)value);
        return 0;
    }
    int (*original)(int,int,int,char*,int*) = dlsym(RTLD_NEXT, "JVM_GetSockOpt");
    return original(fd,level,name,value,length);
}
