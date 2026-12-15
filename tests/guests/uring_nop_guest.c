/* Freestanding guest used by tests/integration/uring_nop.sh (x86_64 under `pemu`; raw syscalls, no libc).  SPDX-License-Identifier: Apache-2.0
 * IORING_OP_NOP with the nop_flags of Linux 7.3.6 (io_uring/nop.c): INJECT_RESULT, FILE, FIXED_FILE, FIXED_BUFFER, TW, CQE32, the EINVAL of an unknown
 * flag bit and of CQE32 on a ring with 16-byte CQEs.  Prints "name=RESULT", compared with tests/data/uring_nop.expected (written from nop.c, not from pemu). */
typedef long i64; typedef unsigned long u64; typedef unsigned u32; typedef int s32; typedef unsigned short u16;
static i64 sc(i64 n,i64 a,i64 b,i64 c,i64 d,i64 e,i64 f){register i64 r10 __asm__("r10")=d,r8 __asm__("r8")=e,r9 __asm__("r9")=f;i64 r;__asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");return r;}
static void out(const char*s){u64 n=0;while(s[n])n++;sc(1,1,(i64)s,n,0,0,0);}
static void num(i64 v){char b[24];int i=23;b[i]=0;int neg=v<0;u64 u=neg?-v:v;do{b[--i]='0'+u%10;u/=10;}while(u);if(neg)b[--i]='-';out(b+i);}
static void kv(const char*k,i64 v){out(k);out("=");num(v);out("\n");}
struct rg { i64 fd; unsigned char *m, *sqes; u32 *sqt, *arr, *cqh, *cqt; u32 cqsz, cqmask, sqmask, cqes; };
static int mk(struct rg *r, u32 flags) {
  u32 p[30]; for (int i = 0; i < 30; i++) p[i] = 0; p[2] = flags;
  r->fd = sc(425, 4, (i64) p, 0, 0, 0, 0); if (r->fd < 0) return -1;
  r->cqsz = (flags & (1u << 11)) ? 32 : 16; r->cqes = p[25];
  u64 sz = p[16] + (u64) p[0] * 4, cz = p[25] + (u64) p[1] * r->cqsz; if (cz > sz) sz = cz;
  r->m = (unsigned char *) sc(9, 0, sz, 3, 1 /* MAP_SHARED */, r->fd, 0);
  r->sqes = (unsigned char *) sc(9, 0, (u64) p[0] * 64, 3, 1, r->fd, 0x10000000);
  r->sqt = (u32 *) (r->m + p[11]); r->sqmask = *(u32 *) (r->m + p[12]); r->arr = (u32 *) (r->m + p[16]);
  r->cqh = (u32 *) (r->m + p[20]); r->cqt = (u32 *) (r->m + p[21]); r->cqmask = *(u32 *) (r->m + p[22]);
  return 0;
}
/* one NOP through the ring: returns cqe.res (-1000: enter failed); x1, x2 get the extra words of a 32-byte CQE */
static i64 nop(struct rg *r, u32 nf, s32 fd, u16 bi, u32 len, u64 off, u64 addr, u64 *x1, u64 *x2) {
  u32 t = *r->sqt; unsigned char *s = r->sqes + (u64) (t & r->sqmask) * 64;
  for (int i = 0; i < 64; i++) s[i] = 0;
  *(s32 *) (s + 4) = fd; *(u64 *) (s + 8) = off; *(u64 *) (s + 16) = addr; *(u32 *) (s + 24) = len; *(u32 *) (s + 28) = nf; *(u64 *) (s + 32) = 0xC0DE; *(u16 *) (s + 40) = bi;
  r->arr[t & r->sqmask] = t & r->sqmask; __atomic_store_n(r->sqt, t + 1, __ATOMIC_RELEASE);
  if (sc(426, r->fd, 1, 1, 1 /* IORING_ENTER_GETEVENTS */, 0, 0) < 0) return -1000;
  u32 h = *r->cqh; unsigned char *c = r->m + r->cqes + (u64) (h & r->cqmask) * r->cqsz;
  i64 res = *(s32 *) (c + 8); *x1 = r->cqsz == 32 ? *(u64 *) (c + 16) : 0; *x2 = r->cqsz == 32 ? *(u64 *) (c + 24) : 0;
  if (*(u64 *) c != 0xC0DE) res = -2000;
  __atomic_store_n(r->cqh, h + 1, __ATOMIC_RELEASE);
  return res;
}
#define NOP_INJECT 1u
#define NOP_FILE 2u
#define NOP_FIXED_FILE 4u
#define NOP_FIXED_BUFFER 8u
#define NOP_TW 16u
#define NOP_CQE32 32u
__attribute__((noreturn, force_align_arg_pointer)) void _start(void){
  struct rg a, b; u64 x1, x2;
  kv("setup cqe32 ring", mk(&a, 1u << 11)); kv("setup plain ring", mk(&b, 0));
  kv("plain nop", nop(&b, 0, -1, 0, 0, 0, 0, &x1, &x2));
  kv("inject 7", nop(&b, NOP_INJECT, -1, 0, 7, 0, 0, &x1, &x2));
  kv("len ignored without inject", nop(&b, 0, -1, 0, 7, 0, 0, &x1, &x2));
  kv("unknown bit 6", nop(&b, 1u << 6, -1, 0, 0, 0, 0, &x1, &x2));
  kv("unknown bit 31", nop(&b, 1u << 31, -1, 0, 0, 0, 0, &x1, &x2));
  kv("file stdout", nop(&b, NOP_FILE, 1, 0, 0, 0, 0, &x1, &x2));
  kv("file bad fd", nop(&b, NOP_FILE, 999, 0, 0, 0, 0, &x1, &x2));
  kv("fd ignored without FILE", nop(&b, 0, 999, 0, 0, 0, 0, &x1, &x2));
  kv("fixed file, none registered", nop(&b, NOP_FILE | NOP_FIXED_FILE, 0, 0, 0, 0, 0, &x1, &x2));
  kv("fixed flag alone", nop(&b, NOP_FIXED_FILE, 0, 0, 0, 0, 0, &x1, &x2));
  kv("fixed buffer, none registered", nop(&b, NOP_FIXED_BUFFER, -1, 0, 0, 0, 0, &x1, &x2));
  kv("tw", nop(&b, NOP_TW, -1, 0, 0, 0, 0, &x1, &x2));
  kv("tw + inject 3", nop(&b, NOP_TW | NOP_INJECT, -1, 0, 3, 0, 0, &x1, &x2));
  kv("cqe32 on a 16-byte ring", nop(&b, NOP_CQE32, -1, 0, 0, 1, 2, &x1, &x2));
  kv("cqe32 res", nop(&a, NOP_CQE32 | NOP_INJECT, -1, 0, 5, 0xAA55, 0xBB66, &x1, &x2)); kv("cqe32 x1", x1); kv("cqe32 x2", x2);
  kv("cqe32 plain nop x1", (nop(&a, 0, -1, 0, 0, 9, 9, &x1, &x2), x1)); kv("cqe32 plain nop x2", x2);
  kv("cqe32 bad file", nop(&a, NOP_CQE32 | NOP_FILE, 999, 0, 0, 11, 22, &x1, &x2)); kv("bad file x1", x1); kv("bad file x2", x2);
  sc(231, 0, 0, 0, 0, 0, 0);
  for (;;) ;
}
