/* Generated cases: shifts / rotates / rcl / rcr with the count in cl or an immediate and the flags read afterwards, pop to [sp+disp], BMI1 / BMI2 with 32-bit operands.
 * A line without '~' holds only what the SDM defines and must match a native run; a '~' line holds all six flags and is compared between interpreter and JIT only. */
#include <stdio.h>
typedef unsigned long U;
static void ps(const char *s) { fputs(s, stdout); }
static void px(U v) { printf("%016lx", v); }
static U bmem = 0x8badf00d;
__attribute__((noinline)) static void f1(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f2(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f3(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f4(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f5(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f6(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f7(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f8(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f9(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f10(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f11(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f12(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f13(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f14(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f15(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f16(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f17(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f18(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f19(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f20(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f21(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\troll %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f22(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\troll $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f23(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\troll $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f24(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\troll $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f25(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\troll $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f26(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\troll %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f27(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\troll $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f28(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\troll $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f29(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\troll $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f30(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\troll $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f31(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq %%cl, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f32(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq $0, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f33(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq $1, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f34(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq $3, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f35(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq $63, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f36(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f37(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f38(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f39(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f40(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trolq $63, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f41(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f42(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f43(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f44(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f45(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f46(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f47(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f48(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f49(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f50(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f51(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f52(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f53(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f54(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f55(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f56(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f57(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f58(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f59(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f60(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f61(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f62(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f63(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f64(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f65(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f66(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f67(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f68(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f69(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f70(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f71(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq %%cl, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f72(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq $0, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f73(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq $1, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f74(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq $3, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f75(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq $63, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f76(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f77(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f78(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f79(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f80(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorq $63, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f81(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f82(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f83(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f84(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f85(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f86(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f87(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f88(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f89(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f90(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f91(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f92(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f93(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f94(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f95(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f96(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f97(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f98(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f99(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f100(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f101(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f102(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f103(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f104(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f105(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f106(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f107(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f108(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f109(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f110(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f111(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq %%cl, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f112(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq $0, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f113(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq $1, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f114(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq $3, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f115(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq $63, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f116(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f117(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f118(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f119(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f120(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclq $63, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f121(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f122(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f123(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f124(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f125(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f126(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f127(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f128(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f129(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f130(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f131(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f132(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f133(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f134(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f135(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f136(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f137(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f138(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f139(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f140(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f141(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f142(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f143(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f144(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f145(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f146(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f147(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f148(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f149(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f150(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f151(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq %%cl, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f152(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq $0, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f153(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq $1, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f154(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq $3, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f155(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq $63, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f156(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f157(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f158(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f159(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f160(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrq $63, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f161(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f162(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f163(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f164(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f165(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f166(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f167(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f168(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f169(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f170(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f171(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f172(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f173(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f174(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f175(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f176(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f177(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f178(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f179(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f180(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f181(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f182(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f183(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f184(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f185(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f186(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f187(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f188(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f189(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f190(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f191(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq %%cl, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f192(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq $0, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f193(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq $1, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f194(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq $3, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f195(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq $63, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f196(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f197(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f198(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f199(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f200(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlq $63, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f201(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f202(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f203(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f204(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f205(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f206(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f207(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f208(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f209(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f210(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f211(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f212(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f213(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f214(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f215(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f216(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f217(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f218(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f219(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f220(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f221(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f222(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f223(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f224(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f225(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f226(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f227(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f228(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f229(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f230(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f231(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq %%cl, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f232(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq $0, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f233(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq $1, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f234(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq $3, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f235(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq $63, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f236(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f237(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f238(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f239(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f240(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrq $63, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f241(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f242(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f243(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f244(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f245(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f246(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f247(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f248(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f249(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f250(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f251(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f252(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f253(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f254(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f255(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f256(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f257(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f258(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f259(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f260(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f261(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f262(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f263(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f264(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f265(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f266(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f267(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f268(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f269(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f270(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f271(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq %%cl, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f272(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq $0, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f273(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq $1, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f274(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq $3, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f275(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq $63, %%rax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f276(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f277(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f278(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f279(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f280(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarq $63, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f281(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tandn %%eax, %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f282(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsr %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f283(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsi %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f284(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsmsk %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f285(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tbzhi %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f286(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tbextr %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f287(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlx %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f288(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrx %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f289(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarx %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f290(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tpdep %%eax, %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f291(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tpext %%eax, %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f292(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorx $7, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f293(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tmulx %%eax, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f294(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tandn (%[p]), %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f295(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsr (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f296(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsi (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f297(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsmsk (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f298(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tbzhi %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f299(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tbextr %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f300(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlx %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f301(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrx %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f302(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarx %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f303(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tpdep (%[p]), %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f304(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tpext (%[p]), %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f305(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorx $7, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f306(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tmulx (%[p]), %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static U poptest(U a) {
    U r, r2;
    __asm__ volatile("push $0x1234\n\tpush $0x5678\n\tpush %[a]\n\tpop 8(%%rsp)\n\tpop %[r2]\n\tpop %[r]" : [r]"=&r"(r), [r2]"=&r"(r2) : [a]"r"(a) : "memory");
    return r * 3 + r2; }
static struct { void (*f)(U*, U, U, U*); int t, w, imm; const char *name; } sh[] = {
{ f1, 0, 8, -1, "rolb cl" },
{ f2, 0, 8, 0, "rolb $0" },
{ f3, 0, 8, 1, "rolb $1" },
{ f4, 0, 8, 3, "rolb $3" },
{ f5, 0, 8, 7, "rolb $7" },
{ f6, 0, 8, -1, "rolb cl mem" },
{ f7, 0, 8, 0, "rolb $0 mem" },
{ f8, 0, 8, 1, "rolb $1 mem" },
{ f9, 0, 8, 3, "rolb $3 mem" },
{ f10, 0, 8, 7, "rolb $7 mem" },
{ f11, 0, 16, -1, "rolw cl" },
{ f12, 0, 16, 0, "rolw $0" },
{ f13, 0, 16, 1, "rolw $1" },
{ f14, 0, 16, 3, "rolw $3" },
{ f15, 0, 16, 15, "rolw $15" },
{ f16, 0, 16, -1, "rolw cl mem" },
{ f17, 0, 16, 0, "rolw $0 mem" },
{ f18, 0, 16, 1, "rolw $1 mem" },
{ f19, 0, 16, 3, "rolw $3 mem" },
{ f20, 0, 16, 15, "rolw $15 mem" },
{ f21, 0, 32, -1, "roll cl" },
{ f22, 0, 32, 0, "roll $0" },
{ f23, 0, 32, 1, "roll $1" },
{ f24, 0, 32, 3, "roll $3" },
{ f25, 0, 32, 31, "roll $31" },
{ f26, 0, 32, -1, "roll cl mem" },
{ f27, 0, 32, 0, "roll $0 mem" },
{ f28, 0, 32, 1, "roll $1 mem" },
{ f29, 0, 32, 3, "roll $3 mem" },
{ f30, 0, 32, 31, "roll $31 mem" },
{ f31, 0, 64, -1, "rolq cl" },
{ f32, 0, 64, 0, "rolq $0" },
{ f33, 0, 64, 1, "rolq $1" },
{ f34, 0, 64, 3, "rolq $3" },
{ f35, 0, 64, 63, "rolq $63" },
{ f36, 0, 64, -1, "rolq cl mem" },
{ f37, 0, 64, 0, "rolq $0 mem" },
{ f38, 0, 64, 1, "rolq $1 mem" },
{ f39, 0, 64, 3, "rolq $3 mem" },
{ f40, 0, 64, 63, "rolq $63 mem" },
{ f41, 1, 8, -1, "rorb cl" },
{ f42, 1, 8, 0, "rorb $0" },
{ f43, 1, 8, 1, "rorb $1" },
{ f44, 1, 8, 3, "rorb $3" },
{ f45, 1, 8, 7, "rorb $7" },
{ f46, 1, 8, -1, "rorb cl mem" },
{ f47, 1, 8, 0, "rorb $0 mem" },
{ f48, 1, 8, 1, "rorb $1 mem" },
{ f49, 1, 8, 3, "rorb $3 mem" },
{ f50, 1, 8, 7, "rorb $7 mem" },
{ f51, 1, 16, -1, "rorw cl" },
{ f52, 1, 16, 0, "rorw $0" },
{ f53, 1, 16, 1, "rorw $1" },
{ f54, 1, 16, 3, "rorw $3" },
{ f55, 1, 16, 15, "rorw $15" },
{ f56, 1, 16, -1, "rorw cl mem" },
{ f57, 1, 16, 0, "rorw $0 mem" },
{ f58, 1, 16, 1, "rorw $1 mem" },
{ f59, 1, 16, 3, "rorw $3 mem" },
{ f60, 1, 16, 15, "rorw $15 mem" },
{ f61, 1, 32, -1, "rorl cl" },
{ f62, 1, 32, 0, "rorl $0" },
{ f63, 1, 32, 1, "rorl $1" },
{ f64, 1, 32, 3, "rorl $3" },
{ f65, 1, 32, 31, "rorl $31" },
{ f66, 1, 32, -1, "rorl cl mem" },
{ f67, 1, 32, 0, "rorl $0 mem" },
{ f68, 1, 32, 1, "rorl $1 mem" },
{ f69, 1, 32, 3, "rorl $3 mem" },
{ f70, 1, 32, 31, "rorl $31 mem" },
{ f71, 1, 64, -1, "rorq cl" },
{ f72, 1, 64, 0, "rorq $0" },
{ f73, 1, 64, 1, "rorq $1" },
{ f74, 1, 64, 3, "rorq $3" },
{ f75, 1, 64, 63, "rorq $63" },
{ f76, 1, 64, -1, "rorq cl mem" },
{ f77, 1, 64, 0, "rorq $0 mem" },
{ f78, 1, 64, 1, "rorq $1 mem" },
{ f79, 1, 64, 3, "rorq $3 mem" },
{ f80, 1, 64, 63, "rorq $63 mem" },
{ f81, 2, 8, -1, "rclb cl" },
{ f82, 2, 8, 0, "rclb $0" },
{ f83, 2, 8, 1, "rclb $1" },
{ f84, 2, 8, 3, "rclb $3" },
{ f85, 2, 8, 7, "rclb $7" },
{ f86, 2, 8, -1, "rclb cl mem" },
{ f87, 2, 8, 0, "rclb $0 mem" },
{ f88, 2, 8, 1, "rclb $1 mem" },
{ f89, 2, 8, 3, "rclb $3 mem" },
{ f90, 2, 8, 7, "rclb $7 mem" },
{ f91, 2, 16, -1, "rclw cl" },
{ f92, 2, 16, 0, "rclw $0" },
{ f93, 2, 16, 1, "rclw $1" },
{ f94, 2, 16, 3, "rclw $3" },
{ f95, 2, 16, 15, "rclw $15" },
{ f96, 2, 16, -1, "rclw cl mem" },
{ f97, 2, 16, 0, "rclw $0 mem" },
{ f98, 2, 16, 1, "rclw $1 mem" },
{ f99, 2, 16, 3, "rclw $3 mem" },
{ f100, 2, 16, 15, "rclw $15 mem" },
{ f101, 2, 32, -1, "rcll cl" },
{ f102, 2, 32, 0, "rcll $0" },
{ f103, 2, 32, 1, "rcll $1" },
{ f104, 2, 32, 3, "rcll $3" },
{ f105, 2, 32, 31, "rcll $31" },
{ f106, 2, 32, -1, "rcll cl mem" },
{ f107, 2, 32, 0, "rcll $0 mem" },
{ f108, 2, 32, 1, "rcll $1 mem" },
{ f109, 2, 32, 3, "rcll $3 mem" },
{ f110, 2, 32, 31, "rcll $31 mem" },
{ f111, 2, 64, -1, "rclq cl" },
{ f112, 2, 64, 0, "rclq $0" },
{ f113, 2, 64, 1, "rclq $1" },
{ f114, 2, 64, 3, "rclq $3" },
{ f115, 2, 64, 63, "rclq $63" },
{ f116, 2, 64, -1, "rclq cl mem" },
{ f117, 2, 64, 0, "rclq $0 mem" },
{ f118, 2, 64, 1, "rclq $1 mem" },
{ f119, 2, 64, 3, "rclq $3 mem" },
{ f120, 2, 64, 63, "rclq $63 mem" },
{ f121, 3, 8, -1, "rcrb cl" },
{ f122, 3, 8, 0, "rcrb $0" },
{ f123, 3, 8, 1, "rcrb $1" },
{ f124, 3, 8, 3, "rcrb $3" },
{ f125, 3, 8, 7, "rcrb $7" },
{ f126, 3, 8, -1, "rcrb cl mem" },
{ f127, 3, 8, 0, "rcrb $0 mem" },
{ f128, 3, 8, 1, "rcrb $1 mem" },
{ f129, 3, 8, 3, "rcrb $3 mem" },
{ f130, 3, 8, 7, "rcrb $7 mem" },
{ f131, 3, 16, -1, "rcrw cl" },
{ f132, 3, 16, 0, "rcrw $0" },
{ f133, 3, 16, 1, "rcrw $1" },
{ f134, 3, 16, 3, "rcrw $3" },
{ f135, 3, 16, 15, "rcrw $15" },
{ f136, 3, 16, -1, "rcrw cl mem" },
{ f137, 3, 16, 0, "rcrw $0 mem" },
{ f138, 3, 16, 1, "rcrw $1 mem" },
{ f139, 3, 16, 3, "rcrw $3 mem" },
{ f140, 3, 16, 15, "rcrw $15 mem" },
{ f141, 3, 32, -1, "rcrl cl" },
{ f142, 3, 32, 0, "rcrl $0" },
{ f143, 3, 32, 1, "rcrl $1" },
{ f144, 3, 32, 3, "rcrl $3" },
{ f145, 3, 32, 31, "rcrl $31" },
{ f146, 3, 32, -1, "rcrl cl mem" },
{ f147, 3, 32, 0, "rcrl $0 mem" },
{ f148, 3, 32, 1, "rcrl $1 mem" },
{ f149, 3, 32, 3, "rcrl $3 mem" },
{ f150, 3, 32, 31, "rcrl $31 mem" },
{ f151, 3, 64, -1, "rcrq cl" },
{ f152, 3, 64, 0, "rcrq $0" },
{ f153, 3, 64, 1, "rcrq $1" },
{ f154, 3, 64, 3, "rcrq $3" },
{ f155, 3, 64, 63, "rcrq $63" },
{ f156, 3, 64, -1, "rcrq cl mem" },
{ f157, 3, 64, 0, "rcrq $0 mem" },
{ f158, 3, 64, 1, "rcrq $1 mem" },
{ f159, 3, 64, 3, "rcrq $3 mem" },
{ f160, 3, 64, 63, "rcrq $63 mem" },
{ f161, 4, 8, -1, "shlb cl" },
{ f162, 4, 8, 0, "shlb $0" },
{ f163, 4, 8, 1, "shlb $1" },
{ f164, 4, 8, 3, "shlb $3" },
{ f165, 4, 8, 7, "shlb $7" },
{ f166, 4, 8, -1, "shlb cl mem" },
{ f167, 4, 8, 0, "shlb $0 mem" },
{ f168, 4, 8, 1, "shlb $1 mem" },
{ f169, 4, 8, 3, "shlb $3 mem" },
{ f170, 4, 8, 7, "shlb $7 mem" },
{ f171, 4, 16, -1, "shlw cl" },
{ f172, 4, 16, 0, "shlw $0" },
{ f173, 4, 16, 1, "shlw $1" },
{ f174, 4, 16, 3, "shlw $3" },
{ f175, 4, 16, 15, "shlw $15" },
{ f176, 4, 16, -1, "shlw cl mem" },
{ f177, 4, 16, 0, "shlw $0 mem" },
{ f178, 4, 16, 1, "shlw $1 mem" },
{ f179, 4, 16, 3, "shlw $3 mem" },
{ f180, 4, 16, 15, "shlw $15 mem" },
{ f181, 4, 32, -1, "shll cl" },
{ f182, 4, 32, 0, "shll $0" },
{ f183, 4, 32, 1, "shll $1" },
{ f184, 4, 32, 3, "shll $3" },
{ f185, 4, 32, 31, "shll $31" },
{ f186, 4, 32, -1, "shll cl mem" },
{ f187, 4, 32, 0, "shll $0 mem" },
{ f188, 4, 32, 1, "shll $1 mem" },
{ f189, 4, 32, 3, "shll $3 mem" },
{ f190, 4, 32, 31, "shll $31 mem" },
{ f191, 4, 64, -1, "shlq cl" },
{ f192, 4, 64, 0, "shlq $0" },
{ f193, 4, 64, 1, "shlq $1" },
{ f194, 4, 64, 3, "shlq $3" },
{ f195, 4, 64, 63, "shlq $63" },
{ f196, 4, 64, -1, "shlq cl mem" },
{ f197, 4, 64, 0, "shlq $0 mem" },
{ f198, 4, 64, 1, "shlq $1 mem" },
{ f199, 4, 64, 3, "shlq $3 mem" },
{ f200, 4, 64, 63, "shlq $63 mem" },
{ f201, 5, 8, -1, "shrb cl" },
{ f202, 5, 8, 0, "shrb $0" },
{ f203, 5, 8, 1, "shrb $1" },
{ f204, 5, 8, 3, "shrb $3" },
{ f205, 5, 8, 7, "shrb $7" },
{ f206, 5, 8, -1, "shrb cl mem" },
{ f207, 5, 8, 0, "shrb $0 mem" },
{ f208, 5, 8, 1, "shrb $1 mem" },
{ f209, 5, 8, 3, "shrb $3 mem" },
{ f210, 5, 8, 7, "shrb $7 mem" },
{ f211, 5, 16, -1, "shrw cl" },
{ f212, 5, 16, 0, "shrw $0" },
{ f213, 5, 16, 1, "shrw $1" },
{ f214, 5, 16, 3, "shrw $3" },
{ f215, 5, 16, 15, "shrw $15" },
{ f216, 5, 16, -1, "shrw cl mem" },
{ f217, 5, 16, 0, "shrw $0 mem" },
{ f218, 5, 16, 1, "shrw $1 mem" },
{ f219, 5, 16, 3, "shrw $3 mem" },
{ f220, 5, 16, 15, "shrw $15 mem" },
{ f221, 5, 32, -1, "shrl cl" },
{ f222, 5, 32, 0, "shrl $0" },
{ f223, 5, 32, 1, "shrl $1" },
{ f224, 5, 32, 3, "shrl $3" },
{ f225, 5, 32, 31, "shrl $31" },
{ f226, 5, 32, -1, "shrl cl mem" },
{ f227, 5, 32, 0, "shrl $0 mem" },
{ f228, 5, 32, 1, "shrl $1 mem" },
{ f229, 5, 32, 3, "shrl $3 mem" },
{ f230, 5, 32, 31, "shrl $31 mem" },
{ f231, 5, 64, -1, "shrq cl" },
{ f232, 5, 64, 0, "shrq $0" },
{ f233, 5, 64, 1, "shrq $1" },
{ f234, 5, 64, 3, "shrq $3" },
{ f235, 5, 64, 63, "shrq $63" },
{ f236, 5, 64, -1, "shrq cl mem" },
{ f237, 5, 64, 0, "shrq $0 mem" },
{ f238, 5, 64, 1, "shrq $1 mem" },
{ f239, 5, 64, 3, "shrq $3 mem" },
{ f240, 5, 64, 63, "shrq $63 mem" },
{ f241, 6, 8, -1, "sarb cl" },
{ f242, 6, 8, 0, "sarb $0" },
{ f243, 6, 8, 1, "sarb $1" },
{ f244, 6, 8, 3, "sarb $3" },
{ f245, 6, 8, 7, "sarb $7" },
{ f246, 6, 8, -1, "sarb cl mem" },
{ f247, 6, 8, 0, "sarb $0 mem" },
{ f248, 6, 8, 1, "sarb $1 mem" },
{ f249, 6, 8, 3, "sarb $3 mem" },
{ f250, 6, 8, 7, "sarb $7 mem" },
{ f251, 6, 16, -1, "sarw cl" },
{ f252, 6, 16, 0, "sarw $0" },
{ f253, 6, 16, 1, "sarw $1" },
{ f254, 6, 16, 3, "sarw $3" },
{ f255, 6, 16, 15, "sarw $15" },
{ f256, 6, 16, -1, "sarw cl mem" },
{ f257, 6, 16, 0, "sarw $0 mem" },
{ f258, 6, 16, 1, "sarw $1 mem" },
{ f259, 6, 16, 3, "sarw $3 mem" },
{ f260, 6, 16, 15, "sarw $15 mem" },
{ f261, 6, 32, -1, "sarl cl" },
{ f262, 6, 32, 0, "sarl $0" },
{ f263, 6, 32, 1, "sarl $1" },
{ f264, 6, 32, 3, "sarl $3" },
{ f265, 6, 32, 31, "sarl $31" },
{ f266, 6, 32, -1, "sarl cl mem" },
{ f267, 6, 32, 0, "sarl $0 mem" },
{ f268, 6, 32, 1, "sarl $1 mem" },
{ f269, 6, 32, 3, "sarl $3 mem" },
{ f270, 6, 32, 31, "sarl $31 mem" },
{ f271, 6, 64, -1, "sarq cl" },
{ f272, 6, 64, 0, "sarq $0" },
{ f273, 6, 64, 1, "sarq $1" },
{ f274, 6, 64, 3, "sarq $3" },
{ f275, 6, 64, 63, "sarq $63" },
{ f276, 6, 64, -1, "sarq cl mem" },
{ f277, 6, 64, 0, "sarq $0 mem" },
{ f278, 6, 64, 1, "sarq $1 mem" },
{ f279, 6, 64, 3, "sarq $3 mem" },
{ f280, 6, 64, 63, "sarq $63 mem" }
};
static struct { void (*f)(U*, U, U, U*); const char *name; } bm[] = {
{ f281, "andn" },
{ f282, "blsr" },
{ f283, "blsi" },
{ f284, "blsmsk" },
{ f285, "bzhi" },
{ f286, "bextr" },
{ f287, "shlx" },
{ f288, "shrx" },
{ f289, "sarx" },
{ f290, "pdep" },
{ f291, "pext" },
{ f292, "rorx" },
{ f293, "mulx" },
{ f294, "andn mem" },
{ f295, "blsr mem" },
{ f296, "blsi mem" },
{ f297, "blsmsk mem" },
{ f298, "bzhi mem" },
{ f299, "bextr mem" },
{ f300, "shlx mem" },
{ f301, "shrx mem" },
{ f302, "sarx mem" },
{ f303, "pdep mem" },
{ f304, "pext mem" },
{ f305, "rorx mem" },
{ f306, "mulx mem" }
};
static const U vals[] = { 0, 1, (U) 0x80000000u, (U) -1, (U) 0x9234c6e5u, (U) 0x7fff80a5u, (U) 0x123456789abcdef1ull };
static void run(void) {
    for (unsigned i = 0; i < sizeof sh / sizeof *sh; i++)
        for (unsigned k = 0; k < sizeof vals / sizeof *vals; k++)
            for (int cf = 0; cf < 2; cf++)
                for (int ci = 0; ci < (sh[i].imm < 0 ? 12 : 1); ci++) {
                    static const int cs[12] = { 0, 1, 2, 7, 8, 9, 15, 16, 17, 31, 33, 63 };
                    int cnt = sh[i].imm < 0 ? cs[ci] : sh[i].imm, w = sh[i].w, n = cnt & (w == 64 ? 63 : 31);
                    U v = vals[k], fo; sh[i].f(&v, cs[ci], 0x202 | cf, &fo);
                    U mask = n == 0 ? 0x8c5 : sh[i].t < 4 ? 0x0c4 | 1 : 0xc4 | (n < w ? 1 : 0);
                    if (n == 1) mask |= 0x800;
                    ps(sh[i].name); ps(" "); px(cnt); ps(" "); px(v); ps(" "); px(fo & mask); ps("\n");
#ifdef FULL
                    ps("~ "); px(fo & 0x8c5); ps("\n");
#endif
                }
    for (unsigned i = 0; i < sizeof bm / sizeof *bm; i++)
        for (unsigned k = 0; k < sizeof vals / sizeof *vals; k++)
            for (unsigned q = 0; q < 7; q++) {
                static const U ctl[7] = { 0, 3, 0x0804, 0x2000, 0x1f1f, 31, 0xff05 };
                U v = vals[k], fo; bm[i].f(&v, ctl[q], 0x202, &fo);
                const char *s = bm[i].name; int fl = (s[0] == 'a') || (s[0] == 'b'); U fm = s[0] == 'b' && s[1] == 'e' ? 0x841 : 0x8c1;   /* bextr: SF is undefined */
                ps(s); ps(" "); px(v); ps(" "); px(fl ? fo & fm : 0); ps("\n");
            }
    for (unsigned k = 0; k < 2000; k++) { U r = poptest(k); if (k % 499 == 0) { ps("pop "); px(r); ps("\n"); } }
}
int main(void) { run(); return 0; }
