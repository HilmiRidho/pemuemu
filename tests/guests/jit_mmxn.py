#!/usr/bin/env python3
# Generates the guest for the MMX (and cvtps2pd / cvtpd2ps / extractps) NEON translations. SPDX-License-Identifier: Apache-2.0
ops="punpcklbw punpcklwd punpckldq punpckhbw punpckhwd punpckhdq packsswb packssdw packuswb pmaddwd psadbw pmulhuw pmulhw psrlw psrld psrlq psraw psrad psllw pslld psllq phaddw phaddd phsubw phsubd phaddsw phsubsw pmaddubsw psignb psignw psignd pmulhrsw pabsb pabsw pabsd".split()
cases=[]
for o in ops:
    for s,src in (("r","%%mm2"),("m","%[b]"),("s","%%mm1")): cases.append((f"{o}_{s}",f"{o} {src},%%mm1"))
for o in "psrlw psrld psrlq psraw psrad psllw pslld psllq".split():
    for i in (0,1,7,15,16,31,32,63,64,255): cases.append((f"{o}_i{i}",f"{o} ${i},%%mm1"))
for i in (0,1,3,5):
    cases.append((f"pinsrw{i}",f"pinsrw ${i},%k[g],%%mm1")); cases.append((f"pextrw{i}",f"pextrw ${i},%%mm2,%%eax\\n movd %%eax,%%mm1"))
    cases.append((f"extractps{i}",f"extractps ${i},%%xmm2,%%eax\\n movd %%eax,%%mm1"))
for s_,src in (("r","%%mm2"),):
    cases.append(("movq2dq",f"movq2dq %%mm2,%%xmm1\\n movdq2q %%xmm1,%%mm1"))
for o in ("cvtps2pd","cvtpd2ps"):
    for s,src in (("r","%%xmm2"),("m","%[b]")): cases.append((f"{o}_{s}",f"{o} {src},%%xmm1\\n movdq2q %%xmm1,%%mm1\\n punpckhqdq %%xmm1,%%xmm1\\n movdq2q %%xmm1,%%mm3\\n pxor %%mm3,%%mm1"))
print("#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\ntypedef struct{uint64_t q[2];}V __attribute__((aligned(16)));")
for n,a in cases:
    print(f'static uint64_t f_{n}(const V*a,const V*b,uint64_t g){{uint64_t r; asm volatile("movdqa %[a],%%xmm1\\n movdqa %[b],%%xmm2\\n movq %[a],%%mm1\\n movq %[b],%%mm2\\n {a}\\n movq %%mm1,%[r]\\n emms":[r]"=m"(r):[a]"m"(*a),[b]"m"(*b),[g]"r"(g):"rax","xmm1","xmm2","mm1","mm2","mm3"); return r;}}')
print("static struct{const char*n;uint64_t(*f)(const V*,const V*,uint64_t);}T[]={"+",".join(f'{{"{n}",f_{n}}}' for n,_ in cases)+"};")
print(r'''static uint64_t s; static uint64_t rnd(void){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
static uint64_t pick(void){static const uint64_t sp[]={0,~0ull,0x8000800080008000ull,0x7fff7fff7fff7fffull,0x8000000080000000ull,0x7f7f7f7f80808080ull,0x3f800000bf800000ull,0x3ff0000000000000ull,1,15,16,31,32,63,64,255,0x100000000ull}; return rnd()%3?sp[rnd()%(sizeof sp/8)]:rnd();}
int main(){for(unsigned t=0;t<sizeof T/sizeof T[0];t++){uint64_t h=1469598103934665603ull; s=12345+t; for(int i=0;i<200;i++){V a={{pick(),pick()}},b={{pick(),pick()}}; uint64_t g=rnd(); h=(h^T[t].f(&a,&b,g))*1099511628211ull;} printf("%s %016llx\n",T[t].n,(unsigned long long)h);}}''')
