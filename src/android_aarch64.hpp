/* SPDX-License-Identifier: GPL-2.0-only WITH Classpath-exception-2.0 */
#ifndef BAMBOOJDK_ANDROID_AARCH64_HPP
#define BAMBOOJDK_ANDROID_AARCH64_HPP

#include "asm/macroAssembler.inline.hpp"

namespace android_aarch64 {

// The virtual call consists of a literal load, a branch over the aligned
// 64-bit cached value, a padding instruction and the call itself.
enum { ic_return_offset = 6 * sizeof(uint32_t) };

inline void emit_ic_value(MacroAssembler& masm, uintptr_t value) {
    DEBUG_ONLY(int start = masm.offset();)
    Label literal, call;
    masm.ldr(rscratch2, literal);
    masm.b(call);
    bool pad_before = (masm.offset() % wordSize) != 0;
    if (pad_before) masm.nop();
    masm.bind(literal);
    masm.emit_int64((int64_t)value);
    if (!pad_before) masm.nop();
    masm.bind(call);
    assert(masm.offset() - start + sizeof(uint32_t) == ic_return_offset, "incorrect IC return PC");
}

// External runtime data has a fixed address for the lifetime of the code.
// Use an absolute 64-bit constant for tagged addresses; moving the generated
// code needs no relocation for that constant. ADRP uses 4 KiB pages on AArch64.
inline bool load_tagged_external(MacroAssembler& masm, Register reg, const Address& dest,
                                 uintptr_t* byte_offset = 0) {
    if (dest.rspec().reloc()->type() != relocInfo::external_word_type) return false;
    uintptr_t target = (uintptr_t)dest.target();
    if ((target >> 56) == 0) return false;
    if (byte_offset != 0) {
        *byte_offset = target & 0xfff;
        target -= *byte_offset;
    }
    masm.mov(reg, (address)target);
    return true;
}

} // namespace android_aarch64
#endif
