/* Freestanding guest used by tests/integration/uring_rewind.sh (x86_64 under `pemu`; raw syscalls, no libc).  SPDX-License-Identifier: Apache-2.0
 * IORING_SETUP_SQ_REWIND of Linux 7.3.6 (io_uring/io_uring.c: io_uring_sanitise_params, io_submit_sqes, io_commit_sqring): the SQ head and tail are ignored,
 * the SQEs are read from slot 0 on at every io_uring_enter().  Prints "name=RESULT", compared with tests/data/uring_rewind.expected (written from the kernel
 * source, not from pemu). */
typedef long i64; typedef unsigned long u64; typedef unsigned u32; typedef int s32; typedef unsigned short u16;
static i64 sc(i64 n,i64 a,i64 b,i64 c,i64 d,i64 e,i64 f){register i64 r10 __asm__("r10")=d,r8 __asm__("r8")=e,r9 __asm__("r9")=f;i64 r;__asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");return r;}
static void out(const char*s){u64 n=0;while(s[n])n++;sc(1,1,(i64)s,n,0,0,0);}
static void num(i64 v){char b[24];int i=23;b[i]=0;int neg=v<0;u64 u=neg?-v:v;do{b[--i]='0'+u%10;u/=10;}while(u);if(neg)b[--i]='-';out(b+i);}
static void kv(const char*k,i64 v){out(k);out("=");num(v);out("\n");}
struct rg { i64 fd; unsigned char *m, *sqes; u32 *sqt, *arr, *cqh, *cqt; u32 cqsz, cqmask, sqmask, cqes; };
static int mk(struct rg *r, u32 n, u32 flags) {
  u32 p[30]; for (int i = 0; i < 30; i++) p[i] = 0; p[2] = flags;
  r->fd = sc(425, n, (i64) p, 0, 0, 0, 0); if (r->fd < 0) return (int) r->fd;
  r->cqsz = (flags & (1u << 11)) ? 32 : 16; r->cqes = p[25];
  u64 sz = p[16] + (u64) p[0] * 4, cz = p[25] + (u64) p[1] * r->cqsz; if (cz > sz) sz = cz;
  r->m = (unsigned char *) sc(9, 0, sz, 3, 1 /* MAP_SHARED */, r->fd, 0);
  r->sqes = (unsigned char *) sc(9, 0, (u64) p[0] * 64, 3, 1, r->fd, 0x10000000);
  r->sqt = (u32 *) (r->m + p[11]); r->sqmask = *(u32 *) (r->m + p[12]); r->arr = (u32 *) (r->m + p[16]);
  r->cqh = (u32 *) (r->m + p[20]); r->cqt = (u32 *) (r->m + p[21]); r->cqmask = *(u32 *) (r->m + p[22]);
  return 0;
}
static i64 cqe(struct rg *r, u64 *ud) {                           /* pops one CQE: its res, user_data in *ud (-1000: none) */
  u32 h = *r->cqh; if (h == __atomic_load_n(r->cqt, __ATOMIC_ACQUIRE)) return -1000;
  unsigned char *c = r->m + r->cqes + (u64) (h & r->cqmask) * r->cqsz;
  i64 res = *(s32 *) (c + 8); *ud = *(u64 *) c; __atomic_store_n(r->cqh, h + 1, __ATOMIC_RELEASE); return res;
}
static void clr(struct rg *r, u32 n) { for (u32 i = 0; i < n * 64; i++) r->sqes[i] = 0; }
static void nop(struct rg *r, u32 slot, u32 inj, u64 ud) { unsigned char *s = r->sqes + (u64) slot * 64; *(u32 *) (s + 24) = inj; *(u32 *) (s + 28) = 1; *(u64 *) (s + 32) = ud; }
#define NOSQA (1u << 16)
#define REWIND (1u << 20)
#define MIXED (1u << 19)
__attribute__((noreturn, force_align_arg_pointer)) void _start(void){
  struct rg a, m; u64 ud;
  kv("rewind without NO_SQARRAY", mk(&a, 4, REWIND));
  kv("rewind + SQPOLL", mk(&a, 4, REWIND | NOSQA | 2u));
  kv("setup", mk(&a, 4, REWIND | NOSQA));
  nop(&a, 0, 1, 10); nop(&a, 1, 2, 11);
  kv("submit two", sc(426, a.fd, 2, 0, 0, 0, 0));
  kv("cqe1", cqe(&a, &ud)); kv("ud", ud); kv("cqe2", cqe(&a, &ud)); kv("ud", ud);
  clr(&a, 4); nop(&a, 0, 7, 12);                                   /* the tail was never touched: slot 0 again */
  kv("submit one", sc(426, a.fd, 1, 0, 0, 0, 0)); kv("cqe", cqe(&a, &ud)); kv("ud", ud);
  kv("sq tail untouched", *a.sqt);
  clr(&a, 4);                                                      /* four zero SQEs are four NOPs */
  kv("submit four", sc(426, a.fd, 4, 0, 0, 0, 0));
  for (int i = 0; i < 4; i++) kv("cqe", cqe(&a, &ud));
  kv("no more", cqe(&a, &ud));
  kv("setup mixed", mk(&m, 4, REWIND | NOSQA | MIXED));
  nop(&m, 0, 9, 20); m.sqes[0] = 63;                               /* NOP128 in slots 0 and 1, then two NOPs in 2 and 3 */
  kv("submit mixed", sc(426, m.fd, 4, 0, 0, 0, 0));
  kv("cqe1", cqe(&m, &ud)); kv("ud", ud); kv("cqe2", cqe(&m, &ud)); kv("cqe3", cqe(&m, &ud)); kv("no more", cqe(&m, &ud));
  sc(231, 0, 0, 0, 0, 0, 0);
  for (;;) ;
}
