/* Freestanding guest used by tests/integration/uring_flags.sh (x86_64 under `pemu`; raw syscalls, no libc).  SPDX-License-Identifier: Apache-2.0
 * Flags of Linux 7.3.6 that were missing: IORING_TIMEOUT_IMMEDIATE_ARG (io_uring/timeout.c) and the IORING_ACCEPT_* flags and checks of io_accept_prep
 * (io_uring/net.c).  Prints "name=RESULT", compared with tests/data/uring_flags.expected (written from the kernel source, not from pemu). */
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
/* one SQE through the ring, fields as the kernel's struct io_uring_sqe: returns cqe.res (-1000: enter failed, -2000: wrong user_data) */
static u64 g_a3, g_am;                                            /* sqe->attr_ptr / attr_type_mask for the next op() */
static i64 op(struct rg *r, u32 opc, s32 fd, u64 off, u64 addr, u32 len, u32 xf, u16 prio, u32 fidx) {
  u32 t = *r->sqt; unsigned char *s = r->sqes + (u64) (t & r->sqmask) * 64;
  for (int i = 0; i < 64; i++) s[i] = 0;
  s[0] = (unsigned char) opc; *(u16 *) (s + 2) = prio; *(s32 *) (s + 4) = fd; *(u64 *) (s + 8) = off; *(u64 *) (s + 16) = addr; *(u32 *) (s + 24) = len; *(u32 *) (s + 28) = xf;
  *(u64 *) (s + 32) = 0xC0DE; *(u32 *) (s + 44) = fidx; *(u64 *) (s + 48) = g_a3; *(u64 *) (s + 56) = g_am; g_a3 = g_am = 0;
  r->arr[t & r->sqmask] = t & r->sqmask; __atomic_store_n(r->sqt, t + 1, __ATOMIC_RELEASE);
  if (sc(426, r->fd, 1, 1, 1 /* IORING_ENTER_GETEVENTS */, 0, 0) < 0) return -1000;
  u32 h = *r->cqh; unsigned char *c = r->m + r->cqes + (u64) (h & r->cqmask) * r->cqsz;
  i64 res = *(s32 *) (c + 8); if (*(u64 *) c != 0xC0DE) res = -2000;
  __atomic_store_n(r->cqh, h + 1, __ATOMIC_RELEASE);
  return res;
}
#define OP_ACCEPT 13
#define OP_TIMEOUT 11
#define OP_LINK_TIMEOUT 15
__attribute__((noreturn, force_align_arg_pointer)) void _start(void){
  struct rg b; kv("setup", mk(&b, 0));
  u64 ts[2] = { 0, 1000000 };                                 /* 1 ms */
  kv("timeout timespec", op(&b, OP_TIMEOUT, -1, 0, (u64) ts, 1, 0, 0, 0));
  kv("timeout immediate 1ms", op(&b, OP_TIMEOUT, -1, 0, 1000000, 1, 1u << 7, 0, 0));
  kv("timeout immediate negative", op(&b, OP_TIMEOUT, -1, 0, (u64) -1, 1, 1u << 7, 0, 0));
  kv("timeout flag bit 8", op(&b, OP_TIMEOUT, -1, 0, 1000000, 1, 1u << 8, 0, 0));
  kv("timeout immediate etime_success", op(&b, OP_TIMEOUT, -1, 0, 1000000, 1, (1u << 7) | (1u << 5), 0, 0));
  kv("link_timeout immediate negative", op(&b, OP_LINK_TIMEOUT, -1, 0, (u64) -1, 1, 1u << 7, 0, 0));
  i64 ls = sc(41, 2, 1, 0, 0, 0, 0);                          /* socket(AF_INET, SOCK_STREAM) */
  unsigned char sa[16] = { 2, 0, 0, 0, 127, 0, 0, 1, 0 };
  kv("bind", sc(49, ls, (i64) sa, 16, 0, 0, 0)); kv("listen", sc(50, ls, 1, 0, 0, 0, 0));
  kv("accept dontwait, nobody connecting", op(&b, OP_ACCEPT, (s32) ls, 0, 0, 0, 0, 2, 0));
  kv("accept unknown ioprio bit", op(&b, OP_ACCEPT, (s32) ls, 0, 0, 0, 0, 8, 0));
  kv("accept len set", op(&b, OP_ACCEPT, (s32) ls, 0, 0, 1, 0, 0, 0));
  kv("accept bad sock flag", op(&b, OP_ACCEPT, (s32) ls, 0, 0, 0, 1, 0, 0));
  kv("accept slot + SOCK_CLOEXEC", op(&b, OP_ACCEPT, (s32) ls, 0, 0, 0, 02000000, 0, 1));
  kv("accept multishot + fixed slot", op(&b, OP_ACCEPT, (s32) ls, 0, 0, 0, 0, 1, 1));
  kv("accept bad fd", op(&b, OP_ACCEPT, 999, 0, 0, 0, 0, 4, 0));
  i64 nf = sc(2, (i64) "/dev/null", 0, 0, 0, 0, 0);               /* a readable file with no integrity metadata */
  struct { u16 flags, tag; u32 len; u64 addr, seed, rsvd; } pa = { 0, 0, 0, 0, 0, 0 };   /* struct io_uring_attr_pi */
  g_am = 2; g_a3 = (u64) &pa;  kv("read attr, unknown type", op(&b, 22 /* READ */, (s32) nf, 0, 0, 1, 0, 0, 0));
  g_am = 1; g_a3 = 0;          kv("read attr, null pointer", op(&b, 22, (s32) nf, 0, 0, 1, 0, 0, 0));
  pa.rsvd = 1; g_am = 1; g_a3 = (u64) &pa; kv("read attr, rsvd set", op(&b, 22, (s32) nf, 0, 0, 1, 0, 0, 0));
  pa.rsvd = 0; g_am = 1; g_a3 = (u64) &pa; kv("read attr, PI on a plain file", op(&b, 22, (s32) nf, 0, 0, 1, 0, 0, 0));
  g_am = 1; g_a3 = (u64) &pa;  kv("write attr, PI on a plain file", op(&b, 23 /* WRITE */, (s32) nf, 0, 0, 1, 0, 0, 0));
  sc(231, 0, 0, 0, 0, 0, 0);
  for (;;) ;
}
