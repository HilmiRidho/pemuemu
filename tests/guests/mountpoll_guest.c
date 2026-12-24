/* Freestanding guest of tests/integration/mountpoll.sh (x86_64 under `pemu login`; raw syscalls).  SPDX-License-Identifier: Apache-2.0
 * /proc/self/mountinfo in an epoll set, as libmount's monitor (so systemd) uses it: Linux 7.3.6 fs/proc_namespace.c mounts_poll() is always readable (EPOLLIN |
 * EPOLLRDNORM) and adds EPOLLERR | EPOLLPRI once for each change of the mount table of the namespace.  Prints "name=value", compared with
 * tests/data/mountpoll.expected (written from the kernel source, not from pemu). */
typedef long i64; typedef unsigned long u64; typedef unsigned u32;
static i64 sc(i64 n,i64 a,i64 b,i64 c,i64 d,i64 e,i64 f){register i64 r10 __asm__("r10")=d,r8 __asm__("r8")=e,r9 __asm__("r9")=f;i64 r;__asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");return r;}
static void out(const char*s){u64 n=0;while(s[n])n++;sc(1,1,(i64)s,n,0,0,0);}
static void num(i64 v){char b[24];int i=23;b[i]=0;int neg=v<0;u64 u=neg?-v:v;do{b[--i]='0'+u%10;u/=10;}while(u);if(neg)b[--i]='-';out(b+i);}
static void kv(const char*k,i64 v){out(k);out("=");num(v);out("\n");}
struct __attribute__((packed)) ev { u32 events; u64 data; };
static i64 add(int ep, int fd, u32 events, u64 data) { struct ev e = { events, data }; return sc(233, ep, 1 /* ADD */, fd, (i64) &e, 0, 0); }
/* epoll_wait: the number of events, the first one's bits and data into *ev / *dt */
static i64 wait(int ep, u32 *ev, u64 *dt, int ms) { struct ev e[4]; i64 n = sc(232, ep, (i64) e, 4, ms, 0, 0); *ev = n > 0 ? e[0].events : 0; *dt = n > 0 ? e[0].data : 0; return n; }
static void show(const char *name, int ep, int ms) { u32 ev; u64 dt; i64 n = wait(ep, &ev, &dt, ms); out(name); out(": n="); num(n); out(" events="); num(ev); out(" data="); num((i64) dt); out("\n"); }
__attribute__((noreturn, force_align_arg_pointer)) void _start(void) {
    int mi = (int) sc(2, (i64) "/proc/self/mountinfo", 0, 0, 0, 0, 0);
    kv("open", mi >= 0);
    int ep = (int) sc(291, 0x80000, 0, 0, 0, 0, 0), ep2 = (int) sc(291, 0x80000, 0, 0, 0, 0, 0), ep3 = (int) sc(291, 0x80000, 0, 0, 0, 0, 0);
    kv("add PRI", add(ep, mi, 2, 0x1234));
    kv("add IN", add(ep2, mi, 1, 0x55));
    kv("add PRI|ET", add(ep3, mi, 2u | (1u << 31), 0x66));
    show("quiet", ep, 0);
    show("level IN is always ready", ep2, 0);
    show("ET with no change", ep3, 0);
    sc(83, (i64) "/mnt", 0755, 0, 0, 0, 0); sc(83, (i64) "/mnt2", 0755, 0, 0, 0, 0);
    kv("mount", sc(165, (i64) "tmpfs", (i64) "/mnt", (i64) "tmpfs", 0, (i64) "mode=0755", 0));
    show("after mount", ep, 0);
    show("taken: nothing again", ep, 0);
    show("ET after the change", ep3, 0);
    i64 pid = sc(57, 0, 0, 0, 0, 0, 0);                         /* fork: another process mounts, this one waits in epoll_wait */
    if (pid == 0) { sc(35, (i64) (struct { i64 s, n; }[]) { { 0, 300000000 } }, 0, 0, 0, 0, 0); i64 r = sc(165, (i64) "tmpfs", (i64) "/mnt2", (i64) "tmpfs", 0, (i64) "mode=0755", 0); sc(60, r == 0 ? 0 : 1, 0, 0, 0, 0, 0); }
    show("the child mounts, the parent waits", ep, 3000);
    int st = 0; sc(61, pid, (i64) &st, 0, 0, 0, 0); kv("child status", st);
    kv("umount", sc(166, (i64) "/mnt", 0, 0, 0, 0, 0));
    show("after umount", ep, 0);
    show("once", ep, 0);
    sc(231, 0, 0, 0, 0, 0, 0);
    for (;;) ;
}
