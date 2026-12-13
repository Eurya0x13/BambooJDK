#ifdef __ANDROID__
#include "bambooVersion.h"
#if BAMBOO_JAVA == 8
#define bamboo_x18 r18
#else
#define bamboo_x18 r18_tls
#endif
// The bridge keeps the descriptor, slots and dispatch code alive for the VM
// lifetime. Removing the descriptor only affects future wrapper generation.
struct BambooGuestStubs {
  jint version;
  jint size;
  void* stubs;
  void* slots;
  void* dispatch;
};

static_assert(sizeof(BambooGuestStubs) == 32 && sizeof(void*) == 8, "Guest stub ABI v1");
struct BambooGuestStubsV3 {
  BambooGuestStubs base;
  void* enter;
  void* leave;
};
static_assert(sizeof(BambooGuestStubsV3) == 48, "Guest stub ABI v3");
static jlong bamboo_guest_inline_count = 0;
static constexpr uintptr_t bamboo_stub_count = 2048;
static constexpr uintptr_t bamboo_stub_stride = 16;
static const BambooGuestStubs* bamboo_guest_stubs = nullptr;
static jlong bamboo_guest_wrapper_count = 0;

#if BAMBOO_JAVA == 8
template <typename T>
static bool is_aligned(T address, uintptr_t alignment) {
  return ((uintptr_t)address & (alignment - 1)) == 0;
}
#endif

extern "C" JNIEXPORT jint JNICALL
JVM_BambooExchangeGuestStubsV1(const BambooGuestStubs* expected, const BambooGuestStubs* next) {
  if ((expected == nullptr) == (next == nullptr)) {
    return JNI_ERR;
  }
  if (next != nullptr) {
    if (next->version == 3 || next->version == 5) {
      if (next->size != sizeof(BambooGuestStubsV3)) return JNI_ERR;
      const BambooGuestStubsV3* v3 = (const BambooGuestStubsV3*)next;
      if (!v3->enter || !v3->leave ||
          !is_aligned(v3->enter, NativeInstruction::instruction_size) ||
          !is_aligned(v3->leave, NativeInstruction::instruction_size)) return JNI_ERR;
    } else if ((next->version != 1 && next->version != 2) || next->size != sizeof(*next)) {
      return JNI_ERR;
    }
    if (next->stubs == nullptr || !is_aligned(next->stubs, bamboo_stub_stride) ||
        next->slots == nullptr || !is_aligned(next->slots, sizeof(void*)) ||
        next->dispatch == nullptr || !is_aligned(next->dispatch, NativeInstruction::instruction_size) ||
        (uintptr_t)next->stubs > UINTPTR_MAX - (bamboo_stub_count * bamboo_stub_stride - 1) ||
        (uintptr_t)next->slots > UINTPTR_MAX - (bamboo_stub_count * sizeof(void*) - 1)) {
      return JNI_ERR;
    }
  }
  return __atomic_compare_exchange_n(&bamboo_guest_stubs, &expected, next, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) ? JNI_OK : JNI_ERR;
}

extern "C" JNIEXPORT jlong JNICALL JVM_BambooGuestWrapperCountV1(void) {
  return __atomic_load_n(&bamboo_guest_wrapper_count, __ATOMIC_RELAXED);
}

static address bamboo_guest_slot(const BambooGuestStubs* table, address target) {
  if (table == nullptr) {
    return nullptr;
  }
  uintptr_t offset = (uintptr_t)target - (uintptr_t)table->stubs;
  if (offset >= bamboo_stub_count * bamboo_stub_stride || !is_aligned(offset, bamboo_stub_stride)) {
    return nullptr;
  }
  return (address)table->slots + (offset / bamboo_stub_stride) * sizeof(void*);
}

extern "C" JNIEXPORT jlong JNICALL JVM_BambooGuestInlineCountV1(void) {
  return __atomic_load_n(&bamboo_guest_inline_count, __ATOMIC_RELAXED);
}

#ifdef PRODUCT
static bool bamboo_integral(BasicType t) {
  return t == T_BOOLEAN || t == T_BYTE || t == T_CHAR || t == T_SHORT || t == T_INT || t == T_LONG;
}
static bool bamboo_reference(BasicType t) { return t == T_OBJECT || t == T_ARRAY; }

// object_move has already converted oop arguments to mapped JNI handles.
// V5 enter/leave use the same handle contract here as in the interpreter.
// Leave returns a Host handle in x0, resolved after the native transition.
static int bamboo_inline_args(const BasicType* sig, int length, BasicType result,
                              bool allow_handles) {
  if (length < 2 || sig[0] != T_ADDRESS || sig[1] != T_OBJECT ||
      (result != T_VOID && !bamboo_integral(result) &&
       !(allow_handles && bamboo_reference(result)))) return 0;
  int count = 2; // JNIEnv* and receiver or class
  for (int i = 2; i < length; ++i) {
    if (!bamboo_integral(sig[i]) && !(allow_handles && bamboo_reference(sig[i]))) return 0;
    if (++count > Argument::n_int_register_parameters_c) return 0;
    // Only a long consumes two signature slots but a single GPR.
    if (sig[i] == T_LONG && (++i == length || sig[i] != T_VOID)) return 0;
  }
  return count;
}

// Local BL preserves native_return. Frame = saved regs + xregs[8] + 608 bytes.
static void bamboo_emit_inline(MacroAssembler* masm, const BambooGuestStubsV3* table,
                               int args) {
  constexpr int frame_size = 704, xregs = 32, state = 96, domain = 112;
  constexpr int host_sp = 0, host_x18 = 120, host_fp = 192;
  static_assert(std::is_integral<decltype(frame_size)>::value &&
                std::is_integral<decltype(xregs)>::value &&
                std::is_integral<decltype(state)>::value &&
                std::is_integral<decltype(domain)>::value &&
                std::is_integral<decltype(host_sp)>::value &&
                std::is_integral<decltype(host_x18)>::value &&
                std::is_integral<decltype(host_fp)>::value,
                "Guest offsets must select Address(Register, integral)");
  constexpr int vm_tail = state + 576;
  constexpr int saved_version = frame_size + wordSize;
  static_assert(vm_tail + 32 == frame_size, "V5 reserves the last 32 bytes for the VM");
  Label dispatch, done, fpcr_ok, fpsr_ok;
  // Preserve x17, x15 and JNI arguments for tagged dispatch.
  __ ldr(r16, Address(r17));
  __ tbnz(r16, 0, dispatch);
  // For interpreted calls r14 holds a runtime table snapshot. Save its
  // leave entry above the SDK frame before enter clobbers caller-saves.
  const int allocation = frame_size + (table == nullptr ? 16 : 0);
  __ sub(sp, sp, allocation);
  __ stp(rfp, lr, Address(sp));
  __ stp(r19, r20, Address(sp, 16));
  __ mov(rfp, sp);
  __ mov(r19, r16);
  __ str(r1, Address(sp, xregs + wordSize));
  for (int i = 2; i < args; i += 2) {
    Address slot(sp, xregs + i * wordSize);
    if (i + 1 < args) {
      __ stp(as_Register(i), as_Register(i + 1), slot);
    } else {
      __ str(as_Register(i), slot);
    }
  }

  __ mov(r4, r15);
  __ mov(r1, r0);
  __ mov(r0, r19);
  __ add(r2, sp, xregs);
  __ add(r3, sp, state);
  if (table == nullptr) {
    __ ldp(r8, r9, Address(r14, offsetof(BambooGuestStubsV3, enter)));
    __ ldrw(r13, Address(r14, offsetof(BambooGuestStubs, version)));
    __ str(r9, Address(sp, frame_size));
    __ strw(r13, Address(sp, saved_version));
    __ blr(r8);
  } else {
#if BAMBOO_JAVA >= 21
    __ rt_call((address)table->enter);
#else
    __ lea(rscratch1, RuntimeAddress((address)table->enter));
    __ blr(rscratch1);
#endif
  }
  // Failed enter already unwound the bridge. Forward the exception normally.
  __ cbz(r0, done);
  __ get_fpsr(r11);
  __ mrs(3, 4, 4, 0, r10); // FPCR
  __ mov(r16, r0);
  __ ldr(r20, Address(sp, domain));
  __ str(rfp, Address(r20, host_sp));
  __ str(bamboo_x18, Address(r20, host_x18));
  __ stp(r10, r11, Address(r20, host_fp));

  __ ldp(r0, r9, Address(sp, state)); // Guest env and stack pointer
  // Only a successful V5 enter transfers ownership. Preserve the TLS
  // cache at word zero, even across nested Guest -> Java -> Guest calls.
  if (table == nullptr || table->base.version == 5) {
    Label skip_v3;
    if (table == nullptr) {
      __ ldrw(r13, Address(sp, saved_version));
      __ cmpw(r13, 5);
      __ br(Assembler::NE, skip_v3);
    }
    __ lea(r15, Address(rthread, JavaThread::bamboo_carrier_tls_offset()));
    __ add(r12, sp, vm_tail);
    __ ldp(r10, r11, Address(r15, wordSize));
    __ stp(r10, r11, Address(r12));
    __ stp(r9, r20, Address(r15, wordSize));
    __ bind(skip_v3);
  }
  __ ldr(r1, Address(sp, xregs + wordSize));
  for (int i = 2; i < args; i += 2) {
    Address slot(sp, xregs + i * wordSize);
    if (i + 1 < args) {
      __ ldp(as_Register(i), as_Register(i + 1), slot);
    } else {
      __ ldr(as_Register(i), slot);
    }
  }
  __ mov(sp, r9);
  __ blr(r16);
  __ get_fpsr(r13);
  __ mrs(3, 4, 4, 0, r12); // FPCR
  __ mov(r2, r0);
  __ mov(r0, r19);
  // Signals and reverse callouts need the Host x18 before the Host SP.
  __ ldr(bamboo_x18, Address(r20, host_x18));
  __ ldp(r10, r11, Address(r20, host_fp));
  __ cmp(r10, r12);
  __ br(Assembler::EQ, fpcr_ok);
  __ msr(3, 4, 4, 0, r10);
  __ bind(fpcr_ok);
  __ cmp(r11, r13);
  __ br(Assembler::EQ, fpsr_ok);
  __ set_fpsr(r11);
  __ bind(fpsr_ok);
  __ mov(sp, rfp);
  // Restore the enclosing borrow before leave can invoke JNI again.
  if (table == nullptr || table->base.version == 5) {
    Label skip_v3;
    if (table == nullptr) {
      __ ldrw(r13, Address(sp, saved_version));
      __ cmpw(r13, 5);
      __ br(Assembler::NE, skip_v3);
    }
    __ lea(r15, Address(rthread, JavaThread::bamboo_carrier_tls_offset()));
    __ add(r12, sp, vm_tail);
    __ ldp(r10, r11, Address(r12));
    __ stp(r10, r11, Address(r15, wordSize));
    __ bind(skip_v3);
  }
  __ add(r1, sp, state);
  if (table == nullptr) {
    __ ldr(r8, Address(sp, frame_size));
    __ blr(r8);
  } else {
#if BAMBOO_JAVA >= 21
    __ rt_call((address)table->leave);
#else
    __ lea(rscratch1, RuntimeAddress((address)table->leave));
    __ blr(rscratch1);
#endif
  }
  __ bind(done);
  __ ldp(r19, r20, Address(sp, 16));
  __ ldp(rfp, lr, Address(sp));
  __ add(sp, sp, allocation);
  __ ret(lr);

  __ bind(dispatch);
  if (table == nullptr) {
    __ ldr(r16, Address(r14, offsetof(BambooGuestStubs, dispatch)));
  } else {
    __ lea(r16, RuntimeAddress((address)table->base.dispatch));
  }
  __ br(r16);
}

// The interpreter is generated before the host can register a bridge.
// Select a target at invocation time, preserving x0..x7, v0..v7, r19
// (result handler), r20 (esp) and the interpreter's original blr r10.
void bamboo_select_interpreter_target(MacroAssembler* masm, Label& guest_entry) {
  Label ordinary;
  __ mov(r14, (address)&bamboo_guest_stubs);
  __ ldar(r14, r14);
  __ cbz(r14, ordinary);
  __ ldrw(r11, Address(r14, offsetof(BambooGuestStubs, version)));
  Label inline_version;
  __ cmpw(r11, 3);
  __ br(Assembler::EQ, inline_version);
  __ cmpw(r11, 5);
  __ br(Assembler::NE, ordinary);
  __ bind(inline_version);
  __ ldr(r11, Address(r14, offsetof(BambooGuestStubs, stubs)));
  __ sub(r11, r10, r11);
  __ lsr(r13, r11, exact_log2(bamboo_stub_count * bamboo_stub_stride));
  __ cbnz(r13, ordinary);
  __ tst(r11, bamboo_stub_stride - 1);
  __ br(Assembler::NE, ordinary);
  __ ldr(r17, Address(r14, offsetof(BambooGuestStubs, slots)));
  static_assert(bamboo_stub_stride == 2 * wordSize, "stub to slot scale");
  __ add(r17, r17, r11, Assembler::LSR, 1);
  __ lea(r15, Address(rthread, JavaThread::bamboo_carrier_tls_offset()));
  __ adr(r10, guest_entry);
  __ bind(ordinary);
}

void bamboo_emit_interpreter_entry(MacroAssembler* masm) {
  __ emit_int32(0xd503245f); // BTI c
  // Tagged bindings, including stacked arguments, dispatch before SP changes.
  bamboo_emit_inline(masm, nullptr, 8);
}
#endif
#endif
