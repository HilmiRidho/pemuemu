/* Freestanding guest used by tests/integration/uring_mixed.sh (x86_64 under `pemu`; raw syscalls, no libc).  SPDX-License-Identifier: Apache-2.0
 * IORING_SETUP_SQE_MIXED of Linux 7.3.6 (io_uring/io_uring.c: io_init_req, io_uring_validate_setup_flags, rings_size): NOP128 / URING_CMD128 take two SQ
 * entries, EINVAL when there is no room for the second one or the ring is not mixed.  Prints "name=RESULT", compared with tests/data/uring_mixed.expected
 * (written from the kernel source, not from pemu). */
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
/* queue one SQE (128 = two entries) in sqes slot `slot`; the array entries are the slots */
static void put(struct rg *r, u32 slot, int is128, u32 opc, s32 fd, u32 len, u32 xf, u64 ud) {
  u32 t = *r->sqt; unsigned char *s = r->sqes + (u64) slot * 64;
  for (int i = 0; i < (is128 ? 128 : 64); i++) s[i] = 0;
  s[0] = (unsigned char) opc; *(s32 *) (s + 4) = fd; *(u32 *) (s + 24) = len; *(u32 *) (s + 28) = xf; *(u64 *) (s + 32) = ud;
  r->arr[t & r->sqmask] = slot; if (is128) r->arr[(t + 1) & r->sqmask] = slot + 1;
  __atomic_store_n(r->sqt, t + (is128 ? 2 : 1), __ATOMIC_RELEASE);
}
static i64 cqe(struct rg *r, u64 *ud) {                           /* pops one CQE: its res, user_data in *ud (-1000: none) */
  u32 h = *r->cqh; if (h == __atomic_load_n(r->cqt, __ATOMIC_ACQUIRE)) return -1000;
  unsigned char *c = r->m + r->cqes + (u64) (h & r->cqmask) * r->cqsz;
  i64 res = *(s32 *) (c + 8); *ud = *(u64 *) c; __atomic_store_n(r->cqh, h + 1, __ATOMIC_RELEASE); return res;
}
#define MIXED (1u << 19)
#define OP_NOP 0
#define OP_NOP128 63
#define OP_CMD128 64
__attribute__((noreturn, force_align_arg_pointer)) void _start(void){
  struct rg a, b, c; u64 ud;
  kv("setup sqe128+mixed", mk(&a, 4, (1u << 10) | MIXED));
  kv("setup mixed, 1 entry", mk(&a, 1, MIXED));
  kv("setup mixed", mk(&a, 4, MIXED));
  put(&a, 0, 0, OP_NOP, -1, 0, 0, 1); put(&a, 1, 1, OP_NOP128, -1, 9, 1 /* INJECT_RESULT */, 2);
  kv("submit nop + nop128", sc(426, a.fd, 3, 0, 0, 0, 0));
  kv("cqe1", cqe(&a, &ud)); kv("ud1", ud); kv("cqe2", cqe(&a, &ud)); kv("ud2", ud); kv("no more", cqe(&a, &ud));
  put(&a, 3, 0, OP_NOP128, -1, 0, 0, 3);                       /* head is 3: the entry after it would be slot 0 again, but slot 3 is the last: no room */
  kv("nop128 on the last slot", sc(426, a.fd, 1, 0, 0, 0, 0)); kv("res", cqe(&a, &ud)); kv("ud3", ud);
  kv("setup mixed 2", mk(&b, 4, MIXED));
  put(&b, 0, 0, OP_NOP128, -1, 0, 0, 4);
  kv("nop128, to_submit 1", sc(426, b.fd, 1, 0, 0, 0, 0)); kv("res", cqe(&b, &ud));
  put(&b, 1, 1, OP_CMD128, 1, 0, 0, 5);
  kv("cmd128 on stdout", sc(426, b.fd, 2, 0, 0, 0, 0)); kv("res", cqe(&b, &ud)); kv("ud5", ud);
  kv("setup plain", mk(&c, 4, 0));
  put(&c, 0, 1, OP_NOP128, -1, 0, 0, 6);
  kv("nop128 on a plain ring", sc(426, c.fd, 2, 0, 0, 0, 0)); kv("res", cqe(&c, &ud));
  sc(231, 0, 0, 0, 0, 0, 0);
  for (;;) ;
}
