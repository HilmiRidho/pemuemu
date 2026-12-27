#!/usr/bin/env python3
# Generates the guest for the VEX forms of the legacy-SSE NEON sequences: 128 and 256 bits, register, memory and aliased operands. SPDX-License-Identifier: Apache-2.0
three="pmaddwd pmaddubsw psadbw pmulhw pmulhuw pmulhrsw pmuldq phaddw phaddd phsubw phsubd phaddsw phsubsw psignb psignw psignd haddps haddpd hsubps hsubpd addsubps addsubpd".split()
shifts="psllw pslld psllq psraw psrad psrlw psrld psrlq".split()
cases=[]
for R in ("xmm","ymm"):
    r1,r2,r3=f"%%{R}1",f"%%{R}2",f"%%{R}3"
    for o in three:
        for s,(src2,src1,dst) in dict(r=(r2,r1,r3),m=("%[b]",r1,r3),d1=(r2,r1,r1),d2=(r2,r1,r2)).items(): cases.append((f"v{o}_{R}_{s}",f"v{o} {src2},{src1},{dst}",dst))
    for o in shifts:
        for s,(src2,dst) in dict(r=("%%xmm2",r3),m=("%[b]",r3),d2=("%%xmm2",f"%%{R}2")).items():
            if s=="m": cases.append((f"v{o}_{R}_{s}",f"v{o} %[c],{r1},{dst}",dst))
            else: cases.append((f"v{o}_{R}_{s}",f"v{o} {src2},{r1},{dst}",dst))
    for o in ("movsldup","movshdup"):
        for s,src in (("r",r2),("m","%[b]")): cases.append((f"v{o}_{R}_{s}",f"v{o} {src},{r3}",r3))
    for o in ("pshuflw","pshufhw"):
        for i in (0x1b,0x93,0xff):
            for s,src in (("r",r2),("m","%[b]")): cases.append((f"v{o}{i}_{R}_{s}",f"v{o} ${i},{src},{r3}",r3))
    for i in (0,1,0x5a,0xff):
        for s,src in (("r",r2),("m","%[b]")): cases.append((f"vpblendw{i}_{R}_{s}",f"vpblendw ${i},{src},{r1},{r3}",r3))
for i in range(8):
    for s,src in (("r","%%xmm2"),("m","%[b]")): cases.append((f"vmpsadbw{i}_{s}",f"vmpsadbw ${i},{src},%%xmm1,%%xmm3","%%xmm3"))
print("#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\ntypedef struct{uint64_t q[4];}V __attribute__((aligned(32)));\ntypedef struct{uint64_t q[2];}X __attribute__((aligned(16)));")
for n,a,dst in cases:
    out=dst.replace("xmm","ymm")
    print(f'static void f_{n}(const V*a,const V*b,const X*c,V*r){{asm volatile("vmovdqa %[a],%%ymm1\\n vmovdqa %[b],%%ymm2\\n vpcmpeqb %%ymm3,%%ymm3,%%ymm3\\n {a}\\n vmovdqu {out},%[r]\\n vzeroupper":[r]"=m"(*r):[a]"m"(*a),[b]"m"(*b),[c]"m"(*c):"xmm1","xmm2","xmm3");}}')
print("static struct{const char*n;void(*f)(const V*,const V*,const X*,V*);}T[]={"+",".join(f'{{"{n}",f_{n}}}' for n,_,_ in cases)+"};")
print(r'''static uint64_t s; static uint64_t rnd(void){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
static uint64_t pick(void){static const uint64_t sp[]={0,~0ull,0x8000800080008000ull,0x7fff7fff7fff7fffull,0x8000000080000000ull,0x7f7f7f7f80808080ull,0x3f800000bf800000ull,0x3ff0000000000000ull,1,15,16,31,32,63,64,255}; return rnd()%2?sp[rnd()%(sizeof sp/8)]:rnd();}
int main(){for(unsigned t=0;t<sizeof T/sizeof T[0];t++){uint64_t h=1469598103934665603ull; s=12345+t; int fl=!strncmp(T[t].n,"vh",2)||!strncmp(T[t].n,"vadds",5); for(int i=0;i<150;i++){V a,b,r; X c={{pick()%80,pick()}}; for(int k=0;k<4;k++){a.q[k]=fl?((uint64_t)(0x3f800000u+(rnd()&0x3fffff))<<32|(0x3f000000u+(rnd()&0xffffff))):pick(); b.q[k]=fl?(0x3ff0000000000000ull|(rnd()&0xfffffffffffffull)):pick();} T[t].f(&a,&b,&c,&r); for(int k=0;k<4;k++)h=(h^r.q[k])*1099511628211ull;} printf("%s %016llx\n",T[t].n,(unsigned long long)h);}}''')
