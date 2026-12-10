/* Freestanding guest used by tests/integration/uring_query.sh (x86_64 under `pemu`; raw syscalls, no libc).  SPDX-License-Identifier: Apache-2.0
 * io_uring registration without a ring of one's own (fd == -1, Linux 7.1+): IORING_REGISTER_QUERY (a chain of query headers, answered in place)
 * and IORING_REGISTER_SEND_MSG_RING, plus the opcodes 31..36 on a ring and the IORING_REGISTER_LAST limit (38).  Prints "name=RESULT", compared with
 * tests/data/uring_query.expected (the answers of Linux 7.3.6's io_uring/query.c and register.c). */
typedef long i64; typedef unsigned long u64; typedef unsigned u32; typedef int s32; typedef unsigned short u16;
static i64 sc(i64 n,i64 a,i64 b,i64 c,i64 d,i64 e,i64 f){register i64 r10 __asm__("r10")=d,r8 __asm__("r8")=e,r9 __asm__("r9")=f;i64 r;__asm__ volatile("syscall":"=a"(r):"a"(n),"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");return r;}
static void out(const char*s){u64 n=0;while(s[n])n++;sc(1,1,(i64)s,n,0,0,0);}
static void num(i64 v){char b[24];int i=23;b[i]=0;int neg=v<0;u64 u=neg?-v:v;do{b[--i]='0'+u%10;u/=10;}while(u);if(neg)b[--i]='-';out(b+i);}
static void kv(const char*k,i64 v){out(k);out("=");num(v);out("\n");}
struct hdr{u64 next,data;u32 op,size;s32 result;u32 resv[3];};
struct opc{u32 nreq,nreg;u64 feat,setup,enter,sqe;u32 nq,pad;};
struct scq{u64 hs,ha;};
#define REG 427
__attribute__((noreturn, force_align_arg_pointer)) void _start(void){
  struct opc o; struct scq q; u64 junk[8]; struct hdr h3,h2,h1;
  for(int i=0;i<(int)sizeof o;i++)((char*)&o)[i]=0x55;
  h3=(struct hdr){0,(u64)junk,99,8,0,{0}};                       /* bad op -> EOPNOTSUPP */
  h2=(struct hdr){(u64)&h3,(u64)&q,2,sizeof q,0,{0}};            /* SCQ */
  h1=(struct hdr){(u64)&h2,(u64)&o,0,sizeof o+16,0,{0}};          /* OPCODES, bigger buffer: tail zeroed */
  char big[sizeof o+16]; for(int i=0;i<(int)sizeof big;i++)big[i]=0x77; h1.data=(u64)big;
  kv("query blind",sc(REG,-1,35,(i64)&h1,0,0,0));
  struct opc*op=(struct opc*)big;
  kv("h1.result",h1.result); kv("h1.size",h1.size); kv("nreq",op->nreq); kv("nreg",op->nreg);
  kv("feat",op->feat); kv("setup",op->setup); kv("enter",op->enter); kv("sqe",op->sqe); kv("nq",op->nq);
  kv("tail zero",big[sizeof o]==0&&big[sizeof o+15]==0);
  kv("h2.result",h2.result); kv("scq.hdr",q.hs); kv("scq.al",q.ha);
  kv("h3.result",h3.result); kv("h3.size",h3.size);
  kv("query nr!=0",sc(REG,-1,35,(i64)&h1,1,0,0));
  struct hdr z=(struct hdr){0,(u64)&o,0,0,0,{0}}; kv("size0 entry",sc(REG,-1,35,(i64)&z,0,0,0)); kv("size0.result",z.result);
  z=(struct hdr){0,(u64)&o,0,8192,0,{0}}; kv("size>page",sc(REG,-1,35,(i64)&z,0,0,0));
  z=(struct hdr){0,(u64)&o,0,16,0,{1,0,0}}; sc(REG,-1,35,(i64)&z,0,0,0); kv("resv.result",z.result);
  z=(struct hdr){0,(u64)&o,1,16,0,{0}}; kv("zcrx q",sc(REG,-1,35,(i64)&z,0,0,0)); kv("zcrx.result",z.result);
  kv("op38",sc(REG,-1,38,0,0,0,0)); kv("op39 badfd",sc(REG,5,39,0,0,0,0));
  kv("blind restrictions",sc(REG,-1,11,0,0,0,0));
  kv("blind bad fd op35 null",sc(REG,-1,35,0,0,0,0));
  /* two rings: msg ring */
  u32 p1[30]={0},p2[30]={0}; i64 r1=sc(425,8,(i64)p1,0,0,0,0), r2=sc(425,8,(i64)p2,0,0,0,0);
  kv("setup1>=0",r1>=0); kv("setup2>=0",r2>=0);
  unsigned char sqe[64]; for(int i=0;i<64;i++)sqe[i]=0; sqe[0]=40;
  *(s32*)(sqe+4)=(s32)r2; *(u64*)(sqe+8)=0x1234; *(u32*)(sqe+24)=77;
  kv("send_msg_ring",sc(REG,-1,31,(i64)sqe,1,0,0));
  /* completion visible in ring 2: enter with min_complete=1 */
  kv("enter getevents",sc(426,r2,0,1,1,0,0));
  *(s32*)(sqe+4)=1; kv("msg to non-ring fd(stdout)",sc(REG,-1,31,(i64)sqe,1,0,0));
  *(s32*)(sqe+4)=999; kv("msg to bad fd",sc(REG,-1,31,(i64)sqe,1,0,0));
  *(s32*)(sqe+4)=(s32)r2; sqe[1]=1; kv("msg sqe flags",sc(REG,-1,31,(i64)sqe,1,0,0)); sqe[1]=0;
  sqe[0]=0; kv("msg wrong opcode",sc(REG,-1,31,(i64)sqe,1,0,0)); sqe[0]=40;
  *(u64*)(sqe+16)=1; kv("msg SEND_FD",sc(REG,-1,31,(i64)sqe,1,0,0)); *(u64*)(sqe+16)=0;
  *(u32*)(sqe+28)=1; kv("msg CQE_SKIP on data",sc(REG,-1,31,(i64)sqe,1,0,0)); *(u32*)(sqe+28)=0;
  *(u32*)(sqe+44)=5; kv("msg file_index w/o PASS",sc(REG,-1,31,(i64)sqe,1,0,0)); *(u32*)(sqe+28)=2; kv("msg PASS",sc(REG,-1,31,(i64)sqe,1,0,0));
  kv("msg nr=2",sc(REG,-1,31,(i64)sqe,2,0,0));
  kv("ring-bound query",sc(REG,r1,35,(i64)&h1,0,0,0)); kv("ring-bound send_msg_ring",sc(REG,r1,31,(i64)sqe,1,0,0));
  kv("ring-bound zcrx_ifq",sc(REG,r1,32,0,0,0,0)); kv("ring-bound zcrx_ctrl",sc(REG,r1,36,0,0,0,0));
  sc(231,0,0,0,0,0,0); for (;;) { }
}
