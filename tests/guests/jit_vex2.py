#!/usr/bin/env python3
# Generates the guest for the VEX-only translations (shuffles, variable shifts, permutes, extensions, conversions, vptest, FMA add/sub, inserts / extracts) and maskmovq / maskmovdqu. SPDX-License-Identifier: Apache-2.0
cases=[]
def add(n,a): cases.append((n,a))
# inputs: ymm1 = a, ymm2 = b, ymm4 = c; result: ymm3 (preset to all ones) and rax / the memory buffer t (preset to c)
for R in ("xmm","ymm"):
    x=lambda i:f"%%{R}{i}"
    srcs=(("r",x(2)),("m","%[b]"))
    for s,src in srcs:
        for i in (0,0x1b,0x4e,0xb1,0xff,0x5a):
            add(f"vshufps{i}_{R}_{s}",f"vshufps ${i},{src},{x(1)},{x(3)}")
        for i in (0,5,10,15): add(f"vshufpd{i}_{R}_{s}",f"vshufpd ${i},{src},{x(1)},{x(3)}")
        for o in "vpsllvd vpsllvq vpsravd vpsrlvd vpsrlvq vpermilps vpermilpd".split(): add(f"{o}_{R}_{s}",f"{o} {src},{x(1)},{x(3)}")
        for o in "vfmaddsub132ps vfmaddsub213ps vfmaddsub231ps vfmsubadd132ps vfmsubadd213ps vfmsubadd231ps vfmaddsub132pd vfmaddsub213pd vfmaddsub231pd vfmsubadd132pd vfmsubadd213pd vfmsubadd231pd".split():
            add(f"{o}_{R}_{s}",f"vmovaps {x(4)},{x(3)}\\n {o} {src},{x(1)},{x(3)}")
        for i in (0x31,0xff,0x5f,0xa3): add(f"vdpps{i}_{R}_{s}",f"vdpps ${i},{src},{x(1)},{x(3)}")
        for o in "vptest vtestps vtestpd".split():
            for cc in ("z","c","a"): add(f"{o}_{cc}_{R}_{s}",f"{o} {src},{x(1)}\\n set{cc} %%al\\n movzbl %%al,%%eax")
            add(f"{o}_zero_{R}_{s}",f"vpandn {x(2)},{x(1)},{x(3)}\\n {o} {src},{x(1)}\\n setz %%al\\n setc %%ah\\n movzwl %%ax,%%eax")
            add(f"{o}_jcc_{R}_{s}",f"mov $1,%%eax\\n {o} {src},{x(1)}\\n jz 1f\\n mov $2,%%eax\\n 1: add $0,%%eax")
    for s,src in (("r","%%xmm2"),("m","%[b]")):
        for o in "vpmovsxbw vpmovsxbd vpmovsxbq vpmovsxwd vpmovsxwq vpmovsxdq vpmovzxbw vpmovzxbd vpmovzxbq vpmovzxwd vpmovzxwq vpmovzxdq".split(): add(f"{o}_{R}_{s}",f"{o} {src},{x(3)}")
        add(f"vcvtps2pd_{R}_{s}",f"vcvtps2pd {src},{x(3)}"); add(f"vcvtdq2pd_{R}_{s}",f"vcvtdq2pd {src},{x(3)}")
    for s,src in srcs:
        add(f"vcvtdq2ps_{R}_{s}",f"vcvtdq2ps {src},{x(3)}")
        for o in ("vrcpps","vrsqrtps"): add(f"{o}_{R}_{s}",f"{o} {src},{x(3)}")
    suf="x" if R=="xmm" else "y"
    add(f"vcvtpd2ps_{R}_r",f"vcvtpd2ps {x(2)},%%xmm3"); add(f"vcvtpd2ps_{R}_m",f"vcvtpd2ps{suf} %[b],%%xmm3")
    add(f"vmovmskps_{R}",f"vmovmskps {x(2)},%%eax"); add(f"vmovmskpd_{R}",f"vmovmskpd {x(2)},%%eax")
    add(f"vlddqu_{R}",f"vlddqu %[b],{x(3)}"); add(f"vmovntdqa_{R}",f"vmovntdqa %[b],{x(3)}")
for o in ("vrcpss","vrsqrtss"):
    for s,src in (("r","%%xmm2"),("m","%[b]")): add(f"{o}_{s}",f"{o} {src},%%xmm1,%%xmm3")
for o in ("vpermps","vpermd"):
    for s,src in (("r","%%ymm2"),("m","%[b]")): add(f"{o}_{s}",f"{o} {src},%%ymm1,%%ymm3")
    add(f"{o}_alias",f"{o} %%ymm2,%%ymm1,%%ymm1\\n vmovaps %%ymm1,%%ymm3")
add("vmovlhps","vmovlhps %%xmm2,%%xmm1,%%xmm3"); add("vmovhlps","vmovhlps %%xmm2,%%xmm1,%%xmm3"); add("vphminposuw_r","vphminposuw %%xmm2,%%xmm3"); add("vphminposuw_m","vphminposuw %[b],%%xmm3")
for o in "vmovlps vmovhps vmovlpd vmovhpd".split(): add(f"{o}_ld",f"{o} %[b],%%xmm1,%%xmm3"); add(f"{o}_st",f"{o} %%xmm2,%[t]")
add("vbroadcastf128","vbroadcastf128 %[b],%%ymm3"); add("vbroadcasti128","vbroadcasti128 %[b],%%ymm3")
for o,n,g in (("vpextrb",16,"%%eax"),("vpextrw",8,"%%eax"),("vpextrd",4,"%%eax"),("vpextrq",2,"%%rax"),("vextractps",4,"%%eax")):
    for i in sorted({0,1,n-1}): add(f"{o}{i}_r",f"{o} ${i},%%xmm2,{g}"); add(f"{o}{i}_m",f"{o} ${i},%%xmm2,%[t]")
for o,n,g in (("vpinsrb",16,"%k[g]"),("vpinsrw",8,"%k[g]"),("vpinsrd",4,"%k[g]"),("vpinsrq",2,"%q[g]")):
    for i in sorted({0,1,n-1}): add(f"{o}{i}_r",f"{o} ${i},{g},%%xmm1,%%xmm3"); add(f"{o}{i}_m",f"{o} ${i},%[b],%%xmm1,%%xmm3")
for i in (0,0x10,0x4e,0xf5):
    add(f"vinsertps{i}_r",f"vinsertps ${i},%%xmm2,%%xmm1,%%xmm3"); add(f"vinsertps{i}_m",f"vinsertps ${i},%[b],%%xmm1,%%xmm3")
add("vdppd_r","vdppd $51,%%xmm2,%%xmm1,%%xmm3"); add("vdppd_m","vdppd $49,%[b],%%xmm1,%%xmm3")
add("maskmovdqu","lea %[t],%%rdi\\n maskmovdqu %%xmm2,%%xmm1"); add("maskmovq","lea %[t],%%rdi\\n movq %[a],%%mm1\\n movq %[b],%%mm2\\n maskmovq %%mm2,%%mm1\\n emms")
print("#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\ntypedef struct{uint64_t q[4];}V __attribute__((aligned(32)));")
for n,a in cases:
    print(f'static void f_{n}(const V*a,const V*b,const V*c,uint64_t g,V*r){{ V t=*c; uint64_t ax; asm volatile("vmovdqa %[a],%%ymm1\\n vmovdqa %[b],%%ymm2\\n vmovdqa %[c],%%ymm4\\n vpcmpeqb %%ymm3,%%ymm3,%%ymm3\\n mov $-1,%%rax\\n {a}\\n vmovdqu %%ymm3,%[r]\\n mov %%rax,%[x]\\n vzeroupper":[r]"=m"(*r),[x]"=r"(ax),[t]"+m"(t):[a]"m"(*a),[b]"m"(*b),[c]"m"(*c),[g]"r"(g):"rax","rdi","xmm1","xmm2","xmm3","xmm4","mm1","mm2","cc","memory"); for(int k=0;k<4;k++) r->q[k]^=t.q[k]*(2*k+3); r->q[0]+=ax*7; }}')
print("static struct{const char*n;void(*f)(const V*,const V*,const V*,uint64_t,V*);}T[]={"+",".join(f'{{"{n}",f_{n}}}' for n,_ in cases)+"};")
print(r'''static uint64_t s; static uint64_t rnd(void){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
static uint64_t pick(void){static const uint64_t sp[]={0,~0ull,0x8000000080000000ull,0x0000001f00000020ull,0x0000000100000000ull,63,64,0x3f80000040000000ull,0x3ff0000000000000ull,0x8080808001020304ull,0x0000000700000003ull,0x7fffffffffffffffull}; return rnd()%2?sp[rnd()%(sizeof sp/8)]:rnd();}
static uint64_t flt(int d){return d?(0x3ff0000000000000ull|(rnd()&0xfffffffffffffull))^(rnd()&0x8000000000000000ull):((uint64_t)(0x3f800000u+(rnd()&0x3fffff))<<32|(0x3f000000u+(rnd()&0xffffff)));}
int main(){for(unsigned t=0;t<sizeof T/sizeof T[0];t++){const char*n=T[t].n; uint64_t h=1469598103934665603ull; s=12345+t; int f=!strncmp(n,"vfm",3)||!strncmp(n,"vdp",3), dbl=strstr(n,"pd_")!=0||!strncmp(n,"vdppd",5); for(int i=0;i<100;i++){V a,b,c,r; for(int k=0;k<4;k++){a.q[k]=f?flt(dbl):pick(); b.q[k]=f?flt(dbl):pick(); c.q[k]=f?flt(dbl):pick();} T[t].f(&a,&b,&c,rnd(),&r); for(int k=0;k<4;k++)h=(h^r.q[k])*1099511628211ull;} printf("%s%s %016llx\n",(!strncmp(n,"vrcp",4)||!strncmp(n,"vrsq",4))?"~ ":"",n,(unsigned long long)h);}}''')
