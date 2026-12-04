#include <assert.h>
#include <stddef.h>
#include <sys/socket.h>

typedef int jint;
typedef union { struct sockaddr sa; } SOCKETADDRESS;
#define JNI_FALSE 0
#define JNI_TRUE 1
#define RTLD_DEFAULT NULL

static int socket_result, socket_calls, close_calls, closed_fd, symbol_available;
static int test_socket(int domain, int type, int protocol) {
    assert(domain == AF_INET6 && type == SOCK_STREAM && protocol == 0);
    socket_calls++;
    return socket_result;
}
static int test_close(int fd) {
    close_calls++;
    closed_fd = fd;
    return 0;
}
static void *JVM_FindLibraryEntry(void *handle, const char *name) {
    (void)handle;
    (void)name;
    static int symbol;
    return symbol_available ? &symbol : NULL;
}
#define socket test_socket
#define close test_close
#include "ipv6_probe_under_test.inc"

int main(void) {
    socket_result = 123;
    symbol_available = 1;
    assert(IPv6_supported() == JNI_TRUE);
    assert(socket_calls == 1 && close_calls == 1 && closed_fd == 123);
    socket_result = -1;
    assert(IPv6_supported() == JNI_FALSE);
    assert(socket_calls == 2 && close_calls == 1);
    socket_result = 456;
    symbol_available = 0;
    assert(IPv6_supported() == JNI_FALSE);
    assert(socket_calls == 3 && close_calls == 2 && closed_fd == 456);
    return 0;
}
