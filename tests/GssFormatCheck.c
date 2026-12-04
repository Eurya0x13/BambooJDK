#include "NativeUtil.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    char buffer[64];
    uintptr_t value = (uintptr_t)UINT64_C(0x1234567890abcdef);
    snprintf(buffer, sizeof(buffer), "%" PRIuPTR, value);
    if (strcmp(buffer, "1311768467294899695") != 0) {
        fprintf(stderr, "Unexpected GSS pointer format: %s\n", buffer);
        return 1;
    }
    puts("PASS GSS pointer format");
    return 0;
}
