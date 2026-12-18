/* Freestanding guest used by tests/integration/uring_region.sh (x86_64 under `pemu`; raw syscalls, no libc).  SPDX-License-Identifier: Apache-2.0
 * IORING_REGISTER_MEM_REGION of Linux 7.3.6 (io_uring/register.c: io_register_mem_region; memmap.c: io_create_region) used as registered wait arguments
 * (IORING_ENTER_EXT_ARG_REG, io_uring.c: io_get_ext_arg_reg).  Prints "name=RESULT", compared with tests/data/uring_region.expected (written from the kernel
 * source, not from pemu). */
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
static i64 reg(struct rg *r, u64 flags, u64 uaddr, u64 size, u32 rfl, u64 *rd) {   /* register a region: rd[] is the io_uring_region_desc */
  u64 rr[4] = { (u64) rd, flags, 0, 0 };
  for (int i = 0; i < 8; i++) rd[i] = 0;
  rd[0] = uaddr; rd[1] = size; rd[2] = rfl;
  return sc(427, r->fd, 34, (i64) rr, 1, 0, 0);
}
static i64 wait(struct rg *r, u64 off, u32 argsz) { return sc(426, r->fd, 0, 1, 1 | 8 | 64 /* GETEVENTS | EXT_ARG | EXT_ARG_REG */, off, argsz); }
__attribute__((noreturn, force_align_arg_pointer)) void _start(void){
  struct rg a, b; u64 rd[8] __attribute__((aligned(8)));
  mk(&a, 4, 0);
  kv("wait-arg region on an enabled ring", reg(&a, 1, 0, 4096, 0, rd));
  kv("setup disabled", mk(&a, 4, 1u << 6));
  kv("size 100", reg(&a, 1, 0, 100, 0, rd));
  kv("size 0", reg(&a, 1, 0, 0, 0, rd));
  kv("user flag without address", reg(&a, 1, 0, 4096, 1, rd));
  kv("address without user flag", reg(&a, 1, 0x10000, 4096, 0, rd));
  kv("unknown flag", reg(&a, 2, 0, 4096, 0, rd));
  kv("register", reg(&a, 1, 0, 4096, 0, rd)); kv("mmap_offset", (i64) rd[3]);
  kv("register again", reg(&a, 1, 0, 4096, 0, rd));
  u64 *w = (u64 *) sc(9, 0, 4096, 3, 1, a.fd, 0x20000000);
  for (int i = 0; i < 8; i++) w[i] = 0;
  w[0] = 0; w[1] = 1000000; ((u32 *) w)[5] = 1;                    /* ts = {0, 1 ms}, flags = IORING_REG_WAIT_TS */
  kv("enable", sc(427, a.fd, 12, 0, 0, 0, 0));
  kv("wait 1ms", wait(&a, 0, 64));
  kv("wait, offset 4", wait(&a, 4, 64));
  kv("wait, past the end", wait(&a, 4040, 64));
  kv("wait, argsz 24", wait(&a, 0, 24));
  ((u32 *) w)[5] = 2;                                              /* an unknown flag */
  kv("wait, bad flags", wait(&a, 0, 64));
  kv("setup disabled 2", mk(&b, 4, 1u << 6));
  u64 um = (u64) sc(9, 0, 8192, 3, 0x22 /* MAP_PRIVATE | MAP_ANONYMOUS */, -1, 0);
  kv("user region", reg(&b, 1, um, 8192, 1, rd));
  u64 *uw = (u64 *) (um + 4096);
  uw[0] = 0; uw[1] = 1000000; ((u32 *) uw)[5] = 1;
  kv("enable", sc(427, b.fd, 12, 0, 0, 0, 0));
  kv("wait in user memory", wait(&b, 4096, 64));
  sc(231, 0, 0, 0, 0, 0, 0);
  for (;;) ;
}
