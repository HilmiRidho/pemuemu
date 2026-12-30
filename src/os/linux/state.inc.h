/* src/os/linux/state.inc.h - process-wide state of the Linux layer that used to sit in the CPU core. SPDX-License-Identifier: Apache-2.0
 * First file of the Linux layer (guest/<arch>/linux/all.inc.h includes it before anything else). Nothing here is known to src/guest/<arch>/cpu/ or src/jit/:
 * the core only sees the PemuOS table (cpu.inc.h). */
/* Linux / POSIX headers the core does not need (it used to include them in cpu.inc.h): the Linux layer and src/proot/ use them */
#include <ucontext.h>
#include <sys/epoll.h>
#include <sys/wait.h>
#include <sys/auxv.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <poll.h>
#include <sched.h>
#include <sys/utsname.h>
#include <elf.h>
#include <stdarg.h>
#define PEMU_HAVE_TRACE 1                  /* src/proot/ may log with core_tr when g_trace is set */
static __thread int g_is_thread;           /* set in threads created by CLONE_THREAD */
static __thread u64 g_clear_tid;           /* CLONE_CHILD_CLEARTID address of this thread */
static char g_self[4096];                  /* host path of the running emulator image (re-exec, /proc/self/exe) */
static u64 g_tramp;                        /* page with the guest's signal-return trampoline */
/* system call trace output: "[pid] text". With PEMU_STRACE_FILE=<host path> it is appended to that file (opened per line, so a guest that dup2()s over
 * fd 2 or closes every fd >= 3 cannot hide it); otherwise it goes to stderr. g_trace (the on / off switch) belongs to the core, cpu.inc.h. */
static void core_tr(const char *fmt, ...) {
    char b[1024]; int n = snprintf(b, sizeof b, "[%d] ", (int) host_getpid());
    va_list ap; va_start(ap, fmt); int m = vsnprintf(b + n, sizeof b - (size_t) n, fmt, ap); va_end(ap);
    if (m < 0) return;
    n += m; if (n >= (int) sizeof b) n = (int) sizeof b - 1;
    const char *f = getenv("PEMU_STRACE_FILE");
    int fd = f && *f ? host_open(f, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644) : 2;
    if (fd < 0) fd = 2;
    if (host_write(fd, b, (size_t) n) < 0) { }
    if (fd != 2) host_close(fd);
}
