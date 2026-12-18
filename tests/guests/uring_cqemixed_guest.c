/* Freestanding guest used by tests/integration/uring_cqemixed.sh (x86_64 under `pemu`; raw syscalls, no libc).  SPDX-License-Identifier: Apache-2.0
 * IORING_SETUP_CQE_MIXED of Linux 7.3.6 (io_uring/io_uring.c: io_cqe_cache_refill, io_get_cqe_overflow, io_fill_nop_cqe; io_uring.h: ctx_cqe32_flags): a 32-byte
 * CQE (IORING_CQE_F_32) takes two contiguous slots, a filler CQE (IORING_CQE_F_SKIP) goes into the last slot before the wrap.  Prints "name=RESULT", compared
 * with tests/data/uring_cqemixed.expected (written from the kernel source, not from pemu). */
typedef long i64; typedef unsigned long u64; typedef unsigned u32; typedef int s32; typedef unsigned short u16;
static i64 sc(i64 n,i64 a,i64 b,i64 c,i64 d,i64 e,i64 f){register i64 r10 __asm__("r10")=d,r8 __asm__("r8")=e,r9 __asm__("r9")=f;i64 r;__asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");return r;}
static void out(const char*s){u64 n=0;while(s[n])n++;sc(1,1,(i64)s,n,0,0,0);}
static void num(i64 v){char b[24];int i=23;b[i]=0;int neg=v<0;u64 u=neg?-v:v;do{b[--i]='0'+u%10;u/=10;}while(u);if(neg)b[--i]='-';out(b+i);}
static void kv(const char*k,i64 v){out(k);out("=");num(v);out("\n");}
struct rg { i64 fd; unsigned char *m, *sqes; u32 *sqt, *arr, *cqh, *cqt; u32 cqsz, cqmask, sqmask, cqes; };
static int mk(struct rg *r, u32 n, u32 flags) {
  u32 p[30]; for (int i = 0; i < 30; i++) p[i] = 0; p[2] = flags; p[1] = (flags & 8) ? 4 : 0;
  r->fd = sc(425, n, (i64) p, 0, 0, 0, 0); if (r->fd < 0) return (int) r->fd;
  r->cqsz = (flags & (1u << 11)) ? 32 : 16; r->cqes = p[25];
  u64 sz = p[16] + (u64) p[0] * 4, cz = p[25] + (u64) p[1] * r->cqsz; if (cz > sz) sz = cz;
  r->m = (unsigned char *) sc(9, 0, sz, 3, 1 /* MAP_SHARED */, r->fd, 0);
  r->sqes = (unsigned char *) sc(9, 0, (u64) p[0] * 64, 3, 1, r->fd, 0x10000000);
  r->sqt = (u32 *) (r->m + p[11]); r->sqmask = *(u32 *) (r->m + p[12]); r->arr = (u32 *) (r->m + p[16]);
  r->cqh = (u32 *) (r->m + p[20]); r->cqt = (u32 *) (r->m + p[21]); r->cqmask = *(u32 *) (r->m + p[22]);
  return 0;
}
static i64 sub(struct rg *r, u32 nf, u32 len, u64 off, u64 addr, u64 ud) {          /* one NOP through the ring: the enter() result */
  u32 t = *r->sqt; unsigned char *s = r->sqes + (u64) (t & r->sqmask) * 64;
  for (int i = 0; i < 64; i++) s[i] = 0;
  *(u64 *) (s + 8) = off; *(u64 *) (s + 16) = addr; *(u32 *) (s + 24) = len; *(u32 *) (s + 28) = nf; *(u64 *) (s + 32) = ud;
  r->arr[t & r->sqmask] = t & r->sqmask; __atomic_store_n(r->sqt, t + 1, __ATOMIC_RELEASE);
  return sc(426, r->fd, 1, 0, 0, 0, 0);
}
static void pop(struct rg *r, const char *n) {                    /* one 16-byte slot of the CQ as two raw words */
  u32 h = *r->cqh; u64 *c = (u64 *) (r->m + r->cqes + (u64) (h & r->cqmask) * 16);
  out(n); out(" w0="); num((i64) c[0]); out(" w1="); num((i64) c[1]); out("\n"); __atomic_store_n(r->cqh, h + 1, __ATOMIC_RELEASE);
}
#define CQSIZE 8u
#define CQE32R (1u << 11)
#define CQE_MIXED (1u << 18)
__attribute__((noreturn, force_align_arg_pointer)) void _start(void){
  struct rg a;
  kv("cqe32 + mixed", mk(&a, 4, CQE32R | CQE_MIXED));
  kv("setup", mk(&a, 4, CQE_MIXED | CQSIZE));                    /* 4 SQ entries, 4 CQ slots */
  sub(&a, 0, 0, 0, 0, 1); sub(&a, 32 | 1 /* NOP_CQE32 + INJECT_RESULT */, 5, 0x1111, 0x2222, 2); sub(&a, 0, 0, 0, 0, 3);
  kv("cq tail", *a.cqt);
  pop(&a, "plain"); pop(&a, "big"); pop(&a, "big extra"); pop(&a, "plain");
  sub(&a, 0, 0, 0, 0, 4); sub(&a, 0, 0, 0, 0, 5); sub(&a, 0, 0, 0, 0, 6);
  pop(&a, "p4"); pop(&a, "p5"); pop(&a, "p6");                   /* tail is 7: the next big CQE would start on the last slot */
  sub(&a, 32 | 1, 0, 0xAAAA, 0xBBBB, 9);
  kv("cq tail after filler", *a.cqt);
  pop(&a, "filler"); pop(&a, "big"); pop(&a, "big extra");
  sc(231, 0, 0, 0, 0, 0, 0);
  for (;;) ;
}
