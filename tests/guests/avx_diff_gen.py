import sys, itertools
cases=[]  # (name, asm line(s), kind)  kind: 'i' int data, 'f' float data, 'g' gather
def add(asm, kind='i'): cases.append((asm, kind))
Y=lambda n:f"ymm{n}"; X=lambda n:f"xmm{n}"
def forms3(m, kind='i', mem=True, scalar=False, xonly=False):
    if not scalar and not xonly:
        add(f"{m} ymm0, ymm1, ymm2", kind); add(f"{m} ymm9, ymm10, ymm3", kind)
        add(f"{m} ymm0, ymm1, ymm0", kind); add(f"{m} ymm3, ymm3, ymm4", kind)
        if mem: add(f"{m} ymm0, ymm1, [rdi+32]", kind)
    add(f"{m} xmm0, xmm1, xmm2", kind); add(f"{m} xmm12, xmm1, xmm13", kind); add(f"{m} xmm2, xmm1, xmm2", kind)
    if mem: add(f"{m} xmm0, xmm1, [rdi+8]" if scalar else f"{m} xmm0, xmm1, [rdi+16]", kind)
def forms2(m, kind='i'):
    if m!='vlddqu': add(f"{m} ymm0, ymm1", kind); add(f"{m} ymm9, ymm10", kind); add(f"{m} xmm0, xmm1", kind)
    add(f"{m} ymm0, [rdi+32]", kind); add(f"{m} xmm1, [rdi+16]", kind)
def forms3i(m, imm, kind='i', ymm=True):
    for i in imm:
        if ymm: add(f"{m} ymm0, ymm1, ymm2, {i}", kind); add(f"{m} ymm0, ymm1, [rdi+32], {i}", kind)
        add(f"{m} xmm0, xmm1, xmm2, {i}", kind); add(f"{m} xmm5, xmm1, [rdi+16], {i}", kind)
def forms2i(m, imm, kind='i', ymm=True):
    sh = m.startswith(('vps','vpsl','vpsr')) and not m.startswith(('vpshuf','vpsadbw','vpsign','vpsub'))
    for i in imm:
        if ymm: add(f"{m} ymm0, ymm1, {i}", kind); (None if sh else add(f"{m} ymm0, [rdi+32], {i}", kind))
        add(f"{m} xmm0, xmm1, {i}", kind); (None if sh else add(f"{m} xmm1, [rdi+16], {i}", kind))

for b in "b w d q".split(): forms3(f"vpadd{b}"); forms3(f"vpsub{b}")
for m in "vpaddsb vpaddsw vpaddusb vpaddusw vpsubsb vpsubsw vpsubusb vpsubusw vpmullw vpmulld vpmulhw vpmulhuw vpmulhrsw vpmuldq vpmuludq vpmaddwd vpmaddubsw vpsadbw vpand vpandn vpor vpxor vpcmpeqb vpcmpeqw vpcmpeqd vpcmpeqq vpcmpgtb vpcmpgtw vpcmpgtd vpcmpgtq vpminub vpminuw vpminud vpminsb vpminsw vpminsd vpmaxub vpmaxuw vpmaxud vpmaxsb vpmaxsw vpmaxsd vpavgb vpavgw vpacksswb vpackuswb vpackssdw vpackusdw vpunpcklbw vpunpcklwd vpunpckldq vpunpcklqdq vpunpckhbw vpunpckhwd vpunpckhdq vpunpckhqdq vpshufb vpsignb vpsignw vpsignd vphaddw vphaddd vphaddsw vphsubw vphsubd vphsubsw".split(): forms3(m)
for m in "vpsllw vpslld vpsllq vpsrlw vpsrld vpsrlq vpsraw vpsrad".split():
    add(f"{m} ymm0, ymm1, xmm2"); add(f"{m} ymm0, ymm1, [rdi+16]"); add(f"{m} xmm0, xmm1, xmm2"); add(f"{m} ymm3, ymm4, xmm3")
    forms2i(m, [1,3,15,17,33,64])
for m in "vpslldq vpsrldq".split(): forms2i(m,[0,3,8,15,16])
for m in "vaddps vaddpd vsubps vsubpd vmulps vmulpd vdivps vdivpd vminps vminpd vmaxps vmaxpd vandps vandpd vandnps vandnpd vorps vorpd vxorps vxorpd vunpcklps vunpcklpd vunpckhps vunpckhpd vhaddps vhaddpd vhsubps vhsubpd vaddsubps vaddsubpd".split(): forms3(m,'f')
for m in "vaddss vaddsd vsubss vsubsd vmulss vmulsd vdivss vdivsd vminss vminsd vmaxss vmaxsd vsqrtss vsqrtsd vcvtss2sd vcvtsd2ss".split(): forms3(m,'f',scalar=True,xonly=True)
for m in "vsqrtps vsqrtpd vcvtdq2ps vcvtps2dq vcvttps2dq vpabsb vpabsw vpabsd vmovaps vmovups vmovapd vmovupd vmovdqa vmovdqu vmovshdup vmovsldup vmovddup vlddqu".split():
    forms2(m,'f' if 'ps' in m or 'pd' in m or 'dup' in m else 'i')
add("vmovaps [rdi+32], ymm3"); add("vmovdqu [rdi+32], ymm5"); add("vmovups [rdi], xmm5"); add("vmovdqa xmm4, xmm5")
for m in "vpshufd vpshufhw vpshuflw".split(): forms2i(m,[0,0x1b,0xe4,0x55])
for i in [0,0x1b,0xc6]: forms3i("vshufps",[i],'f')
forms3i("vshufpd",[0,1,2,3,0xa,5],'f')
forms3i("vblendps",[0,5,0xa5,0xff],'f'); forms3i("vblendpd",[0,1,2,3,9],'f'); forms3i("vpblendw",[0,0x55,0xa3,0xff])
forms3i("vpalignr",[0,3,8,15,16,20]); forms2i("vroundps",[0,1,2,3,9],'f'); forms2i("vroundpd",[0,1,2,3,9],'f')
forms3i("vdpps",[0xff,0x71,0x3f],'f'); forms3i("vdppd",[0xff,0x31],'f',ymm=False); forms3i("vmpsadbw",[0,5,0x2a,0x3f]); forms3i("vpclmulqdq",[0,1,0x10,0x11],ymm=False)
forms3i("vroundss",[0,1,2,3],'f',ymm=False); forms3i("vroundsd",[0,1,2,3],'f',ymm=False)
for p in list(range(32)):
    for m in "vcmpps vcmppd".split(): add(f"{m} ymm0, ymm1, ymm2, {p}",'f'); add(f"{m} xmm0, xmm1, [rdi+16], {p}",'f')
    for m in "vcmpss vcmpsd".split(): add(f"{m} xmm0, xmm1, xmm2, {p}",'f')
for i in [0,1,2,3,0x1b,0xe4,0xff]: add(f"vpermq ymm0, ymm1, {i}"); add(f"vpermpd ymm3, [rdi+32], {i}",'f')
for i in range(0,16,3): add(f"vpermilps ymm0, ymm1, {i*17&255}",'f'); add(f"vpermilpd ymm0, ymm1, {i}",'f'); add(f"vpermilps xmm0, xmm1, {i*17&255}",'f'); add(f"vpermilpd xmm0, [rdi], {i&3}",'f')
for i in [0x20,0x31,0x01,0x08,0x83,0x12,0x44]: add(f"vperm2f128 ymm0, ymm1, ymm2, {i}"); add(f"vperm2i128 ymm0, ymm1, [rdi+32], {i}")
for i in [0,0x55,0xaa,0xff,0x3c]: add(f"vpblendd ymm0, ymm1, ymm2, {i}"); add(f"vpblendd xmm0, xmm1, xmm2, {i&15}")
for i in [0,1]:
    add(f"vinsertf128 ymm0, ymm1, xmm2, {i}"); add(f"vinserti128 ymm0, ymm1, [rdi+16], {i}")
    add(f"vextractf128 xmm0, ymm1, {i}"); add(f"vextracti128 [rdi+16], ymm1, {i}"); add(f"vextracti128 xmm5, ymm9, {i}")
add("vpermd ymm0, ymm1, ymm2"); add("vpermps ymm0, ymm1, [rdi+32]",'f'); add("vpermilps ymm0, ymm1, ymm2",'f'); add("vpermilpd ymm0, ymm1, ymm2",'f'); add("vpermilps xmm0, xmm1, xmm2",'f'); add("vpermilpd xmm0, xmm1, [rdi+16]",'f')
for m in "vbroadcastss vpbroadcastb vpbroadcastw vpbroadcastd vpbroadcastq".split():
    add(f"{m} ymm0, xmm1"); add(f"{m} ymm0, [rdi+3]" if 'b' in m[2:] and m.endswith('b') else f"{m} ymm0, [rdi+8]"); add(f"{m} xmm2, xmm3"); add(f"{m} xmm2, [rdi+8]")
add("vbroadcastsd ymm0, xmm1"); add("vbroadcastsd ymm0, [rdi+8]"); add("vbroadcastf128 ymm0, [rdi+16]"); add("vbroadcasti128 ymm3, [rdi]")
for m in "vpmovsxbw vpmovsxbd vpmovsxbq vpmovsxwd vpmovsxwq vpmovsxdq vpmovzxbw vpmovzxbd vpmovzxbq vpmovzxwd vpmovzxwq vpmovzxdq".split():
    add(f"{m} ymm0, xmm1"); add(f"{m} ymm0, [rdi+8]"); add(f"{m} xmm0, xmm1"); add(f"{m} xmm0, [rdi+8]")
for m in "vpsllvd vpsllvq vpsrlvd vpsrlvq vpsravd".split():
    add(f"{m} ymm0, ymm1, ymm2"); add(f"{m} xmm0, xmm1, [rdi+16]"); add(f"{m} ymm3, ymm4, [rdi+32]")
for m in "vmaskmovps vmaskmovpd".split(): add(f"{m} ymm0, ymm1, [rdi+32]",'f'); add(f"{m} xmm0, xmm1, [rdi+16]",'f'); add(f"{m} [rdi+32], ymm1, ymm2",'f'); add(f"{m} [rdi+16], xmm1, xmm2",'f')
for m in "vpmaskmovd vpmaskmovq".split(): add(f"{m} ymm0, ymm1, [rdi+32]"); add(f"{m} xmm0, xmm1, [rdi+16]"); add(f"{m} [rdi+32], ymm1, ymm2")
for m in "vtestps vtestpd vptest".split(): add(f"{m} ymm0, ymm1"); add(f"{m} xmm0, [rdi+16]"); add(f"{m} ymm2, ymm2")
for m in "vblendvps vblendvpd vpblendvb".split(): add(f"{m} ymm0, ymm1, ymm2, ymm3"); add(f"{m} xmm0, xmm1, [rdi+16], xmm4"); add(f"{m} ymm8, ymm9, ymm10, ymm11")
for m in "vmovmskps vmovmskpd vpmovmskb".split(): add(f"{m} eax, ymm1",'f'); add(f"{m} eax, xmm1",'f')
add("vcvtph2ps ymm0, xmm1"); add("vcvtph2ps xmm0, [rdi+8]"); add("vcvtph2ps ymm0, [rdi+16]")
for i in [0,1,2,3,4]: add(f"vcvtps2ph xmm0, ymm1, {i}",'f'); add(f"vcvtps2ph [rdi+16], ymm1, {i}",'f'); add(f"vcvtps2ph [rdi+8], xmm1, {i}",'f')
add("vcvtps2pd ymm0, xmm1",'f'); add("vcvtps2pd xmm0, [rdi+8]",'f'); add("vcvtps2pd ymm0, [rdi+16]",'f'); add("vcvtpd2ps xmm0, ymm1",'f'); add("vcvtpd2ps xmm0, xmm1",'f')
add("vcvtdq2pd ymm0, xmm1"); add("vcvtdq2pd xmm0, [rdi+8]"); add("vcvttpd2dq xmm0, ymm1",'f'); add("vcvtpd2dq xmm0, ymm1",'f'); add("vcvttpd2dq xmm0, xmm1",'f')
add("vzeroupper"); add("vzeroall")
for m in "vmovd xmm0, eax;vmovq xmm0, rax;vmovd eax, xmm1;vmovq rax, xmm1;vmovq xmm0, xmm1;vmovq xmm0, [rdi+8];vmovq [rdi+8], xmm1;vmovss xmm0, xmm1, xmm2;vmovsd xmm0, xmm1, xmm2;vmovss xmm0, [rdi+4];vmovsd xmm0, [rdi+8];vmovss [rdi+4], xmm1;vmovsd [rdi+8], xmm1;vmovlps xmm0, xmm1, [rdi+8];vmovhps xmm0, xmm1, [rdi+8];vmovlpd xmm0, xmm1, [rdi+8];vmovhpd xmm0, xmm1, [rdi+8];vmovlps [rdi+8], xmm1;vmovhps [rdi+8], xmm1;vmovhlps xmm0, xmm1, xmm2;vmovlhps xmm0, xmm1, xmm2;vpinsrb xmm0, xmm1, eax, 3;vpinsrw xmm0, xmm1, eax, 5;vpinsrd xmm0, xmm1, eax, 2;vpinsrq xmm0, xmm1, rax, 1;vpextrb eax, xmm1, 4;vpextrw eax, xmm1, 6;vpextrd eax, xmm1, 3;vpextrq rax, xmm1, 1;vpextrb [rdi+1], xmm1, 4;vextractps eax, xmm1, 2;vinsertps xmm0, xmm1, xmm2, 0x1d;vinsertps xmm0, xmm1, [rdi+4], 0x10;vcvtsi2sd xmm0, xmm1, eax;vcvtsi2ss xmm0, xmm1, rax;vcvtsd2si eax, xmm1;vcvttss2si rax, xmm1;vcvttsd2si eax, xmm1;vcvtss2si eax, xmm1;vucomiss xmm0, xmm1;vcomisd xmm0, xmm1;vucomisd xmm2, [rdi+8];vphminposuw xmm0, xmm1;vaesenc xmm0, xmm1, xmm2;vaesdeclast xmm0, xmm1, [rdi+16];vaesimc xmm0, xmm1;vaeskeygenassist xmm0, xmm1, 0x1b;vmovntdq [rdi+32], ymm1;vmovntdqa ymm0, [rdi+32];vmovntps [rdi+16], xmm1;vmaskmovdqu xmm0, xmm1;vpcmpistri xmm0, xmm1, 0x1a;vpcmpestrm xmm0, xmm1, 0x0c".split(';'): add(m.strip(), 'f' if ('ss' in m or 'sd' in m or 'ps' in m) else 'i')
for m in "vfmadd vfmsub vfnmadd vfnmsub".split():
    for o in ["132","213","231"]:
        for t in ["ps","pd"]: add(f"{m}{o}{t} ymm0, ymm1, ymm2",'f'); add(f"{m}{o}{t} xmm0, xmm1, [rdi+16]",'f'); add(f"{m}{o}{t} ymm3, ymm4, ymm3",'f')
        for t in ["ss","sd"]: add(f"{m}{o}{t} xmm0, xmm1, xmm2",'f'); add(f"{m}{o}{t} xmm0, xmm1, [rdi+8]",'f')
for m in "vfmaddsub vfmsubadd".split():
    for o in ["132","213","231"]:
        for t in ["ps","pd"]: add(f"{m}{o}{t} ymm0, ymm1, ymm2",'f'); add(f"{m}{o}{t} xmm0, xmm1, [rdi+16]",'f')
# gathers: ymm0 dst, ymm1 idx, ymm2 mask, base rsi, scale 4
for m,sc in [("vpgatherdd",4),("vgatherdps",4),("vpgatherdq",8),("vgatherdpd",8),("vpgatherqd",4),("vgatherqps",4),("vpgatherqq",8),("vgatherqpd",8)]:
    k=m[-2:] if m.startswith("vpg") else m[-3:-1]+""
    d=m[len("vpgather"):len("vpgather")+1] if m.startswith("vpg") else m[len("vgather"):len("vgather")+1]
    typ=m[-2:] if m.startswith("vpg") else m[-2:]
    if d=="d" and m.endswith(("dd","ps")):
        add(f"{m} ymm0, [rsi+ymm1*{sc}+4], ymm2",'g'); add(f"{m} xmm0, [rsi+xmm1*{sc}], xmm2",'g')
    elif d=="d":
        add(f"{m} ymm0, [rsi+xmm1*{sc}], ymm2",'g'); add(f"{m} xmm0, [rsi+xmm1*{sc}], xmm2",'g')
    elif m.endswith(("qd","qps")):
        add(f"{m} xmm0, [rsi+ymm1*{sc}], xmm2",'g'); add(f"{m} xmm0, [rsi+xmm1*{sc}], xmm2",'g')
    else:
        add(f"{m} ymm0, [rsi+ymm1*{sc}+4], ymm2",'g'); add(f"{m} xmm0, [rsi+xmm1*{sc}], xmm2",'g')
# xsave
print(len(cases), file=sys.stderr)
out=['#include <stdio.h>\n#include <stdint.h>\n#include <stdlib.h>\n#include <string.h>\n']
asm=[]
for k,(a,kind) in enumerate(cases):
    lines="\\n".join(a.split(";"))
    asm.append(f'''__asm__(".intel_syntax noprefix\\n.globl t{k}\\nt{k}:\\n push rbx\\n mov r9, rdx\\n mov r10, rsi\\n"
 "vmovdqu ymm0,[rdi]\\n vmovdqu ymm1,[rdi+32]\\n vmovdqu ymm2,[rdi+64]\\n vmovdqu ymm3,[rdi+96]\\n vmovdqu ymm4,[rdi+128]\\n vmovdqu ymm5,[rdi+160]\\n vmovdqu ymm6,[rdi+192]\\n vmovdqu ymm7,[rdi+224]\\n"
 "vmovdqu ymm8,[rdi+256]\\n vmovdqu ymm9,[rdi+288]\\n vmovdqu ymm10,[rdi+320]\\n vmovdqu ymm11,[rdi+352]\\n vmovdqu ymm12,[rdi+384]\\n vmovdqu ymm13,[rdi+416]\\n vmovdqu ymm14,[rdi+448]\\n vmovdqu ymm15,[rdi+480]\\n"
 "mov rax,0x123456789abcdef0\\n mov rcx,0x0f0e0d0c0b0a0908\\n xor ebx,ebx\\n add ebx,1\\n mov rdi, rsi\\n"
 "{lines}\\n"
 "pushfq\\n pop rbx\\n and rbx,0x8d5\\n mov [r9+512],rbx\\n mov [r9+520],rax\\n"
 "vmovdqu [r9],ymm0\\n vmovdqu [r9+32],ymm1\\n vmovdqu [r9+64],ymm2\\n vmovdqu [r9+96],ymm3\\n vmovdqu [r9+128],ymm4\\n vmovdqu [r9+160],ymm5\\n vmovdqu [r9+192],ymm6\\n vmovdqu [r9+224],ymm7\\n"
 "vmovdqu [r9+256],ymm8\\n vmovdqu [r9+288],ymm9\\n vmovdqu [r9+320],ymm10\\n vmovdqu [r9+352],ymm11\\n vmovdqu [r9+384],ymm12\\n vmovdqu [r9+416],ymm13\\n vmovdqu [r9+448],ymm14\\n vmovdqu [r9+480],ymm15\\n"
 "mov rcx,[r10+0]\\n mov [r9+528],rcx\\n mov rcx,[r10+8]\\n mov [r9+536],rcx\\n mov rcx,[r10+16]\\n mov [r9+544],rcx\\n mov rcx,[r10+24]\\n mov [r9+552],rcx\\n mov rcx,[r10+32]\\n mov [r9+560],rcx\\n mov rcx,[r10+40]\\n mov [r9+568],rcx\\n mov rcx,[r10+48]\\n mov [r9+576],rcx\\n mov rcx,[r10+56]\\n mov [r9+584],rcx\\n mov rcx,[r10+64]\\n mov [r9+592],rcx\\n mov rcx,[r10+72]\\n mov [r9+600],rcx\\n"
 " pop rbx\\n ret\\n.att_syntax prefix\\n");''')
out+=asm
out.append("typedef void (*fn)(void*,void*,void*);\n")
for k in range(len(cases)): out.append(f"extern void t{k}(void*,void*,void*);")
out.append("static const struct { const char*n; char kind; fn f; } T[] = {")
for k,(a,kind) in enumerate(cases): out.append(f'{{"{a}", \'{kind}\', t{k}}},')
out.append("};")
out.append(r'''
static uint64_t rs = 88172645463325252ULL; static uint64_t rnd(void){ rs ^= rs<<13; rs ^= rs>>7; rs ^= rs<<17; return rs; }
static void fillf(float*p,int n){ for(int i=0;i<n;i++){ int r=rnd()%20; float v=(float)((int)(rnd()%2001)-1000)/ (float)(1+rnd()%16); if(r==0)v=0; if(r==1)v=-0.0f; if(r==2)v=1e30f; if(r==3)v=-1e-30f; p[i]=v; } }
static void fillfd(double*p,int n){ for(int i=0;i<n;i++){ int r=rnd()%20; double v=(double)((int)(rnd()%2001)-1000)/ (double)(1+rnd()%16); if(r==0)v=0; if(r==1)v=-0.0; if(r==2)v=1e300; p[i]=v; } }
int main(void){
  static uint8_t in[512] __attribute__((aligned(64))), data[256] __attribute__((aligned(64))), out[608] __attribute__((aligned(64)));
  for (unsigned t=0;t<sizeof T/sizeof *T;t++) for(int it=0; it<6; it++){
    for(int i=0;i<512;i+=8){uint64_t r=rnd(); if(it&1) r&=0x00ff00ff00ff00ffULL; memcpy(in+i,&r,8);} for(int i=0;i<256;i+=8){uint64_t r=rnd(); if(it&1) r&=0x00ff00ff00ff00ffULL; memcpy(data+i,&r,8);}
    if(T[t].kind=='f'){ if(it&2){ fillfd((double*)in,64); fillfd((double*)data,32);} else { fillf((float*)in,128); fillf((float*)data,64);} }
    if(T[t].kind=='g'){ if(it&1) memset(in+64,0xff,32); if(it&2) memset(in+64,0x80,16);
        for(int i=0;i<4;i++) ((uint64_t*)(in+32))[i]=rnd()%8; }
    if(T[t].kind=='x'){ }
    memset(out,0xcc,sizeof out);
    T[t].f(in,data,out);
    uint64_t h=1469598103934665603ULL; for(unsigned i=0;i<sizeof out;i++){ h^=out[i]; h*=1099511628211ULL; }
    printf("%u %d %016llx %s\n",t,it,(unsigned long long)h,T[t].n);
  }
  return 0; }
''')
open('avxt.c','w').write("\n".join(out))
