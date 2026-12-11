/* Litch overlay: <sys/event.h> untuk PS4.
 * OpenOrbis tidak menyediakan header ini, padahal kqueue()/kevent()
 * disediakan libkernel PS4 (kernel FreeBSD 9) dan dipakai aria2
 * (KqueueEventPoll). struct kevent & konstanta dasarnya sudah
 * didefinisikan OpenOrbis di <orbis/_types/kernel.h> (layout sama),
 * jadi header ini hanya meng-include-nya dan menambah yang belum ada:
 * EV_SET serta deklarasi kqueue()/kevent().
 * Dipasang build-aria2.sh ke $LITCH_BUILD/sysroot/include/sys/event.h.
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

struct kevent; /* bila kernel.h tidak ter-include, deklarasi saja tidak cukup;
                  di PS4 toolchain selalu ada. */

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
