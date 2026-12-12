#pragma once

#if defined(__PS4__)

namespace litch::platform {

// Direct FreeBSD syscall (rax = number, args in rdi/rsi/rdx, error =
// carry set with rax = errno). Sandboxed apps get EPERM for most raw
// syscalls; callers that need them (statfs, GoldHEN SDK) run after
// LeaveSandbox(). Returns -errno on failure.
inline long Ps4Syscall3(long num, long a1, long a2, long a3) {
    long ret = 0;
    long carry = 0;
    __asm__ volatile("syscall\n\tsetc %b1"
                     : "=a"(ret), "=r"(carry)
                     : "a"(num), "D"(a1), "S"(a2), "d"(a3)
                     : "rcx", "r11", "memory");
    return carry ? -ret : ret;
}

}  // namespace litch::platform

#endif  // defined(__PS4__)
