#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int resolver, address;
void g_type_init(void) { }
void *g_proxy_resolver_get_default(void) { return &resolver; }
char **g_proxy_resolver_lookup(void *r, const char *uri, void *cancellable, void **error) {
    if (r != &resolver || strcmp(uri, "https://example.com") || cancellable != NULL || *error != NULL) abort();
    char **result = calloc(2, sizeof(*result));
    if (result == NULL) abort();
    result[0] = strdup("socks://proxy.invalid:1080");
    if (result[0] == NULL) abort();
    fprintf(stderr, "TEST mock proxy lookup\n");
    return result;
}
void *g_network_address_parse_uri(const char *uri, unsigned short port, void **error) {
    if (strcmp(uri, "socks://proxy.invalid:1080") || port != 0 || *error != NULL) abort();
    return &address;
}
const char *g_network_address_get_hostname(void *p) { if (p != &address) abort(); return "proxy.invalid"; }
unsigned short g_network_address_get_port(void *p) { if (p != &address) abort(); return 1080; }
void g_strfreev(char **p) { free(p[0]); free(p); }
void g_clear_error(void **p) { *p = NULL; }
