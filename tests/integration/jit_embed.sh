#!/bin/sh
# fuse: cmp/test/sub/add/and + jcc over every condition, operand form and size, with the flags dead or live at the exits (tests/guests/jit_fuse.c, 19200 cases);
# vec: palignr, pmovmskb, the pxor zero idiom (tests/guests/jit_vec.c);
# inplace: shl/shr/sar/rol/ror by an immediate and imul on pinned registers with the flags dead (tests/guests/jit_inplace_gen.py, ~23000 cases), one host instruction each.
# pin: guest r8..r15 pinned to host registers: ~9000 generated cases (tests/guests/jit_pin_gen.py, needs python3) with every register live and different, native vs interpreter vs JIT.
# JIT tests for translations that have no AArch64 hardware in the loop: the 66 0F 38 instructions (tests/guests/jit_sse4_*.c), imul / rol / ror with live flags (tests/guests/jit_alu.c)
# cvttss2si / cvttsd2si (tests/guests/jit_cvt.c), cvtpi2ps / cvt(t)ps2pi and the pd forms with an MMX register (tests/guests/mmx_cvt.c) pmuludq (tests/guests/jit_pmul.c) and packed float arithmetic (tests/guests/jit_pfp.c).
# BMI1 / BMI2 (VEX), ADX, MOVBE, LZCNT / TZCNT, RDRAND / RDSEED (tests/guests/jit_bmi.c) AES-NI / PCLMULQDQ (tests/guests/jit_crypto.c) and the SHA extensions (tests/guests/jit_sha.c).
# jrcxz / jecxz in every flag state and as a loop head, rdrand / rdseed behind a branch never taken (tests/guests/jit_jrcxz.c).
# xsave: xsave / xsaveopt / xsavec / xrstor and rdfsbase, in the JIT (rdfsbase: interpreter) (tests/guests/jit_xsave.c; needs an AVX host).
# avx2: scalar float, FMA, vcmp, conversions, vmovd / vmovq, broadcasts, shuffles, shifts, packs, blends, 128-bit lane operations (tests/guests/jit_avx2.c; needs an AVX2 + FMA host).
# avx: VEX moves / logic / integer and packed float arithmetic / vpmovmskb / vzeroupper, 128 and 256 bits (tests/guests/jit_avx.c; needs an AVX2 host).
# fpn: float -> int conversions, round* (every MXCSR.RC), dpps / dppd (all imm8), crc32, legacy and VEX forms (tests/guests/jit_fpn.c; needs an AVX host).
# ssen: legacy SSE integer / shuffle / blend / min-max forms translated to NEON (tests/guests/jit_ssen_gen.py, needs python3).
# ssen2: movmskps / movmskpd, cmpps / cmppd, hadd / hsub / addsub ps and pd, insertps (tests/guests/jit_ssen2.c).
# ssex: rcp / rsqrt, mpsadbw, phminposuw, mm <-> float conversions, pinsr / pextr with memory (tests/guests/jit_ssex.py, needs python3).
# vssen: the VEX 128 / 256-bit forms of the integer, shuffle and horizontal operations (tests/guests/jit_vssen.py, needs python3 and an AVX2 host).
# vex2: the VEX-only forms and maskmovq / maskmovdqu (tests/guests/jit_vex2.py, needs python3 and an AVX2 + FMA host).
# cmps: cmpss / cmpsd with every predicate (tests/guests/jit_cmps.c).
# mmxn: MMX integer ops, shifts, pinsrw / pextrw, extractps, cvtps2pd / cvtpd2ps (tests/guests/jit_mmxn.py, needs python3).
# fldcw / fnstcw m16 in every addressing form, with the effect on rounding and precision and a faulting access (tests/guests/jit_fcw.c).
# x87 (tests/guests/jit_x87.c): fld / fild / fst / fist / fcom / fcomi on values around every format boundary, in every rounding control.
# x87arith (tests/guests/jit_x87arith.c): fadd / fmul / fsub / fsubr (D8 / DC / DE register forms, D8 / DC memory forms), fchs, fabs on ties, sticky bits, cancellation, denormals, NaN, infinity, overflow, underflow, an empty register, every precision / rounding control; encodings the SDM has no value for are marked '~'.
# x87ext (tests/guests/jit_x87ext.c): the other inline x87 forms: fst / fist / fild m, fiadd .. fidivr, fcom* / ficom / ftst / fcomi with jcc / setcc behind them, fcmovcc, fxam, the constants, fnstsw / fninit / fnclex, faulting operands.
# x87special (tests/guests/jit_x87special.c): fadd .. fdivr with zero, infinity and NaN operands, every rounding and precision control, masked and unmasked IE / ZE / PE / OE / UE.
# x87misc (tests/guests/jit_x87misc.c): fincstp / ffree and friends, the environment instructions, fbld / fbstp, fxtract, fprem / fprem1.
# avxgm (tests/guests/jit_avxgm.c): vgather*, vmaskmov* / vpmaskmov*, vcvtph2ps / vcvtps2ph, vpmuludq, vmaskmovdqu, vmovq xmm, xmm and vmpsadbw ymm, with faults in the middle of a gather.
# sysx87 (tests/guests/jit_sysx87.c): fxsave / xsave with denormal, pseudo-denormal, unnormal, pseudo NaN values, syscall (rcx, r11, flags, signals around it), cpuid.
# mdbt (tests/guests/jit_mdbt.c): mul / imul / div / idiv r/m8|16 (with #DE) and lock bts / btr / btc in every size, aligned and not.
# pcmpstr / pcmpstrvex (tests/guests/jit_pcmpstr.c): pcmpistri / pcmpistrm / pcmpestri / pcmpestrm for every imm8 (256 values), implicit and explicit lengths (positive, negative, INT_MIN, 64-bit with REX.W), register and memory operands; pcmpstrvex is the VEX build (needs an AVX host).
# x87load (tests/guests/jit_x87load.c): fld m32 / m64 / m80 and fstp m80 of zeros, infinities, NaNs, denormals and unnormals, also on a full stack.
# Each guest is run natively, under the interpreter (-nojit) and under the AArch64 JIT, whose generated code is executed by the interpreter of tests/oracle/aarch64/ (-DPEMU_JIT_EMBED,
# see tests/oracle/aarch64/embed_hook.inc.h). Interpreter and JIT must agree on every line; the native run only on the lines without a leading '~' (flags that the SDM calls undefined).
# x86_64 host with gcc and a static libc.  usage: tests/integration/jit_embed.sh [BUILD_DIR]
set -e
cd "$(dirname "$0")/../.."
[ "$(uname -m)" = x86_64 ] || { echo "jit_embed: x86_64 host required, skipping"; exit 0; }
CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
echo 'int main(void){return 0;}' > "$T/s.c"
$CC -static -o "$T/s" "$T/s.c" 2>/dev/null || { echo "jit_embed: no static libc, skipping"; exit 0; }
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_EMBED -c tests/oracle/aarch64/oracle.c -o "$T/a64.o"
$CC -O2 -w -DPEMU_UNIT_TEST_LIBC -DPEMU_JIT_EMBED -c src/pemu.c -o "$T/x64.o"
$CC -o "$T/core_embed" "$T/x64.o" "$T/a64.o" -lm -lpthread
rc=0
export PEMU_X87_LEAN=1          # the bit-level x87 paths on (an aarch64 host runs them by default, an x86_64 host has them off): the x87 guest must give the FPU's results through them
for g in xsave avx avx2 sse4_reg sse4_mem alu muldiv ext cvt mmxcvt fuse vec pmul pfp pin inplace hc hci ro shuf seg fcw mxcsr jrcxz fwait bmi crypto sha x87 x87move x87arith x87ext x87misc x87special x87load mdbt pcmpstr pcmpstrvex shiftx ssen ssen2 cmps mmxn ssex vssen vex2 fpn avxgm nohelper native2 native3 easy medium sysx87 xmmfault x87sqrtpc; do
    case $g in sysx87) f=tests/guests/jit_sysx87.c; fl=-mno-red-zone ;; medium) f=tests/guests/jit_medium.c; fl="-no-pie -mno-red-zone -mavx" ;; easy) f=tests/guests/jit_easy.c; fl="-no-pie -mno-red-zone" ;; native3) f=tests/guests/jit_native3.c; fl="-mavx -mxsavec -mxsaveopt -mno-red-zone" ;; native2) f=tests/guests/jit_native2.c; fl="-msse4.2 -mmovbe -mfsgsbase -mno-red-zone" ;; nohelper) f=tests/guests/jit_nohelper.c; fl="-mcx16 -msse3" ;; xsave) f=tests/guests/jit_xsave.c; fl=-mavx ;; avx) f=tests/guests/jit_avx.c; fl=-mavx2 ;; avx2) f=tests/guests/jit_avx2.c; fl="-mavx2 -mfma" ;; mmxcvt) f=tests/guests/mmx_cvt.c; fl= ;; sse4_*|vec|pmul|pfp|shuf|ssen2|cmps) f=tests/guests/jit_$g.c; fl=-msse4.2 ;; hci) f=tests/guests/jit_$g.c; fl="-msse4.2" ;; ro|seg|bmi) f=tests/guests/jit_$g.c; fl=-mno-red-zone ;; shiftx) f=tests/guests/jit_shiftx.c; fl="-mno-red-zone -DFULL" ;; crypto) f=tests/guests/jit_$g.c; fl="-maes -mpclmul -msse4.2" ;; pcmpstr) f=tests/guests/jit_pcmpstr.c; fl="-msse4.2 -mno-red-zone" ;; pcmpstrvex) f=tests/guests/jit_pcmpstr.c; fl="-mavx -DVEX -mno-red-zone" ;; sha) f=tests/guests/jit_$g.c; fl="-msha -msse4.2" ;; fpn) f=tests/guests/jit_$g.c; fl=-mavx ;; avxgm) f=tests/guests/jit_avxgm.c; fl="-mavx2 -mf16c" ;; *) f=tests/guests/jit_$g.c; fl= ;; esac
    if [ $g = native2 ] && ! { grep -qw fsgsbase /proc/cpuinfo && grep -qw movbe /proc/cpuinfo; }; then echo "jit_embed native2: host lacks fsgsbase / movbe, skipping"; continue; fi
    if [ $g = native3 ] && ! { grep -qw avx /proc/cpuinfo && grep -qw xsavec /proc/cpuinfo && grep -qw xsaveopt /proc/cpuinfo; }; then echo "jit_embed native3: host lacks avx / xsavec / xsaveopt, skipping"; continue; fi
    if [ $g = xsave ] && ! grep -qw avx /proc/cpuinfo; then echo "jit_embed xsave: host lacks avx, skipping"; continue; fi
    if [ $g = pcmpstrvex ] && ! grep -qw avx /proc/cpuinfo; then echo "jit_embed pcmpstrvex: host lacks avx, skipping"; continue; fi
    if [ $g = fpn ] && ! grep -qw avx /proc/cpuinfo; then echo "jit_embed fpn: host lacks avx, skipping"; continue; fi
    if { [ $g = avx ] || [ $g = avx2 ]; } && ! grep -qw avx2 /proc/cpuinfo; then echo "jit_embed avx: host lacks avx2, skipping"; continue; fi
    if [ $g = shiftx ] && ! grep -qw bmi2 /proc/cpuinfo; then echo "jit_embed shiftx: host lacks bmi2, skipping"; continue; fi
    if [ $g = avxgm ] && ! { grep -qw avx2 /proc/cpuinfo && grep -qw f16c /proc/cpuinfo; }; then echo "jit_embed avxgm: host lacks avx2 / f16c, skipping"; continue; fi
    if [ $g = easy ] && ! grep -qw clwb /proc/cpuinfo; then echo "jit_embed easy: host lacks clwb, skipping"; continue; fi
    if [ $g = medium ] && ! { grep -qw avx /proc/cpuinfo && grep -qw rdrand /proc/cpuinfo && grep -qw rdseed /proc/cpuinfo && grep -qw rdpid /proc/cpuinfo; }; then echo "jit_embed medium: host lacks avx / rdrand / rdseed / rdpid, skipping"; continue; fi
    if [ $g = pin ]; then
        command -v python3 >/dev/null || { echo "jit_embed pin: python3 missing, skipping"; continue; }
        python3 tests/guests/jit_pin_gen.py > "$T/jit_pin.c"; f=$T/jit_pin.c; fl=-no-pie     # fixed addresses: pointers in registers print the same natively and emulated
    fi
    if [ $g = inplace ]; then
        command -v python3 >/dev/null || { echo "jit_embed inplace: python3 missing, skipping"; continue; }
        python3 tests/guests/jit_inplace_gen.py > "$T/jit_inplace.c"; f=$T/jit_inplace.c       # shl/shr/sar/rol/ror by imm and imul on pinned registers, flags dead: translated to one host instruction
    fi
    if [ $g = mmxn ]; then
        command -v python3 >/dev/null || { echo "jit_embed mmxn: python3 missing, skipping"; continue; }
        grep -qw sse4_2 /proc/cpuinfo || { echo "jit_embed mmxn: host lacks sse4.2, skipping"; continue; }
        python3 tests/guests/jit_mmxn.py > "$T/jit_mmxn.c"; f=$T/jit_mmxn.c; fl="-mssse3 -msse4.2"
    fi
    if [ $g = ssex ]; then
        command -v python3 >/dev/null || { echo "jit_embed ssex: python3 missing, skipping"; continue; }
        grep -qw sse4_2 /proc/cpuinfo || { echo "jit_embed ssex: host lacks sse4.2, skipping"; continue; }
        python3 tests/guests/jit_ssex.py > "$T/jit_ssex.c"; f=$T/jit_ssex.c; fl="-mssse3 -msse4.2"
    fi
    if [ $g = vssen ]; then
        command -v python3 >/dev/null || { echo "jit_embed vssen: python3 missing, skipping"; continue; }
        grep -qw avx2 /proc/cpuinfo || { echo "jit_embed vssen: host lacks avx2, skipping"; continue; }
        python3 tests/guests/jit_vssen.py > "$T/jit_vssen.c"; f=$T/jit_vssen.c; fl=-mavx2
    fi
    if [ $g = vex2 ]; then
        command -v python3 >/dev/null || { echo "jit_embed vex2: python3 missing, skipping"; continue; }
        { grep -qw avx2 /proc/cpuinfo && grep -qw fma /proc/cpuinfo; } || { echo "jit_embed vex2: host lacks avx2 / fma, skipping"; continue; }
        python3 tests/guests/jit_vex2.py > "$T/jit_vex2.c"; f=$T/jit_vex2.c; fl="-mavx2 -mfma"
    fi
    if [ $g = ssen ]; then
        command -v python3 >/dev/null || { echo "jit_embed ssen: python3 missing, skipping"; continue; }
        grep -qw sse4_2 /proc/cpuinfo || { echo "jit_embed ssen: host lacks sse4.2, skipping"; continue; }
        python3 tests/guests/jit_ssen_gen.py > "$T/jit_ssen.c"; f=$T/jit_ssen.c; fl=-msse4.2
    fi
    $CC -O1 -w $fl -static -o "$T/g_$g" "$f" -lm
    "$T/g_$g" | grep -v '^~' > "$T/native-$g"
    timeout 120 "$T/core_embed" -nojit "$T/g_$g" > "$T/nojit-$g" 2>&1 || true
    PEMU_JIT_STATS=1 timeout 300 "$T/core_embed" "$T/g_$g" > "$T/jit-$g" 2> "$T/stats-$g" || true
    if diff -u "$T/nojit-$g" "$T/jit-$g" > "$T/diff"; then echo "jit_embed $g (jit = interpreter): ok"; else cat "$T/diff"; echo "jit_embed $g (jit = interpreter): FAILED"; rc=1; fi
    for v in nojit jit; do
        grep -v '^~' "$T/$v-$g" > "$T/$v-$g.def"
        if diff -u "$T/native-$g" "$T/$v-$g.def" > "$T/diff"; then echo "jit_embed $g ($v = native): ok"; else cat "$T/diff"; echo "jit_embed $g ($v = native): FAILED"; rc=1; fi
    done
done
# crc32 on a host without FEAT_CRC32 (PEMU_JIT_NOCRC): the table loop must give the same results, without the helper (class 1 = 0F 38, opcodes f0 / f1)
if [ -f "$T/g_fpn" ]; then
    PEMU_JIT_NOCRC=1 PEMU_JIT_STATS=1 timeout 300 "$T/core_embed" "$T/g_fpn" > "$T/jit-nocrc" 2> "$T/stats-nocrc" || true
    if ! diff -q "$T/jit-fpn" "$T/jit-nocrc" > /dev/null; then echo "jit_embed fpn without FEAT_CRC32: FAILED, output differs"; rc=1
    elif grep 'run through a C helper' "$T/stats-nocrc" | grep -qE 'c1 f[01]\]'; then echo "jit_embed fpn without FEAT_CRC32: FAILED, crc32 still runs through the helper"; rc=1
    else echo "jit_embed fpn without FEAT_CRC32 (table loop): ok"; fi
fi
if [ -f "$T/g_xsave" ]; then       # xsave / xrstor (ld.so's symbol lookup) must not fall back to the interpreter
    mkdir -p "$T/hx"; HOME="$T/hx" timeout 60 "$T/core_embed" "$T/g_xsave" > /dev/null 2>&1 || true
    if grep -qE 'jit-fallback.*: (41 )?0f ae (24|2c|34|6c)' "$T/hx/.pemu/pemu.log" 2>/dev/null; then echo "jit_embed: xsave / xrstor still fall back: FAILED"; rc=1
    else echo "jit_embed: xsave / xrstor no longer fall back: ok"; fi
fi
# what the JIT translates must not run through the interpreter any more (the register-operand guest uses no memory form, so even pmovsxbq/pmovzxbq are translated)
if ! grep -q 'third opcode byte, executed fallbacks' "$T/stats-sse4_reg" && ! grep -q 'interpreter fallbacks executed' "$T/stats-sse4_reg"; then
    echo "jit_embed: no per-opcode fallback statistics in the JIT output: FAILED"; rc=1
elif grep -E 'executed fallbacks.* 38/(17|1c|1d|1e|2[0-5]|29|2b|3[0-5]|3[7-9a-f]|40) x' "$T/stats-sse4_reg" > /dev/null; then
    grep 'executed fallbacks' "$T/stats-sse4_reg"; echo "jit_embed: a translated 0F 38 instruction still falls back: FAILED"; rc=1
else echo "jit_embed: translated 0F 38 instructions no longer fall back: ok"; fi
if ! grep -q 'interpreter fallbacks executed' "$T/stats-alu"; then echo "jit_embed: no fallback statistics for the alu guest: FAILED"; rc=1
elif grep 'interpreter fallbacks executed' "$T/stats-alu" | grep -E ' (0f af|69|6b|c1|d1) x' > /dev/null; then
    grep 'interpreter fallbacks executed' "$T/stats-alu"; echo "jit_embed: imul / rol / ror still fall back: FAILED"; rc=1
else echo "jit_embed: imul / rol / ror with live flags no longer fall back: ok"; fi
if ! grep -q 'interpreter fallbacks executed' "$T/stats-ext"; then echo "jit_embed: no fallback statistics for the ext guest: FAILED"; rc=1
elif grep 'interpreter fallbacks executed' "$T/stats-ext" | grep -E ' (98|99|69|6b|9c|9d) x' > /dev/null; then
    grep 'interpreter fallbacks executed' "$T/stats-ext"; echo "jit_embed: cbw / cwd / imul r16, imm / pushf / popf still fall back: FAILED"; rc=1
else echo "jit_embed: cbw / cwd / imul r16, imm / pushf / popf no longer fall back: ok"; fi
if ! grep -q 'interpreter fallbacks executed' "$T/stats-cvt"; then echo "jit_embed: no fallback statistics for the cvt guest: FAILED"; rc=1
elif grep 'interpreter fallbacks executed' "$T/stats-cvt" | grep -E ' 0f 2c x' > /dev/null; then
    grep 'interpreter fallbacks executed' "$T/stats-cvt"; echo "jit_embed: cvttss2si / cvttsd2si still fall back: FAILED"; rc=1
else echo "jit_embed: cvttss2si / cvttsd2si no longer fall back: ok"; fi
# fldcw / fnstcw are D9 /5 and D9 /7: with the option (262144) off every one of them runs through the helper, so the helper count of opcode D9 must be clearly higher
PEMU_JIT_OPT=262143 PEMU_JIT_STATS=1 timeout 300 "$T/core_embed" "$T/g_fcw" > "$T/jit-fcw-off" 2> "$T/stats-fcw-off" || true
if ! diff -q "$T/jit-fcw" "$T/jit-fcw-off" > /dev/null; then echo "jit_embed: fcw output differs with the translation switched off: FAILED"; rc=1; fi
d9on=$(grep 'run through a C helper' "$T/stats-fcw" | sed -n 's/.*\[p0 c3 d9\] x\([0-9]*\).*/\1/p'); d9off=$(grep 'run through a C helper' "$T/stats-fcw-off" | sed -n 's/.*\[p0 c3 d9\] x\([0-9]*\).*/\1/p')
d9on=${d9on:-0}     # no D9 helper call at all is fine: fld m32 is inline too
if [ -z "$d9off" ]; then echo "jit_embed: no helper statistics for the fcw guest: FAILED"; rc=1
elif [ "$d9off" -lt $((d9on + 500)) ]; then echo "jit_embed: fldcw / fnstcw still run through the helper ($d9on with, $d9off without the translation): FAILED"; rc=1
else echo "jit_embed: fldcw / fnstcw are translated (D9 helper calls $d9off -> $d9on): ok"; fi
# fld st(i) / fxch / fld1 / fldz (D9) and fst / fstp st(i) (DD) with the option (262144) off all run through the helper: with it on, the helper must see only the stack faults
PEMU_JIT_OPT=262143 PEMU_JIT_STATS=1 timeout 300 "$T/core_embed" "$T/g_x87move" > "$T/jit-x87move-off" 2> "$T/stats-x87move-off" || true
if ! diff -q "$T/jit-x87move" "$T/jit-x87move-off" > /dev/null; then echo "jit_embed: x87move output differs with the translation switched off: FAILED"; rc=1; fi
mvsum() { grep 'run through a C helper' "$1" | grep -o '\[p0 c3 d[9d]\] x[0-9]*' | sed 's/.* x//' | awk '{ s += $1 } END { print s + 0 }'; }
mv_on=$(mvsum "$T/stats-x87move"); mv_off=$(mvsum "$T/stats-x87move-off")
if ! grep -q "run through a C helper" "$T/stats-x87move-off"; then echo "jit_embed: no helper statistics for the x87move guest: FAILED"; rc=1
elif [ "$mv_off" -eq 0 ] || [ "$mv_on" -gt $((mv_off / 3)) ]; then echo "jit_embed: x87 register moves still run through the helper ($mv_off without, ${mv_on:-0} with the translation): FAILED"; rc=1
else echo "jit_embed: fld st(i) / fxch / fld1 / fldz / fst(p) st(i) are translated (helper calls $mv_off -> ${mv_on:-0}): ok"; fi
if ! grep -q 'flag producers fused' "$T/stats-fuse" || grep -q ' 0 flag producers fused' "$T/stats-fuse"; then echo "jit_embed: no flag producer was fused in the fuse guest: FAILED"; rc=1; else echo "jit_embed: cmp/test/sub/add + jcc are fused: ok"; fi
if grep 'interpreter fallbacks executed' "$T/stats-vec" | grep -E ' 0f 3a x' > /dev/null; then echo "jit_embed: palignr still falls back: FAILED"; rc=1; else echo "jit_embed: palignr no longer falls back: ok"; fi
if ! grep -q 'interpreter fallbacks executed' "$T/stats-pmul" && ! grep -q 'no translated instruction falls back' "$T/stats-pmul"; then echo "jit_embed: no fallback statistics for the pmul guest: FAILED"; rc=1
elif grep 'interpreter fallbacks executed' "$T/stats-pmul" | grep -E ' 0f f4 x' > /dev/null; then
    grep 'interpreter fallbacks executed' "$T/stats-pmul"; echo "jit_embed: pmuludq still falls back: FAILED"; rc=1
else echo "jit_embed: pmuludq no longer falls back: ok"; fi
if ! grep -q 'interpreter fallbacks executed' "$T/stats-pfp"; then echo "jit_embed: no fallback statistics for the pfp guest: FAILED"; rc=1
elif grep 'interpreter fallbacks executed' "$T/stats-pfp" | grep -E ' 0f (14|15|51|58|59|5c|5e) x' > /dev/null; then
    grep 'interpreter fallbacks executed' "$T/stats-pfp"; echo "jit_embed: packed float arithmetic still falls back: FAILED"; rc=1
else echo "jit_embed: packed float arithmetic no longer falls back: ok"; fi
# the helper-call translations (cpuid, rdtsc, xgetbv, string instructions, shld / shrd, locked bt*, narrow adc / sbb / rotates, mul / div 8 and 16 bit, the SSE / x87 long tail)
for g in hc hci; do
    if ! grep -q 'interpreter fallbacks executed' "$T/stats-$g"; then echo "jit_embed: no fallback statistics for the $g guest: FAILED"; rc=1
    elif grep 'interpreter fallbacks executed' "$T/stats-$g" | grep -E ' (0f a2|0f 31|0f 01|a4|a5|a6|a7|aa|ab|ac|ad|ae|af|0f a4|0f a5|0f ac|0f ad|0f ae|0f ab|0f b3|0f bb|0f ba|0f c2|0f c6|0f 70|0f e6|0f 3a|0f 38|0f 5a|0f 5b|0f 7c|0f 7d|0f d0|0f 50|0f 2d|0f 12|0f 16|0f f0|0f e4|0f e5|0f f5|0f f6|d8|d9|da|db|dc|dd|de|df|80|10|11|12|13|14|18|19|1c|1d|d0|d2|66 d3) x' > /dev/null; then
        grep 'interpreter fallbacks executed' "$T/stats-$g"; echo "jit_embed: a helper-call translation ($g) still falls back: FAILED"; rc=1
    else echo "jit_embed: $g instructions are translated (only syscall / hlt / pushf / idiv-by-register may still run in the interpreter): ok"; fi
done
# pop r/m64, mov r/m16,Sreg and mov Sreg,r/m16 are on the hot path of Wine's system call dispatcher: they must be translated. The one 8f left is pop [rsp+disp] (the address is formed after rsp moved), which the guest uses on purpose.
if ! grep -q 'interpreter fallbacks executed' "$T/stats-seg"; then echo "jit_embed: no fallback statistics for the seg guest: FAILED"; rc=1
elif grep 'interpreter fallbacks executed' "$T/stats-seg" | grep -E ' (8c|8e) x' > /dev/null || [ "$(grep 'interpreter fallbacks executed' "$T/stats-seg" | grep -oE ' 8f x[0-9]+' | sed 's/.* x//' | head -1 | grep . || echo 0)" -gt 1 ]; then
    grep 'interpreter fallbacks executed' "$T/stats-seg"; echo "jit_embed: pop r/m64 / mov Sreg still fall back: FAILED"; rc=1
else echo "jit_embed: pop r/m64 / mov r/m16,Sreg / mov Sreg,r/m16 no longer fall back: ok"; fi
# jrcxz / jecxz (e3) are a cbz on the register with two chained exits: they used to end the block and run through the interpreter on every execution.
# rdrand / rdseed are not advertised by cpuid, so code behind their feature test is never run, but the JIT decodes into it: that must not be logged as jit-fallback.
if ! grep -q 'interpreter fallbacks executed' "$T/stats-jrcxz"; then echo "jit_embed: no fallback statistics for the jrcxz guest: FAILED"; rc=1
elif grep 'interpreter fallbacks executed' "$T/stats-jrcxz" | grep -E ' e3 x' > /dev/null; then
    grep 'interpreter fallbacks executed' "$T/stats-jrcxz"; echo "jit_embed: jrcxz / jecxz still fall back: FAILED"; rc=1
else echo "jit_embed: jrcxz / jecxz no longer fall back: ok"; fi
H=$T/home-jrcxz; mkdir -p "$H"; HOME=$H timeout 300 "$T/core_embed" "$T/g_jrcxz" > /dev/null 2>&1 || true
if grep -E 'jit-fallback.*instruction \[(67 )?e3\]|jit-fallback.*0f c7' "$H/.pemu/pemu.log" > /dev/null 2>&1; then
    grep jit-fallback "$H/.pemu/pemu.log"; echo "jit_embed: jrcxz / rdrand / rdseed are logged as jit-fallback: FAILED"; rc=1
else echo "jit_embed: jrcxz / rdrand / rdseed are not logged as jit-fallback: ok"; fi
# fwait (9b) used to be "not translated": every fstcw / fwait ran through the interpreter and was logged as jit-fallback (the unmasked-exception case still does, by design)
if ! grep -q 'interpreter fallbacks executed' "$T/stats-fwait"; then echo "jit_embed: no fallback statistics for the fwait guest: FAILED"; rc=1
elif grep 'interpreter fallbacks executed' "$T/stats-fwait" | grep -E ' 9b x([0-9]{3,}|[2-9][0-9])' > /dev/null; then
    grep 'interpreter fallbacks executed' "$T/stats-fwait"; echo "jit_embed: fwait still falls back: FAILED"; rc=1
else echo "jit_embed: fwait no longer falls back: ok"; fi
H=$T/home-fwait; mkdir -p "$H"; HOME=$H timeout 300 "$T/core_embed" "$T/g_fwait" > /dev/null 2>&1 || true
if grep -E 'jit-fallback.*instruction \[9b\]' "$H/.pemu/pemu.log" > /dev/null 2>&1; then
    grep jit-fallback "$H/.pemu/pemu.log"; echo "jit_embed: fwait is logged as jit-fallback: FAILED"; rc=1
else echo "jit_embed: fwait is not logged as jit-fallback: ok"; fi
# ldmxcsr / stmxcsr are a word load / store against the CPU struct (JO_FCW, t = 2 / 3): libm's sin / log / exp / floor save and restore mxcsr on every call, so they must not run through a C helper
if ! grep -q 'run through a C helper' "$T/stats-mxcsr"; then echo "jit_embed: no helper statistics for the mxcsr guest: FAILED"; rc=1
elif grep 'run through a C helper' "$T/stats-mxcsr" | grep -q '\[p0 c4 ae\]'; then
    grep 'run through a C helper' "$T/stats-mxcsr"; echo "jit_embed: ldmxcsr / stmxcsr still run through a C helper: FAILED"; rc=1
else echo "jit_embed: ldmxcsr / stmxcsr are translated: ok"; fi
# BMI1 / BMI2 (bextr included), movbe r32|r64 and the 16-bit lzcnt / tzcnt are translated (rdrand / rdseed stay with the interpreter, by design);
# adcx / adox, aes* and pclmulqdq run through the helper of the 0F 38 / 0F 3A class, not through a generic fallback
if ! grep -q 'interpreter fallbacks executed' "$T/stats-bmi"; then echo "jit_embed: no fallback statistics for the bmi guest: FAILED"; rc=1
else
    c4=$(grep 'interpreter fallbacks executed' "$T/stats-bmi" | grep -oE ' c4 x[0-9]+' | sed 's/.* x//' | head -1); c4=${c4:-0}
    bc=$(grep 'interpreter fallbacks executed' "$T/stats-bmi" | grep -oE ' 0f b[cd] x[0-9]+' | sed 's/.* x//' | head -1); bc=${bc:-0}
    if [ "$c4" -gt 0 ] || [ "$bc" -gt 0 ] || grep 'run through a C helper' "$T/stats-bmi" | grep -qE '\[p0 c1 f[01]\]'; then
        grep -E 'fallbacks executed|C helper' "$T/stats-bmi"; echo "jit_embed: BMI / movbe / lzcnt / tzcnt still fall back (c4 x$c4, 0f bc / bd x$bc): FAILED"; rc=1
    else echo "jit_embed: BMI1 / BMI2 (bextr too), movbe and the 16-bit lzcnt / tzcnt are translated: ok"; fi
fi
# shifts / rotates / rcl / rcr with the flags wanted or the count in cl, and pop [rsp+disp], are translated or run through a dedicated helper
if grep -qw bmi2 /proc/cpuinfo; then
    if ! grep -q 'interpreter fallbacks executed' "$T/stats-shiftx"; then echo "jit_embed: no fallback statistics for the shiftx guest: FAILED"; rc=1
    elif grep 'interpreter fallbacks executed' "$T/stats-shiftx" | grep -E ' (c0|c1|d0|d1|d2|d3|8f|c4) x' > /dev/null; then
        grep 'interpreter fallbacks executed' "$T/stats-shiftx"; echo "jit_embed: shifts / rotates / pop [rsp+disp] still fall back: FAILED"; rc=1
    else echo "jit_embed: shifts / rotates / rcl / rcr and pop [rsp+disp] no longer fall back: ok"; fi
fi
exit $rc
