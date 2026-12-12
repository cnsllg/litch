#include "platform/sandbox.h"

#if defined(__PS4__)

#include <errno.h>
#include <stdint.h>
#include <unistd.h>

#include <orbis/libkernel.h>

#include "app/logger.h"
#include "platform/ps4_syscall.h"

namespace litch::platform {
namespace {

// GoldHEN Plugin SDK command interface (syscall 500). Layouts and command
// numbers follow the MIT-licensed GoldHEN SDK public header: command 0
// returns the SDK version, 2 (jailbreak) saves the process credentials,
// prison and root/jail dirs into the backup and installs the system's,
// 3 (unjailbreak) writes a backup back.
struct JailbreakBackup {
    uint32_t cr_uid;
    uint32_t cr_ruid;
    uint32_t cr_rgid;
    uint32_t cr_groups;
    uint64_t cr_paid;
    uint64_t cr_caps[2];
    void* cr_prison;
    void* fd_cdir;
    void* fd_jdir;
    void* fd_rdir;
};

constexpr long kSysGoldhenSdk = 500;
constexpr long kCmdVersion = 0;
constexpr long kCmdJailbreak = 2;
constexpr long kCmdUnjailbreak = 3;
constexpr int kFreeBsdSigSys = 12;  // kernel numbering; <signal.h> has Linux's 31

int GoldhenSdkCmd(long cmd, void* data) {
    return (int)Ps4Syscall3(kSysGoldhenSdk, cmd, (long)(intptr_t)data, 0);
}

// Kernel-layout sigaction, called through libkernel's entry point: the
// toolchain headers describe the Linux struct/numbering, while the kernel
// expects its own. Only used to park SIGSYS at SIG_IGN while probing
// syscall 500, so a console without GoldHEN fails with ENOSYS instead of
// the process dying from the unhandled SIGSYS.
struct KernelSigaction {
    void (*handler)(int);
    int flags;
    uint32_t mask[4];
};
extern "C" int FbsdSigaction(int signum, const KernelSigaction* act,
                             KernelSigaction* oldAct) __asm__("sigaction");

class IgnoreBadSyscall {
public:
    IgnoreBadSyscall() {
        KernelSigaction ignore{};
        ignore.handler = reinterpret_cast<void (*)(int)>(1);  // SIG_IGN
        saved_ = FbsdSigaction(kFreeBsdSigSys, &ignore, &old_) == 0;
    }
    ~IgnoreBadSyscall() {
        if (saved_) FbsdSigaction(kFreeBsdSigSys, &old_, nullptr);
    }

private:
    KernelSigaction old_{};
    bool saved_ = false;
};

JailbreakBackup g_backup{};
bool g_lifted = false;

}  // namespace

bool LeaveSandbox() {
    if (g_lifted) return true;
    auto& log = app::GetLogger();
    log.Info("sandbox: uid=%u sandbox=%d (before)", (unsigned)getuid(),
             (int)sceKernelIsInSandbox());

    uint32_t version = 0;
    int err = 0;
    {
        IgnoreBadSyscall guard;
        errno = 0;
        version = (uint32_t)GoldhenSdkCmd(kCmdVersion, nullptr);
        err = errno;
    }
    if (version == 0 || version == 0xFFFFFFFFu) {
        log.Warn("sandbox: GoldHEN SDK does not answer syscall 500 (errno %d); staying sandboxed", err);
        return false;
    }
    log.Info("sandbox: GoldHEN SDK version %u.%02x", (unsigned)(version >> 8),
             (unsigned)(version & 0xFF));

    int rc = 0;
    {
        IgnoreBadSyscall guard;
        errno = 0;
        rc = GoldhenSdkCmd(kCmdJailbreak, &g_backup);
        err = errno;
    }
    if (rc != 0) {
        log.Warn("sandbox: GoldHEN jailbreak failed rc=%d errno=%d; staying sandboxed", rc, err);
        return false;
    }
    g_lifted = true;
    log.Info("sandbox: jailbreak done uid=%u sandbox=%d (after)", (unsigned)getuid(),
             (int)sceKernelIsInSandbox());
    return sceKernelIsInSandbox() == 0;
}

void RestoreSandbox() {
    if (!g_lifted) return;
    int rc = 0;
    {
        IgnoreBadSyscall guard;
        rc = GoldhenSdkCmd(kCmdUnjailbreak, &g_backup);
    }
    g_lifted = false;
    app::GetLogger().Info("sandbox: restored app credentials rc=%d uid=%u sandbox=%d", rc,
                          (unsigned)getuid(), (int)sceKernelIsInSandbox());
}

bool SandboxLifted() { return g_lifted; }

}  // namespace litch::platform

#else  // !defined(__PS4__)

namespace litch::platform {
bool LeaveSandbox() { return false; }
void RestoreSandbox() {}
bool SandboxLifted() { return false; }
}  // namespace litch::platform

#endif
