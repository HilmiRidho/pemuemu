/* Freestanding guest used by tests/integration/uring_bundle.sh (x86_64 under `pemu`; raw syscalls, no libc).  SPDX-License-Identifier: Apache-2.0
 * IORING_RECVSEND_BUNDLE of Linux 7.3.6 (io_uring/net.c: io_send / io_recv with io_send_select_buffer, io_recv_buf_select, io_bundle_nbufs, io_send_finish,
 * io_recv_finish; kbuf.c: io_ring_buffers_peek) over a TCP connection on the loopback, and SEND with IOSQE_BUFFER_SELECT.  Prints "name=RESULT", compared with
 * tests/data/uring_bundle.expected (written from the kernel source, not from pemu). */
typedef long i64; typedef unsigned long u64; typedef unsigned u32; typedef int s32; typedef unsigned short u16; typedef unsigned char u8;
static i64 sc(i64 n,i64 a,i64 b,i64 c,i64 d,i64 e,i64 f){register i64 r10 __asm__("r10")=d,r8 __asm__("r8")=e,r9 __asm__("r9")=f;i64 r;__asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");return r;}
static void out(const char*s){u64 n=0;while(s[n])n++;sc(1,1,(i64)s,n,0,0,0);}
static void num(i64 v){char b[24];int i=23;b[i]=0;int neg=v<0;u64 u=neg?-v:v;do{b[--i]='0'+u%10;u/=10;}while(u);if(neg)b[--i]='-';out(b+i);}
static void kv(const char*k,i64 v){out(k);out("=");num(v);out("\n");}
struct rg { i64 fd; unsigned char *m, *sqes; u32 *sqt, *arr, *cqh, *cqt; u32 cqsz, cqmask, sqmask, cqes, feat; };
static int mk(struct rg *r, u32 n, u32 flags) {
  u32 p[30]; for (int i = 0; i < 30; i++) p[i] = 0; p[2] = flags; p[1] = (flags & 8) ? 4 : 0;
  r->fd = sc(425, n, (i64) p, 0, 0, 0, 0); if (r->fd < 0) return (int) r->fd;
  r->cqsz = (flags & (1u << 11)) ? 32 : 16; r->cqes = p[25]; r->feat = p[5];
  u64 sz = p[16] + (u64) p[0] * 4, cz = p[25] + (u64) p[1] * r->cqsz; if (cz > sz) sz = cz;
  r->m = (unsigned char *) sc(9, 0, sz, 3, 1 /* MAP_SHARED */, r->fd, 0);
  r->sqes = (unsigned char *) sc(9, 0, (u64) p[0] * 64, 3, 1, r->fd, 0x10000000);
  r->sqt = (u32 *) (r->m + p[11]); r->sqmask = *(u32 *) (r->m + p[12]); r->arr = (u32 *) (r->m + p[16]);
  r->cqh = (u32 *) (r->m + p[20]); r->cqt = (u32 *) (r->m + p[21]); r->cqmask = *(u32 *) (r->m + p[22]);
  return 0;
}
static void sqe(struct rg *r, u32 opc, s32 fd, u64 addr, u32 len, u32 xf, u8 sfl, u16 prio, u16 bgid, u64 ud) {
  u32 t = *r->sqt; unsigned char *s = r->sqes + (u64) (t & r->sqmask) * 64;
  for (int i = 0; i < 64; i++) s[i] = 0;
  s[0] = (unsigned char) opc; s[1] = sfl; *(u16 *) (s + 2) = prio; *(s32 *) (s + 4) = fd; *(u64 *) (s + 16) = addr; *(u32 *) (s + 24) = len; *(u32 *) (s + 28) = xf;
  *(u64 *) (s + 32) = ud; *(u16 *) (s + 40) = bgid;
  r->arr[t & r->sqmask] = t & r->sqmask; __atomic_store_n(r->sqt, t + 1, __ATOMIC_RELEASE);
}
static i64 go(struct rg *r) { return sc(426, r->fd, 1, 0, 0, 0, 0); }      /* submit the one SQE: the CQE is there when its op was not blocked */
static int cq(struct rg *r, const char *n) {                              /* one CQE: "name res flags" */
  u32 h = *r->cqh; if (h == __atomic_load_n(r->cqt, __ATOMIC_ACQUIRE)) { out(n); out(": none\n"); return 0; }
  unsigned char *c = r->m + r->cqes + (u64) (h & r->cqmask) * 16;
  out(n); out(": res="); num(*(s32 *) (c + 8)); out(" flags="); num(*(u32 *) (c + 12)); out("\n");
  __atomic_store_n(r->cqh, h + 1, __ATOMIC_RELEASE); return 1;
}
static void ent(unsigned char *ring, u32 i, u64 addr, u32 len, u16 bid) { unsigned char *e = ring + 16 * i; *(u64 *) e = addr; *(u32 *) (e + 8) = len; *(u16 *) (e + 12) = bid; }
static void tailw(unsigned char *ring, u16 t) { __atomic_store_n((u16 *) (ring + 14), t, __ATOMIC_RELEASE); }
static i64 pbuf(struct rg *r, unsigned char *ring, u32 entries, u16 bgid) {   /* IORING_REGISTER_PBUF_RING */
  u64 reg[5] = { (u64) ring, entries | ((u64) bgid << 32), 0, 0, 0 };
  return sc(427, r->fd, 22, (i64) reg, 1, 0, 0);
}
static void dump(const char *n, const unsigned char *b, int len) { out(n); out("=\""); for (int i = 0; i < len; i++) { char c[2] = { b[i] ? (char) b[i] : '.', 0 }; out(c); } out("\"\n"); }
static i64 rd(i64 fd, unsigned char *b, u32 n) { return sc(0, fd, (i64) b, n, 0, 0, 0); }
#define OP_SEND 26
#define OP_RECV 27
#define OP_SENDMSG 9
#define SEL 32          /* IOSQE_BUFFER_SELECT */
#define BUNDLE 16       /* IORING_RECVSEND_BUNDLE */
__attribute__((noreturn, force_align_arg_pointer)) void _start(void){
  struct rg a; kv("setup", mk(&a, 8, 0)); kv("feature bundle", (a.feat >> 14) & 1);
  /* a TCP connection on the loopback: cl (client), sv (server side) */
  i64 ls = sc(41, 2, 1, 0, 0, 0, 0); unsigned char sa[16] = { 2, 0, 0, 0, 127, 0, 0, 1, 0 }; u32 sl = 16;
  sc(49, ls, (i64) sa, 16, 0, 0, 0); sc(50, ls, 4, 0, 0, 0, 0); sc(51, ls, (i64) sa, (i64) &sl, 0, 0, 0);
  i64 cl = sc(41, 2, 1, 0, 0, 0, 0); kv("connect", sc(42, cl, (i64) sa, 16, 0, 0, 0)); i64 sv = sc(43, ls, 0, 0, 0, 0, 0);
  unsigned char *mem = (unsigned char *) sc(9, 0, 4 * 4096, 3, 0x22, -1, 0);
  unsigned char *ra = mem, *rb = mem + 4096, *rc = mem + 8192, *da = mem + 12288;   /* three buffer rings and the data */
  /* ---- recv: group 1, four 4-byte buffers (bid 0 .. 3) */
  for (u32 i = 0; i < 4; i++) ent(ra, i, (u64) (da + 16 * i), 4, (u16) i);
  tailw(ra, 4); kv("ring 1", pbuf(&a, ra, 4, 1));
  sc(1, cl, (i64) "ABCDEFGHIJ", 10, 0, 0, 0);
  sqe(&a, OP_RECV, (s32) sv, 0, 10, 0, SEL, BUNDLE, 1, 1); kv("recv bundle len 10", go(&a)); cq(&a, "recv 10");
  dump("buf0", da, 4); dump("buf1", da + 16, 4); dump("buf2", da + 32, 4);
  /* give the three buffers back behind the fourth (slots 4, 5, 6 of the ring) and receive with len 0: one buffer, then what is there */
  for (u32 i = 0; i < 3; i++) { for (int k = 0; k < 4; k++) da[16 * i + k] = 0; ent(ra, 4 + i, (u64) (da + 16 * i), 4, (u16) i); }
  tailw(ra, 7);
  sc(1, cl, (i64) "KLMNOP", 6, 0, 0, 0);
  sqe(&a, OP_RECV, (s32) sv, 0, 0, 0, SEL, BUNDLE, 1, 2); kv("recv bundle len 0", go(&a)); cq(&a, "recv 0");
  dump("buf3", da + 48, 4); dump("buf0", da, 4);
  sqe(&a, OP_RECV, (s32) sv, 0, 0, 0, SEL, BUNDLE, 9, 3); kv("recv, no group", go(&a)); cq(&a, "recv nogroup");
  /* ---- send: group 2 with "hello " "bundle " "send" (bid 10, 11, 12) */
  const char *w[3] = { "hello ", "bundle ", "send" }; u32 wl[3] = { 6, 7, 4 };
  for (u32 i = 0; i < 3; i++) { for (u32 k = 0; k < wl[i]; k++) da[1024 + 16 * i + k] = (unsigned char) w[i][k]; ent(rb, i, (u64) (da + 1024 + 16 * i), wl[i], (u16) (10 + i)); }
  tailw(rb, 3); kv("ring 2", pbuf(&a, rb, 4, 2));
  sqe(&a, OP_SEND, (s32) cl, 0, 6, 0, SEL, BUNDLE, 2, 4); kv("send bundle len 6", go(&a));
  cq(&a, "send 1"); cq(&a, "send 2"); cq(&a, "send 3"); cq(&a, "send 4");
  unsigned char got[32]; for (int i = 0; i < 32; i++) got[i] = 0; i64 n = rd(sv, got, 32); kv("peer read", n); dump("peer", got, (int) n);
  /* a bundle without a limit takes everything that is there in one send */
  for (u32 i = 0; i < 3; i++) ent(rb, (3 + i) & 3, (u64) (da + 1024 + 16 * i), wl[i], (u16) (10 + i));   /* slots 3, 0, 1 */
  tailw(rb, 6);
  sqe(&a, OP_SEND, (s32) cl, 0, 0, 0, SEL, BUNDLE, 2, 5); kv("send bundle", go(&a)); cq(&a, "send all"); cq(&a, "send more");
  for (int i = 0; i < 32; i++) got[i] = 0; n = rd(sv, got, 32); kv("peer read", n); dump("peer", got, (int) n);
  /* ---- send with IOSQE_BUFFER_SELECT and no bundle: one buffer */
  for (int k = 0; k < 3; k++) da[2048 + k] = (unsigned char) "xyz"[k];
  ent(rc, 0, (u64) (da + 2048), 3, 20); tailw(rc, 1); kv("ring 3", pbuf(&a, rc, 2, 3));
  sqe(&a, OP_SEND, (s32) cl, 0, 0, 0, SEL, 0, 3, 6); kv("send select", go(&a)); cq(&a, "send one");
  for (int i = 0; i < 32; i++) got[i] = 0; n = rd(sv, got, 32); kv("peer read", n); dump("peer", got, (int) n);
  sqe(&a, OP_SENDMSG, (s32) cl, 0, 0, 0, 0, BUNDLE, 0, 7); kv("sendmsg bundle", go(&a)); cq(&a, "sendmsg");
  sc(231, 0, 0, 0, 0, 0, 0);
  for (;;) ;
}
