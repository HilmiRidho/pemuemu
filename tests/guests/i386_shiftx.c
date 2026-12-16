/* Generated cases: shifts / rotates / rcl / rcr with the count in cl or an immediate and the flags read afterwards, pop to [sp+disp], BMI1 / BMI2 with 32-bit operands.
 * A line without '~' holds only what the SDM defines and must match a native run; a '~' line holds all six flags and is compared between interpreter and JIT only. */
typedef unsigned long U;
static long sys3(long n, long a, long b, long c) { long r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory"); return r; }
static char ob[1 << 16]; static int on;
static void flush(void) { sys3(4, 1, (long) ob, on); on = 0; }
static void ps(const char *s) { while (*s) { if (on == sizeof ob) flush(); ob[on++] = *s++; } }
static void px(U v) { char t[9]; for (int i = 0; i < 8; i++) t[i] = "0123456789abcdef"[v >> (28 - 4 * i) & 15]; t[8] = 0; ps(t); }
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
    __asm__ volatile("push %[in]\n\tpopf\n\trorb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f32(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f33(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f34(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f35(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f36(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f37(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f38(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f39(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f40(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f41(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f42(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f43(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f44(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f45(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f46(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f47(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f48(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f49(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f50(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f51(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f52(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f53(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f54(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f55(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f56(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f57(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f58(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f59(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f60(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trorl $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f61(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f62(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f63(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f64(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f65(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f66(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f67(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f68(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f69(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f70(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f71(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f72(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f73(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f74(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f75(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f76(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f77(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f78(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f79(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f80(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trclw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f81(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f82(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f83(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f84(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f85(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f86(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f87(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f88(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f89(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f90(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcll $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f91(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f92(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f93(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f94(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f95(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f96(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f97(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f98(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f99(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f100(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f101(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f102(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f103(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f104(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f105(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f106(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f107(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f108(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f109(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f110(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f111(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f112(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f113(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f114(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f115(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f116(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f117(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f118(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f119(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f120(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\trcrl $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f121(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f122(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f123(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f124(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f125(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f126(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f127(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f128(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f129(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f130(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f131(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f132(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f133(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f134(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f135(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f136(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f137(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f138(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f139(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f140(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f141(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f142(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f143(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f144(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f145(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f146(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f147(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f148(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f149(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f150(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshll $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f151(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f152(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f153(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f154(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f155(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f156(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f157(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f158(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f159(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f160(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f161(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f162(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f163(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f164(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f165(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f166(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f167(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f168(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f169(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f170(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f171(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f172(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f173(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f174(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f175(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f176(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f177(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f178(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f179(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f180(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrl $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f181(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb %%cl, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f182(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $0, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f183(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $1, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f184(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $3, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f185(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $7, %%al\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f186(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f187(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f188(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f189(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f190(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarb $7, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f191(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw %%cl, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f192(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $0, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f193(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $1, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f194(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $3, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f195(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $15, %%ax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f196(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f197(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f198(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f199(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f200(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarw $15, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f201(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl %%cl, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f202(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $0, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f203(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $1, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f204(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $3, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f205(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $31, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f206(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl %%cl, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f207(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $0, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f208(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $1, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f209(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $3, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f210(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    mem = val;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarl $31, %[m]\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), [m]"+m"(mem) : "c"(cl), [in]"r"(fin) : "cc", "memory");
    val = mem;
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f211(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tandn %%eax, %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f212(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsr %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f213(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsi %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f214(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsmsk %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f215(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tbzhi %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f216(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tbextr %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f217(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlx %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f218(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrx %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f219(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarx %%ecx, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f220(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tpdep %%eax, %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f221(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tpext %%eax, %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f222(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorx $7, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f223(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tmulx %%eax, %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f224(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tandn (%[p]), %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f225(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsr (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f226(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsi (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f227(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tblsmsk (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f228(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tbzhi %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f229(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tbextr %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f230(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshlx %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f231(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tshrx %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f232(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tsarx %%ecx, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f233(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tpdep (%[p]), %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f234(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tpext (%[p]), %%ecx, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f235(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\trorx $7, (%[p]), %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f236(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\tmulx (%[p]), %%eax, %%eax\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f237(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\t.byte 0xc4,0xe3,0xfb,0xf0,0xc0,0x07\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static void f238(U *v, U cl, U fin, U *fo) {
    U val = *v, fl; static U mem;
    __asm__ volatile("push %[in]\n\tpopf\n\t.byte 0xc4,0xe2,0xf3,0xf7,0xc0\n\tpushf\n\tpop %[fl]" : [fl]"=&r"(fl), "+a"(val) : "c"(cl), [in]"r"(fin), "d"((U)0x9e3779b9), [p]"r"(&bmem) : "cc", "memory");
    *v = val; *fo = fl; }
__attribute__((noinline)) static U poptest(U a) {
    U r, r2;
    __asm__ volatile("push $0x1234\n\tpush $0x5678\n\tpush %[a]\n\tpop 4(%%esp)\n\tpop %[r2]\n\tpop %[r]" : [r]"=&r"(r), [r2]"=&r"(r2) : [a]"r"(a) : "memory");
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
{ f31, 1, 8, -1, "rorb cl" },
{ f32, 1, 8, 0, "rorb $0" },
{ f33, 1, 8, 1, "rorb $1" },
{ f34, 1, 8, 3, "rorb $3" },
{ f35, 1, 8, 7, "rorb $7" },
{ f36, 1, 8, -1, "rorb cl mem" },
{ f37, 1, 8, 0, "rorb $0 mem" },
{ f38, 1, 8, 1, "rorb $1 mem" },
{ f39, 1, 8, 3, "rorb $3 mem" },
{ f40, 1, 8, 7, "rorb $7 mem" },
{ f41, 1, 16, -1, "rorw cl" },
{ f42, 1, 16, 0, "rorw $0" },
{ f43, 1, 16, 1, "rorw $1" },
{ f44, 1, 16, 3, "rorw $3" },
{ f45, 1, 16, 15, "rorw $15" },
{ f46, 1, 16, -1, "rorw cl mem" },
{ f47, 1, 16, 0, "rorw $0 mem" },
{ f48, 1, 16, 1, "rorw $1 mem" },
{ f49, 1, 16, 3, "rorw $3 mem" },
{ f50, 1, 16, 15, "rorw $15 mem" },
{ f51, 1, 32, -1, "rorl cl" },
{ f52, 1, 32, 0, "rorl $0" },
{ f53, 1, 32, 1, "rorl $1" },
{ f54, 1, 32, 3, "rorl $3" },
{ f55, 1, 32, 31, "rorl $31" },
{ f56, 1, 32, -1, "rorl cl mem" },
{ f57, 1, 32, 0, "rorl $0 mem" },
{ f58, 1, 32, 1, "rorl $1 mem" },
{ f59, 1, 32, 3, "rorl $3 mem" },
{ f60, 1, 32, 31, "rorl $31 mem" },
{ f61, 2, 8, -1, "rclb cl" },
{ f62, 2, 8, 0, "rclb $0" },
{ f63, 2, 8, 1, "rclb $1" },
{ f64, 2, 8, 3, "rclb $3" },
{ f65, 2, 8, 7, "rclb $7" },
{ f66, 2, 8, -1, "rclb cl mem" },
{ f67, 2, 8, 0, "rclb $0 mem" },
{ f68, 2, 8, 1, "rclb $1 mem" },
{ f69, 2, 8, 3, "rclb $3 mem" },
{ f70, 2, 8, 7, "rclb $7 mem" },
{ f71, 2, 16, -1, "rclw cl" },
{ f72, 2, 16, 0, "rclw $0" },
{ f73, 2, 16, 1, "rclw $1" },
{ f74, 2, 16, 3, "rclw $3" },
{ f75, 2, 16, 15, "rclw $15" },
{ f76, 2, 16, -1, "rclw cl mem" },
{ f77, 2, 16, 0, "rclw $0 mem" },
{ f78, 2, 16, 1, "rclw $1 mem" },
{ f79, 2, 16, 3, "rclw $3 mem" },
{ f80, 2, 16, 15, "rclw $15 mem" },
{ f81, 2, 32, -1, "rcll cl" },
{ f82, 2, 32, 0, "rcll $0" },
{ f83, 2, 32, 1, "rcll $1" },
{ f84, 2, 32, 3, "rcll $3" },
{ f85, 2, 32, 31, "rcll $31" },
{ f86, 2, 32, -1, "rcll cl mem" },
{ f87, 2, 32, 0, "rcll $0 mem" },
{ f88, 2, 32, 1, "rcll $1 mem" },
{ f89, 2, 32, 3, "rcll $3 mem" },
{ f90, 2, 32, 31, "rcll $31 mem" },
{ f91, 3, 8, -1, "rcrb cl" },
{ f92, 3, 8, 0, "rcrb $0" },
{ f93, 3, 8, 1, "rcrb $1" },
{ f94, 3, 8, 3, "rcrb $3" },
{ f95, 3, 8, 7, "rcrb $7" },
{ f96, 3, 8, -1, "rcrb cl mem" },
{ f97, 3, 8, 0, "rcrb $0 mem" },
{ f98, 3, 8, 1, "rcrb $1 mem" },
{ f99, 3, 8, 3, "rcrb $3 mem" },
{ f100, 3, 8, 7, "rcrb $7 mem" },
{ f101, 3, 16, -1, "rcrw cl" },
{ f102, 3, 16, 0, "rcrw $0" },
{ f103, 3, 16, 1, "rcrw $1" },
{ f104, 3, 16, 3, "rcrw $3" },
{ f105, 3, 16, 15, "rcrw $15" },
{ f106, 3, 16, -1, "rcrw cl mem" },
{ f107, 3, 16, 0, "rcrw $0 mem" },
{ f108, 3, 16, 1, "rcrw $1 mem" },
{ f109, 3, 16, 3, "rcrw $3 mem" },
{ f110, 3, 16, 15, "rcrw $15 mem" },
{ f111, 3, 32, -1, "rcrl cl" },
{ f112, 3, 32, 0, "rcrl $0" },
{ f113, 3, 32, 1, "rcrl $1" },
{ f114, 3, 32, 3, "rcrl $3" },
{ f115, 3, 32, 31, "rcrl $31" },
{ f116, 3, 32, -1, "rcrl cl mem" },
{ f117, 3, 32, 0, "rcrl $0 mem" },
{ f118, 3, 32, 1, "rcrl $1 mem" },
{ f119, 3, 32, 3, "rcrl $3 mem" },
{ f120, 3, 32, 31, "rcrl $31 mem" },
{ f121, 4, 8, -1, "shlb cl" },
{ f122, 4, 8, 0, "shlb $0" },
{ f123, 4, 8, 1, "shlb $1" },
{ f124, 4, 8, 3, "shlb $3" },
{ f125, 4, 8, 7, "shlb $7" },
{ f126, 4, 8, -1, "shlb cl mem" },
{ f127, 4, 8, 0, "shlb $0 mem" },
{ f128, 4, 8, 1, "shlb $1 mem" },
{ f129, 4, 8, 3, "shlb $3 mem" },
{ f130, 4, 8, 7, "shlb $7 mem" },
{ f131, 4, 16, -1, "shlw cl" },
{ f132, 4, 16, 0, "shlw $0" },
{ f133, 4, 16, 1, "shlw $1" },
{ f134, 4, 16, 3, "shlw $3" },
{ f135, 4, 16, 15, "shlw $15" },
{ f136, 4, 16, -1, "shlw cl mem" },
{ f137, 4, 16, 0, "shlw $0 mem" },
{ f138, 4, 16, 1, "shlw $1 mem" },
{ f139, 4, 16, 3, "shlw $3 mem" },
{ f140, 4, 16, 15, "shlw $15 mem" },
{ f141, 4, 32, -1, "shll cl" },
{ f142, 4, 32, 0, "shll $0" },
{ f143, 4, 32, 1, "shll $1" },
{ f144, 4, 32, 3, "shll $3" },
{ f145, 4, 32, 31, "shll $31" },
{ f146, 4, 32, -1, "shll cl mem" },
{ f147, 4, 32, 0, "shll $0 mem" },
{ f148, 4, 32, 1, "shll $1 mem" },
{ f149, 4, 32, 3, "shll $3 mem" },
{ f150, 4, 32, 31, "shll $31 mem" },
{ f151, 5, 8, -1, "shrb cl" },
{ f152, 5, 8, 0, "shrb $0" },
{ f153, 5, 8, 1, "shrb $1" },
{ f154, 5, 8, 3, "shrb $3" },
{ f155, 5, 8, 7, "shrb $7" },
{ f156, 5, 8, -1, "shrb cl mem" },
{ f157, 5, 8, 0, "shrb $0 mem" },
{ f158, 5, 8, 1, "shrb $1 mem" },
{ f159, 5, 8, 3, "shrb $3 mem" },
{ f160, 5, 8, 7, "shrb $7 mem" },
{ f161, 5, 16, -1, "shrw cl" },
{ f162, 5, 16, 0, "shrw $0" },
{ f163, 5, 16, 1, "shrw $1" },
{ f164, 5, 16, 3, "shrw $3" },
{ f165, 5, 16, 15, "shrw $15" },
{ f166, 5, 16, -1, "shrw cl mem" },
{ f167, 5, 16, 0, "shrw $0 mem" },
{ f168, 5, 16, 1, "shrw $1 mem" },
{ f169, 5, 16, 3, "shrw $3 mem" },
{ f170, 5, 16, 15, "shrw $15 mem" },
{ f171, 5, 32, -1, "shrl cl" },
{ f172, 5, 32, 0, "shrl $0" },
{ f173, 5, 32, 1, "shrl $1" },
{ f174, 5, 32, 3, "shrl $3" },
{ f175, 5, 32, 31, "shrl $31" },
{ f176, 5, 32, -1, "shrl cl mem" },
{ f177, 5, 32, 0, "shrl $0 mem" },
{ f178, 5, 32, 1, "shrl $1 mem" },
{ f179, 5, 32, 3, "shrl $3 mem" },
{ f180, 5, 32, 31, "shrl $31 mem" },
{ f181, 6, 8, -1, "sarb cl" },
{ f182, 6, 8, 0, "sarb $0" },
{ f183, 6, 8, 1, "sarb $1" },
{ f184, 6, 8, 3, "sarb $3" },
{ f185, 6, 8, 7, "sarb $7" },
{ f186, 6, 8, -1, "sarb cl mem" },
{ f187, 6, 8, 0, "sarb $0 mem" },
{ f188, 6, 8, 1, "sarb $1 mem" },
{ f189, 6, 8, 3, "sarb $3 mem" },
{ f190, 6, 8, 7, "sarb $7 mem" },
{ f191, 6, 16, -1, "sarw cl" },
{ f192, 6, 16, 0, "sarw $0" },
{ f193, 6, 16, 1, "sarw $1" },
{ f194, 6, 16, 3, "sarw $3" },
{ f195, 6, 16, 15, "sarw $15" },
{ f196, 6, 16, -1, "sarw cl mem" },
{ f197, 6, 16, 0, "sarw $0 mem" },
{ f198, 6, 16, 1, "sarw $1 mem" },
{ f199, 6, 16, 3, "sarw $3 mem" },
{ f200, 6, 16, 15, "sarw $15 mem" },
{ f201, 6, 32, -1, "sarl cl" },
{ f202, 6, 32, 0, "sarl $0" },
{ f203, 6, 32, 1, "sarl $1" },
{ f204, 6, 32, 3, "sarl $3" },
{ f205, 6, 32, 31, "sarl $31" },
{ f206, 6, 32, -1, "sarl cl mem" },
{ f207, 6, 32, 0, "sarl $0 mem" },
{ f208, 6, 32, 1, "sarl $1 mem" },
{ f209, 6, 32, 3, "sarl $3 mem" },
{ f210, 6, 32, 31, "sarl $31 mem" }
};
static struct { void (*f)(U*, U, U, U*); const char *name; } bm[] = {
{ f211, "andn" },
{ f212, "blsr" },
{ f213, "blsi" },
{ f214, "blsmsk" },
{ f215, "bzhi" },
{ f216, "bextr" },
{ f217, "shlx" },
{ f218, "shrx" },
{ f219, "sarx" },
{ f220, "pdep" },
{ f221, "pext" },
{ f222, "rorx" },
{ f223, "mulx" },
{ f224, "andn mem" },
{ f225, "blsr mem" },
{ f226, "blsi mem" },
{ f227, "blsmsk mem" },
{ f228, "bzhi mem" },
{ f229, "bextr mem" },
{ f230, "shlx mem" },
{ f231, "shrx mem" },
{ f232, "sarx mem" },
{ f233, "pdep mem" },
{ f234, "pext mem" },
{ f235, "rorx mem" },
{ f236, "mulx mem" },
{ f237, "rorx W=1" },
{ f238, "shrx W=1" }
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
void _start(void) { run(); flush(); sys3(1, 0, 0, 0); }
