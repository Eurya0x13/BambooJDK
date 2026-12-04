#include <cstdio>

#include "immediate_aarch64.cpp"

int main() {
    unsigned valid = 0;
    for (unsigned index = 0; index < 8192; ++index) {
        u_int64_t value;
        if (!expandLogicalImmediate((index >> 12) & 1, (index >> 6) & 63,
                                    index & 63, value)) {
            continue;
        }
        unsigned encoding = encoding_for_logical_immediate(value);
        u_int64_t decoded;
        if (encoding == 0xffffffff ||
            !expandLogicalImmediate((encoding >> 12) & 1, (encoding >> 6) & 63,
                                    encoding & 63, decoded) ||
            decoded != value) {
            std::fprintf(stderr, "Logical immediate round trip failed for encoding %u\n", index);
            return 1;
        }
        ++valid;
    }
    if (valid != 5334 || encoding_for_logical_immediate(~15ULL) == 0xffffffff) {
        std::fprintf(stderr, "Logical immediate table is incomplete\n");
        return 1;
    }
    std::printf("PASS %u AArch64 logical immediates\n", valid);
}
