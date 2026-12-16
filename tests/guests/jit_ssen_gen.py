#!/usr/bin/env python3
# Generates the guest for the legacy-SSE to NEON translations (JO_SSEN): register, memory and dst==src forms on random and edge inputs. SPDX-License-Identifier: Apache-2.0
two="pmaddwd pmaddubsw psadbw pmulhw pmulhuw pmulhrsw pmuldq packsswb packssdw phaddw phaddd phsubw phsubd phaddsw phsubsw psignb psignw psignd psllw pslld psllq psraw psrad psrlw psrld psrlq movsldup movshdup minps maxps minpd maxpd".split()
cases=[]  # (name, asm-with-%xmm1 dst and SRC placeholder, memsize)
for o in two: cases.append((o,o+" SRC,%xmm1",16))
cases+=[("movddup","movddup SRC,%xmm1",8),("cvtdq2pd","cvtdq2pd SRC,%xmm1",8)]
for o in ["pshuflw","pshufhw"]:
    for i in (0,0x1b,0x4e,0xb1,0xe4,0xff,0x93): cases.append((f"{o}_{i}",f"{o} ${i},SRC,%xmm1",16))
for o,n in [("blendps",16),("blendpd",4),("pblendw",256)]:
    for i in sorted(set([0,1,2,3,n-1,5%n,0xa5%n,0x3c%n])): cases.append((f"{o}_{i}",f"{o} ${i},SRC,%xmm1",16))
for o in ["pblendvb","blendvps","blendvpd"]: cases.append((o,o+" %xmm0,SRC,%xmm1",16))
reg=[]
for o,n,r in [("pinsrb",16,"%r9d"),("pinsrw",8,"%r9d"),("pinsrd",4,"%r9d"),("pinsrq",2,"%r9"),("pinsrd",4,"%eax"),("pinsrb",16,"%esi")]:
    for i in sorted({0,1,n-1,n+1}): reg.append((f"{o}_{i}_{r[1:]}",f"{o} ${i},{r},%xmm1"))
for o,n,r in [("pextrb",16,"%r9d"),("pextrw",8,"%r9d"),("pextrd",4,"%r9d"),("pextrq",2,"%r9"),("pextrw",8,"%eax"),("pextrd",4,"%edi")]:
    for i in sorted({0,1,n-1,n+1}): reg.append((f"{o}_{i}_{r[1:]}",f"{o} ${i},%xmm1,{r}"))
out=['#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\ntypedef struct{uint8_t b[16];}V __attribute__((aligned(16)));']
def fn(name,asm,dstalias=False):
    return f'''static uint64_t f_{name}(const V*a,const V*b,const V*m,uint64_t g,V*r){{ uint64_t gout;
 asm volatile("movdqa %[a],%%xmm1\\n movdqa %[b],%%xmm2\\n movdqa %[m],%%xmm0\\n mov %[g],%%r9\\n mov %[g],%%rax\\n mov %[g],%%rsi\\n mov %[g],%%rdi\\n {asm}\\n movdqa %%xmm1,%[r]\\n mov %%r9,%%r10\\n xor %%rax,%%r10\\n rol $17,%%r10\\n xor %%rdi,%%r10\\n mov %%r10,%[o]"
 :[r]"=m"(*r),[o]"=r"(gout):[a]"m"(*a),[b]"m"(*b),[m]"m"(*m),[g]"r"(g):"xmm0","xmm1","xmm2","rax","rsi","rdi","r9","r10","cc","memory"); return gout; }}'''
names=[]
def q(s): return s.replace('%','%%')
for n,a,ms in cases:
    for suf,src in (("r","%xmm2"),("m","%[b]"),("s","%xmm1")):
        nm=n+"_"+suf; names.append(nm)
        body=q(a.replace("SRC","\0")).replace("\0","%%xmm2" if suf=="r" else "%%xmm1" if suf=="s" else "%[b]")
        out.append(fn(nm,body))
for n,a in reg: names.append(n); out.append(fn(n,q(a)))
out.append("static struct{const char*n;uint64_t(*f)(const V*,const V*,const V*,uint64_t,V*);}T[]={"+",".join(f'{{"{n}",f_{n}}}' for n in names)+"};")
out.append(r'''static uint64_t s=88172645463325252ull; static uint64_t rnd(void){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
static void fill(V*v){ static const uint64_t sp[]={0,~0ull,0x8000800080008000ull,0x7fff7fff7fff7fffull,0x8000000080000000ull,0x7f7f7f7f80808080ull,0x7fc000007f800000ull,0xff800000ffc00001ull,0x7ff8000000000000ull,0x7ff0000000000000ull,0x8000000000000000ull,0x3f800000bf800000ull,1,0x10,0x1f,0x20,0x3f,0x40,7,15,16,31,32,63,64,65,255,256,0x100000000ull,0x0000000100000001ull};
 for(int i=0;i<2;i++){uint64_t x=rnd()%3?sp[rnd()%(sizeof sp/8)]:rnd(); memcpy(v->b+8*i,&x,8);} }
int main(){ for(unsigned t=0;t<sizeof T/sizeof T[0];t++){ uint64_t h=1469598103934665603ull; s=12345+t;
 for(int it=0;it<200;it++){V a,b,m,r; fill(&a);fill(&b);fill(&m); uint64_t g=T[t].f(&a,&b,&m,rnd(),&r); uint64_t x[2]; memcpy(x,&r,16); h=(h^x[0])*1099511628211ull; h=(h^x[1])*1099511628211ull; h=(h^g)*1099511628211ull;}
 printf("%s %016llx\n",T[t].n,(unsigned long long)h);} }''')
print("\n".join(out))
