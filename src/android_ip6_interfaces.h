/* SPDX-License-Identifier: GPL-2.0-only WITH Classpath-exception-2.0
 * Included at the Linux enumIPv6Interfaces definition in OpenJDK libnet.
 */
#include <ifaddrs.h>
#include <net/if.h>

static short androidPrefixLength(const struct sockaddr *mask) {
    if (mask == NULL || mask->sa_family != AF_INET6) {
        return 0;
    }
    const struct in6_addr *bits = &((const struct sockaddr_in6 *)mask)->sin6_addr;
    short length = 0;
    for (unsigned i = 0; i < sizeof(bits->s6_addr); ++i) {
        for (unsigned bit = 0x80; bit != 0; bit >>= 1) {
            if (!(bits->s6_addr[i] & bit)) return length;
            ++length;
        }
    }
    return length;
}

static netif *enumIPv6Interfaces(JNIEnv *env, int sock, netif *ifs) {
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) == -1) {
        JNU_ThrowByNameWithLastError(env, "java/net/SocketException", "getifaddrs failed");
        return ifs;
    }
    for (struct ifaddrs *it = list; it != NULL; it = it->ifa_next) {
        if (it->ifa_addr == NULL || it->ifa_addr->sa_family != AF_INET6 || it->ifa_name == NULL) continue;
        struct sockaddr_in6 addr = *(const struct sockaddr_in6 *)it->ifa_addr;
        if (IN6_IS_ADDR_LINKLOCAL(&addr.sin6_addr) && addr.sin6_scope_id == 0) {
            addr.sin6_scope_id = if_nametoindex(it->ifa_name);
            if (addr.sin6_scope_id == 0) continue; /* Interface disappeared during enumeration. */
        }
        ifs = addif(env, sock, it->ifa_name, ifs, (struct sockaddr *)&addr,
                    NULL, AF_INET6, androidPrefixLength(it->ifa_netmask));
        if ((*env)->ExceptionCheck(env)) break;
    }
    freeifaddrs(list);
    return ifs;
}
