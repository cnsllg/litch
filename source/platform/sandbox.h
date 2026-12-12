#pragma once

namespace litch::platform {

// Leave the PS4 app sandbox through GoldHEN's SDK interface (syscall 500,
// GoldHEN 2.3+): the kernel saves this process's credentials/prison and
// replaces them with the system's, which lifts the EPERM that sandboxed
// processes get for syscalls such as statfs. Call once on the main thread
// before worker threads start. Returns false (no change) when the GoldHEN
// SDK does not answer; the app then keeps running sandboxed.
bool LeaveSandbox();

// Hand the original credentials back (see LeaveSandbox). No-op when the
// sandbox was never lifted.
void RestoreSandbox();

bool SandboxLifted();

}  // namespace litch::platform
