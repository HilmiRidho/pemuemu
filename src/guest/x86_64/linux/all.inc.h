/* src/guest/x86_64/linux/all.inc.h - manifest: Linux layer for an x86_64 guest. SPDX-License-Identifier: Apache-2.0
 * Comes after the CPU core (guest/x86_64/cpu/) and the JIT, which it drives. src/os/linux/ holds what every 64-bit guest shares (host syscall hook-up, signal state
 * and host handlers, brk, ELF loader, execve, threads / clone, /proc/self, main); the files here are the x86_64 part. Order matters: each file uses what the ones above it define. */
#include "../../../os/linux/state.inc.h"            /* process-wide state of the Linux layer (strace output, clone state, signal trampoline page) */
#include "../../../os/linux/host_syscall.inc.h"   /* also pulls in the arch-neutral built-in proot (src/proot/) */
#include "guest.inc.h"                            /* x86_64 hooks for the shared files: ELF machine, auxv, registers, thread / clone, fault pc */
#include "../../../os/linux/signal.inc.h"
#include "sigframe.inc.h"                         /* x86_64 signal frame (deliver_sig, rt_sigreturn) */
#include "sigframe32.inc.h"                       /* i386 signal frame (deliver_sig32, sigreturn), for a guest in 32-bit mode */
#include "abi.inc.h"                              /* open flags, struct stat, MAP_32BIT; includes os/linux/brk.inc.h */
#include "../../../os/linux/pidns.inc.h"           /* PID namespaces: table, numbering, init exit */
#include "../../../os/linux/pidns_futex.inc.h"     /* PI and robust futexes inside a PID namespace */
#include "../../../os/linux/execve.inc.h"
#include "sysnum.inc.h"                           /* x86_64 syscall numbers that pass through */
#include "../../../os/linux/thread.inc.h"
#include "../../../os/linux/procself.inc.h"
#include "procfake.inc.h"                         /* /proc/cpuinfo, /proc/self/exe patching, getdents */
#include "image_syscalls.inc.h"                         /* image rootfs (--img): syscalls on image paths and image fds, mmap; used first by core_sys */
#include "uring.inc.h"                           /* io_uring emulated in userspace (io_uring_setup / enter / register); runs ring operations through gsys_body */
#include "compat32.inc.h"                         /* i386 syscall ABI (int 0x80): compat32_gsys() and the parts it includes */
#include "jit_hooks.inc.h"                       /* the Linux layer's calls into the CPU core / JIT: address-space changes, start-up (the core knows no system call numbers) */
#include "open7.inc.h"                          /* O_EMPTYPATH, OPENAT2_REGULAR, openat2 flag check (Linux 7.x) */
#include "mseal.inc.h"                            /* mseal(2) emulated: the table of sealed ranges and the checks of the memory calls (Linux 7.3.6 mm/) */
#include "newcalls.inc.h"                       /* cachestat, futex_wake / wait / requeue / waitv(1) emulated (Linux 7.3.6 mm/filemap.c, kernel/futex/) */
#include "syscall.inc.h"                          /* dispatch: core_sys, gsys, do_syscall */
#include "pidns_sys.inc.h"                        /* PID namespaces: gsys_body() around gsys_raw() */
#include "console_dev.inc.h"                      /* /dev/console is character device 5:1 (Linux 7.3.6 drivers/tty/tty_io.c) */
#include "cpu_loop.inc.h"
#include "../../../os/linux/elfload.inc.h"
#include "start32.inc.h"                          /* i386 process set-up (called by main) */
#include "../../../os/linux/main.inc.h"
