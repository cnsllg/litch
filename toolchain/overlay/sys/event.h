/* Litch overlay: <sys/event.h> for PS4.
 * OpenOrbis does not provide this header, even though kqueue()/kevent()
 * are provided by the PS4 libkernel (FreeBSD 9 kernel) and used by aria2
 * (KqueueEventPoll). struct kevent & its basic constants are already
 * are defined by OpenOrbis in <orbis/_types/kernel.h> (same layout),
 * so this header only includes it and adds what is missing:
 * EV_SET plus the kqueue()/kevent() declarations.
 * Installed by build-aria2.sh to $LITCH_BUILD/sysroot/include/sys/event.h.
 */
#ifndef LITCH_SYS_EVENT_H
#define LITCH_SYS_EVENT_H

#include <stdint.h>
#include <sys/types.h>
#include <time.h>

#if defined(__has_include)
#  if __has_include(<orbis/_types/kernel.h>)
#    include <orbis/_types/kernel.h>
#  endif
#endif

struct kevent; /* if kernel.h was not included, a declaration alone is not enough;
                  the PS4 toolchain always has it. */

#ifndef EV_SET
#define EV_SET(kevp_, a, b, c, d, e, f)            \
    do {                                           \
        struct kevent *kevp = (kevp_);             \
        (kevp)->ident = (a);                       \
        (kevp)->filter = (b);                      \
        (kevp)->flags = (c);                       \
        (kevp)->fflags = (d);                      \
        (kevp)->data = (e);                        \
        (kevp)->udata = (f);                       \
    } while (0)
#endif

#ifndef EV_ONESHOT
#define EV_ONESHOT 0x0010
#endif
#ifndef EV_CLEAR
#define EV_CLEAR 0x0020
#endif
#ifndef EV_RECEIPT
#define EV_RECEIPT 0x0040
#endif
#ifndef EV_DISPATCH
#define EV_DISPATCH 0x0080
#endif
#ifndef EV_EOF
#define EV_EOF 0x8000
#endif
#ifndef EV_ERROR
#define EV_ERROR 0x4000
#endif

#ifdef __cplusplus
extern "C" {
#endif
int kqueue(void);
int kevent(int kq, const struct kevent *changelist, int nchanges,
           struct kevent *eventlist, int nevents,
           const struct timespec *timeout);
#ifdef __cplusplus
}
#endif

#endif /* LITCH_SYS_EVENT_H */
