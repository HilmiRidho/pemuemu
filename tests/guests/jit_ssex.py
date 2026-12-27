#!/usr/bin/env python3
# rcp / rsqrt are estimates on hardware: their lines start with ~ (interpreter and JIT must still agree).
# Generates the guest for rcp / rsqrt, mpsadbw, phminposuw, the mm <-> float conversions, pinsr / pextr to memory and the remaining MMX forms. SPDX-License-Identifier: Apache-2.0
cases=[]
def add(n,a): cases.append((n,a))
for o in ("rcpps","rsqrtps","rcpss","rsqrtss","phminposuw"):
    for s,src in (("r","%%xmm2"),("m","%[b]"),("s","%%xmm1")): add(f"{o}_{s}",f"{o} {src},%%xmm1")
for i in range(8):
    for s,src in (("r","%%xmm2"),("m","%[b]"),("s","%%xmm1")): add(f"mpsadbw{i}_{s}",f"mpsadbw ${i},{src},%%xmm1")
for o in ("cvtpi2ps","cvtpi2pd"):
    for s,src in (("r","%%mm2"),("m","%[b]")): add(f"{o}_{s}",f"{o} {src},%%xmm1")
for o in ("cvtps2pi","cvttps2pi","cvtpd2pi","cvttpd2pi"):
    for s,src in (("r","%%xmm2"),("m","%[b]")): add(f"{o}_{s}",f"{o} {src},%%mm1")
for s,src in (("r","%%mm2"),("m","%[b]"),("s","%%mm1")):
    add(f"pshufb_{s}",f"pshufb {src},%%mm1")
    for i in (0,1,5,7,8,9,15,16,17,255): add(f"palignr{i}_{s}",f"palignr ${i},{src},%%mm1")
add("pmovmskb","pmovmskb %%mm2,%%eax\\n movd %%eax,%%mm1"); add("movntq","movntq %%mm2,%[t]\\n movq %[t],%%mm1")
for o,n in (("pextrb",16),("pextrw",8),("pextrd",4),("pextrq",2),("extractps",4)):
    for i in sorted({0,1,n-1,n+1}): add(f"{o}{i}_m",f"movdqa %[a],%%xmm3\\n movdqa %%xmm3,%[t]\\n {o} ${i},%%xmm2,%[t]\\n movdqa %[t],%%xmm1")
for o,n in (("pinsrb",16),("pinsrw",8),("pinsrd",4),("pinsrq",2)):
    for i in sorted({0,1,n-1,n+1}): add(f"{o}{i}_m",f"{o} ${i},%[b],%%xmm1")
for i in (0,3,5): add(f"pinsrw{i}_mm_m",f"pinsrw ${i},%[b],%%mm1")
print("#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\ntypedef struct{uint64_t q[2];}V __attribute__((aligned(16)));")
for n,a in cases:
    print(f'static void f_{n}(const V*a,const V*b,V*r){{V t={{{{0,0}}}}; asm volatile("movdqa %[a],%%xmm1\\n movdqa %[b],%%xmm2\\n movq %[a],%%mm1\\n movq %[b],%%mm2\\n {a}\\n movdqu %%xmm1,%[r]\\n movq %%mm1,%[s]\\n emms":[r]"=m"(*r),[s]"=m"(t.q[0]),[t]"+m"(t):[a]"m"(*a),[b]"m"(*b):"rax","xmm1","xmm2","xmm3","mm1","mm2","memory"); r->q[0]^=t.q[0]*3; r->q[1]^=t.q[1];}}')
print("static struct{const char*n;void(*f)(const V*,const V*,V*);}T[]={"+",".join(f'{{"{n}",f_{n}}}' for n,_ in cases)+"};")
print(r'''static uint64_t s; static uint64_t rnd(void){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
static uint64_t pick(void){static const uint64_t sp[]={0,~0ull,0x8000800080008000ull,0x3f8000004000000ull,0x7f8000007fc00000ull,0x4f000000cf000000ull,0x3fc00000bfc00000ull,0x41e0000000000000ull,0xc1e0000000200000ull,0x3ff8000000000000ull,0x0303030303030303ull,0x8707860580030201ull,1}; return rnd()%2?sp[rnd()%(sizeof sp/8)]:rnd();}
int main(){for(unsigned t=0;t<sizeof T/sizeof T[0];t++){uint64_t h=1469598103934665603ull; s=12345+t; for(int i=0;i<200;i++){V a={{pick(),pick()}},b={{pick(),pick()}},r; T[t].f(&a,&b,&r); h=(h^r.q[0])*1099511628211ull; h=(h^r.q[1])*1099511628211ull;} printf("%s%s %016llx\n",(strncmp(T[t].n,"rcp",3)&&strncmp(T[t].n,"rsqrt",5))?"":"~ ",T[t].n,(unsigned long long)h);}}''')
