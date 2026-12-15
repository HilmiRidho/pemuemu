/* src/guest/x86_64/cpu/interp32.inc.h - the opcodes that exist only in 32-bit mode, or mean something else there. SPDX-License-Identifier: Apache-2.0
 * Everything else is shared with 64-bit mode in interp.inc.h. */
/* The local descriptor table (modify_ldt) and the descriptors the 32-bit mode knows. One LDT per process: threads share it (CLONE_VM), fork copies it, execve and a new 32-bit
 * process clear it (guest32_cpu_start). An entry keeps the fields of a struct user_desc; flags: bit 0 seg_32bit, 1..2 contents (0 data, 1 expand-down, 2 code, 3 conforming code),
 * 3 read_exec_only, 4 limit_in_pages, 5 seg_not_present, 6 useable, 7 lm; LDT32_USED marks an entry that was written (and not cleared). */
enum { LDT32_N = 8192, LDT32_USED = 0x80000000u };
typedef struct { u32 base, limit, flags; } Desc32;
static Desc32 g_ldt32[LDT32_N];
static int g_ldt32_alloc;                                   /* an entry was written: Linux has an LDT then (reading an empty one returns zeros), else 0 bytes */
static inline int sd_code(u32 f) { return ((f >> 1) & 3) >= 2; }
static inline int sd_readable(u32 f) { return !sd_code(f) || !(f & 8); }
static inline int sd_writable(u32 f) { return !sd_code(f) && !(f & 8); }
static inline u32 sd_limit(const Desc32 *d) { return (d->flags & 0x10) ? (d->limit << 12) | 0xfff : d->limit; }
/* bits 8..23 of the second descriptor dword (what lar returns): the access byte, then limit 19:16 | AVL | L | D/B | G. DPL is always 3 and S is set: user segments only */
static inline u32 sd_rights(const Desc32 *d) {
    u32 f = d->flags, type = ((f & 8) ? 0 : 2) | (((f >> 1) & 3) << 2) | 1;       /* the accessed bit is set, as Linux does */
    u32 acc = ((f & 0x20) ? 0 : 0x80) | 0x70 | type;
    u32 hi = ((d->limit >> 16) & 15) | ((f & 0x40) ? 0x10 : 0) | ((f & 0x80) ? 0x20 : 0) | ((f & 1) ? 0x40 : 0) | ((f & 0x10) ? 0x80 : 0);
    return acc << 8 | hi << 16;
}
/* the descriptor a selector names: the flat user selectors, the three set_thread_area entries (flags 0x51, as get_thread_area reports them) and the LDT. 0 = no such descriptor
 * (null selector, an LDT index that is empty or out of range, a GDT entry the process cannot see) */
static int seg_desc32(const CPU *c, u16 v, Desc32 *d) {
    unsigned e = v >> 3;
    if (v < 4) return 0;
    if (v & 4) {
        if (e >= LDT32_N || !(g_ldt32[e].flags & LDT32_USED)) return 0;
        *d = g_ldt32[e]; d->flags &= ~LDT32_USED; return 1;
    }
    if (v == 0x23) { d->base = 0; d->limit = 0xfffff; d->flags = 0x15; return 1; }          /* user code: 32-bit, execute / read, 4 KiB pages */
    if (v == 0x2b) { d->base = 0; d->limit = 0xfffff; d->flags = 0x11; return 1; }          /* user data */
    if (e >= 12 && e <= 14) { d->base = c->tls32[e - 12]; d->limit = 0xfffff; d->flags = 0x51; return 1; }
    return 0;
}
/* verr / verw (kind 0 / 1), lar / lsl (2 / 3) at CPL 3: 1 = the selector is acceptable (ZF = 1; *res is the result of lar / lsl), 0 = ZF = 0. DPL is 3 everywhere, so RPL
 * never denies access, and "not present" does not matter to any of the four. */
static int seg_check32(const CPU *c, u16 sel, int kind, u64 *res) {
    Desc32 d; if (!seg_desc32(c, sel, &d)) return 0;
    switch (kind) {
    case 0: return sd_readable(d.flags);                      /* (a segment that is not present passes too, as on the processor under Linux) */
    case 1: return sd_writable(d.flags);
    case 2: *res = sd_rights(&d); return 1;
    default: *res = sd_limit(&d); return 1;
    }
}
/* mov / pop into a segment register: a flat segment, a set_thread_area TLS entry or an LDT entry. Returns 1 for a selector that would raise #GP. Only fs and gs have a base
 * of their own: es / ds / ss stay flat, so an LDT segment for them has to be flat (base 0, 4 GiB) too, else it is refused. ss needs a writable data segment, the null selector is no
 * good for it, and a segment that is not present (#NP, SIGBUS on Linux) is reported as #GP. */
static int load_sreg32(CPU*c, int sr, u16 v) {
    u64 base = 0;
    if (v < 4) { if (sr == 2) return 1; }                     /* 0..3: the null selector */
    else {
        Desc32 d;
        if (!seg_desc32(c, v, &d) || (d.flags & 0x20)) return 1;
        if (sr == 2 ? !sd_writable(d.flags) : !sd_readable(d.flags)) return 1;
        if (sr >= 4) base = d.base;
        else if (d.base != 0 || sd_limit(&d) != 0xffffffffu) return 1;
    }
    c->sel[sr] = v;
    if (sr == 4) c->fs = base; else if (sr == 5) c->gs = base;   /* es / ss / ds stay flat */
    return 0;
}
/* modify_ldt(2) of an i386 guest. func 0: read the table (raw 8-byte descriptors, zero for an entry not in use), 1 / 0x11: write one entry from a struct user_desc
 * (1 is the old mode), 2: the default LDT (zeros). ud / buf are host pointers to the guest's memory. Returns the result or -errno. */
static void ldt32_encode(unsigned i, u32 out[2]) {
    const Desc32 *d = &g_ldt32[i];
    if (!(d->flags & LDT32_USED)) { out[0] = out[1] = 0; return; }
    out[0] = (d->limit & 0xffff) | (d->base << 16);
    out[1] = ((d->base >> 16) & 0xff) | (sd_rights(d) & 0x00ffff00u) | (d->limit & 0xf0000u) | (d->base & 0xff000000u);
}
static long ldt32_op(int func, u8 *buf, u32 count) {
    switch (func) {
    case 0: {
        if (!g_ldt32_alloc) return 0;                           /* no LDT yet: nothing to read */
        if (count > LDT32_N * 8) count = LDT32_N * 8;           /* as Linux: the whole count is returned, the entries that are not in use read as zeros */
        u32 done = 0;
        for (unsigned i = 0; done < count; i++) { u32 w[2]; ldt32_encode(i, w); u32 k = count - done < 8 ? count - done : 8; memcpy(buf + done, w, k); done += k; }
        return (long) count; }
    case 2: if (count > 128) count = 128; memset(buf, 0, count); return (long) count;
    case 1: case 0x11: {
        if (count != 16) return -EINVAL;
        u32 idx = *(u32u*) buf, base = *(u32u*) (buf + 4), lim = *(u32u*) (buf + 8), fl = *(u32u*) (buf + 12);
        int old = func == 1;
        if (idx >= LDT32_N) return -EINVAL;
        if (((fl >> 1) & 3) == 3 && (old || !(fl & 0x20))) return -EINVAL;      /* conforming code only as "not present", and not in the old mode */
        fl &= 0xff;
        int empty = base == 0 && lim == 0 && (old || fl == 0x28);                   /* LDT_empty: 32-bit 0, data, read-only, 0 limit, not present, not useable */
        g_ldt32_alloc = 1;
        if (empty) { memset(&g_ldt32[idx], 0, sizeof g_ldt32[idx]); return 0; }
        if (old) fl &= ~0x40u;                                                      /* the old mode has no "useable" bit */
        g_ldt32[idx].base = base; g_ldt32[idx].limit = lim & 0xfffff; g_ldt32[idx].flags = (fl & 0x7f) | LDT32_USED;
        return 0; }
    default: return -ENOSYS;
    }
}
/* pop es / ss / ds / fs / gs (sr = 0, 2..5), n = 4 or 2: the interpreter and the JIT (jh_popsr) share it. The selector is looked at before anything changes, so a #GP leaves the
 * stack as it was: returns 1 for it (the caller raises the fault: ESP still points at the selector, as on the processor), 0 when done. */
static int popsr32_try(CPU *c, int sr, int n) {
    u32 sp = (u32) c->r[RSP]; u16 v = (u16) mrd(sp, n);
    if (load_sreg32(c, sr, v)) return 1;
    c->r[RSP] = (u32)(sp + (u32) n); return 0;
}
/* iret / iretd (n = 4) and iretw (n = 2) at CPL 3: the interpreter and the JIT (jh_iret) share it. Returns 1 for a #GP (nothing was changed), 0 when done (rip is set). */
static int iret32_try(CPU *c, int n) {
    u32 sp = (u32) c->r[RSP];
    u64 nip = mrd(sp, n), cs = mrd((u32)(sp + (u32) n), n) & 0xffff, fl = mrd((u32)(sp + 2u * (u32) n), n);
    if (cs != 0x23 && cs != c->sel[1]) return 1;
    c->sel[1] = (u16) cs;
    c->r[RSP] = (u32)(sp + 3u * (u32) n);
    RF(c) = (fl & (CF_ | PF_ | AF_ | ZF_ | SF_ | DF_ | OF_)) | 0x202;           /* as iretq: the arithmetic flags and DF; IF stays set, IOPL / VM / TF are not ours */
    c->rip = n == 2 ? (nip & 0xffff) : (u32) nip; return 0;
}
/* far control transfers stay inside the flat user code segment: the only selector that is accepted is the one the process runs with (0x23). */
static inline int far_cs_ok(CPU *c, u16 sel) { return sel == 0x23 || sel == c->sel[1]; }
/* far call: cs, then the return address, both in slots of n bytes; rsp moves after both stores, so a fault leaves it alone */
static void far_push(CPU *c, u64 ret, int n) {
    u32 sp = (u32) c->r[RSP] - 2u * (u32) n;
    mwr((u32)(sp + (u32) n), c->sel[1], n); mwr(sp, ret, n);
    c->r[RSP] = sp;
}
/* string instructions with the 0x67 prefix in 32-bit mode: si / di / cx are 16 bits wide (movs 0, cmps 1, stos 2, lods 3, scas 4). seg: fs / gs override of the source. */
static void str_op16(CPU *c, int kind, int sz, int rep, int repne, u64 seg) {
#define W16(r_, v_) (c->r[r_] = (c->r[r_] & ~0xffffULL) | (u16)(v_))
    int dl = (RF(c) & DF_) ? -sz : sz, isrep = rep || repne;
    u32 cnt = isrep ? (u16) c->r[RCX] : 1;
    while (cnt) {
        u32 si = (u16) c->r[RSI], di = (u16) c->r[RDI];
        u32 sa = (u32)(si + seg);
        switch (kind) {
        case 0: mwr(di, mrd(sa, sz), sz); W16(RSI, si + dl); W16(RDI, di + dl); break;
        case 1: f_sub(c, mrd(sa, sz), mrd(di, sz), 0, sz); W16(RSI, si + dl); W16(RDI, di + dl); break;
        case 2: mwr(di, c->r[RAX], sz); W16(RDI, di + dl); break;
        case 3: setr(c, RAX, sz, 0, mrd(sa, sz)); W16(RSI, si + dl); break;
        default: f_sub(c, getr(c, RAX, sz, 0), mrd(di, sz), 0, sz); W16(RDI, di + dl);
        }
        cnt--; if (isrep) W16(RCX, c->r[RCX] - 1);
        if (isrep && (kind == 1 || kind == 4)) { int zf = !!(RF(c) & ZF_); if ((rep && !zf) || (repne && zf)) break; }
    }
#undef W16
}
/* 0 = not handled here (shared code), 1 = done, 2 = undefined instruction, 3 = done and rip is set */
static int step32_only(CPU*c, I*in, u8 op, int opsz) {
    const int n = opsz;                                       /* 4, or 2 with 0x66 */
    if (op >= 0x40 && op < 0x50) {                            /* inc / dec r32: CF is kept */
        int r = op & 7; u64 v = getr(c, r, n, 0), keep = RF(c) & CF_;
        u64 res = op < 0x48 ? f_add(c, v, 1, 0, n) : f_sub(c, v, 1, 0, n);
        RF(c) = (RF(c) & ~(u64)CF_) | keep; setr(c, r, n, 0, res); return 1;
    }
    if (n == 2) switch (op) {                                 /* 0x66 on a near ret / call / jmp: a 16-bit offset, and eip is cut to 16 bits when the branch is taken */
    case 0xC2: case 0xC3: {
        u32 rel = 0; if (op == 0xC2) { rel = *(u16u*) in->ip; in->ip += 2; }
        u64 ra = pop_n(c, 2); c->r[RSP] = (u32)(c->r[RSP] + rel); c->rip = ra & 0xffff; return 3; }
    case 0xE8: case 0xE9: {
        s32 rel = (s16) *(u16u*) in->ip; in->ip += 2; u64 nx = (u64) in->ip;
        if (op == 0xE8) push_n(c, nx & 0xffff, 2);
        c->rip = (nx + (u64)(s64) rel) & 0xffff; return 3; }
    default: break;
    }
    switch (op) {
    case 0x06: case 0x0E: case 0x16: case 0x1E: push_n(c, c->sel[op >> 3], n); return 1;     /* push es / cs / ss / ds */
    case 0x07: case 0x17: case 0x1F: {                        /* pop es / ss / ds */
        if (popsr32_try(c, op >> 3, n)) { gp_fault(c); return 3; } return 1; }
    case 0x27: case 0x2F: {                                   /* daa / das */
        u8 al = (u8) c->r[RAX], old = al; int cf = !!(RF(c) & CF_), af = !!(RF(c) & AF_), ncf = 0, naf = 0, sub = op == 0x2F;
        if ((al & 15) > 9 || af) { naf = 1; ncf = cf || (sub ? al < 6 : al > 0xf9); al = sub ? al - 6 : al + 6; }
        if (old > 0x99 || cf) { al = sub ? al - 0x60 : al + 0x60; ncf = 1; }
        setr(c, RAX, 1, 0, al); szp(c, al, 1); RF(c) &= ~(u64)(CF_ | AF_ | OF_); RF(c) |= (ncf ? CF_ : 0) | (naf ? AF_ : 0); return 1; }
    case 0x37: case 0x3F: {                                   /* aaa / aas */
        u16 ax = (u16) c->r[RAX]; int adj = (ax & 15) > 9 || (RF(c) & AF_);
        if (adj) ax = op == 0x37 ? ax + 0x106 : ax - 0x106;
        setr(c, RAX, 2, 0, ax & 0xff0f); RF(c) &= ~(u64)(CF_ | AF_); if (adj) RF(c) |= CF_ | AF_; return 1; }
    case 0xD4: { u8 b = *in->ip++; if (!b) { g_os->exception(c, EXCP_DE); return 3; }     /* aam */
        u8 al = (u8) c->r[RAX]; setr(c, RAX, 2, 0, (u16)((al / b) << 8 | (al % b))); szp(c, al % b, 1); return 1; }
    case 0xD5: { u8 b = *in->ip++; u16 ax = (u16) c->r[RAX]; u8 r = (u8)((ax & 0xff) + (ax >> 8) * b);   /* aad */
        setr(c, RAX, 2, 0, r); szp(c, r, 1); return 1; }
    case 0x60: {                                              /* pusha */
        u64 sp0 = c->r[RSP];
        for (int r = 0; r < 8; r++) push_n(c, r == RSP ? sp0 : c->r[r], n);
        return 1; }
    case 0x61:                                                /* popa: the saved esp is skipped */
        for (int r = 7; r >= 0; r--) { u64 v = pop_n(c, n); if (r != RSP) setr(c, r, n, 0, v); }
        return 1;
    case 0x62: {                                              /* bound r16|32, m16&16 | m32&32: #BR (SIGSEGV) when the register is outside [lower, upper] */
        M m; modrm(c, in, &m, 0); if (!m.ismem) return 2;
        s64 idx = sx(getr(c, m.reg, n, 0), n), lo = sx(mrd(m.ea, n), n), hi = sx(mrd((u32)(m.ea + (u32) n), n), n);
        if (idx < lo || idx > hi) { g_os->exception(c, EXCP_BR); return 3; }
        return 1; }
    case 0x63: {                                              /* arpl r/m16, r16: raise the RPL of the destination to the source's; ZF = adjusted */
        M m; modrm(c, in, &m, 0);
        u64 d = rdm(c, in, &m, 2), s = getr(c, m.reg, 2, 0);
        if ((d & 3) < (s & 3)) { wrm(c, in, &m, 2, (d & ~3ULL) | (s & 3)); RF(c) |= ZF_; } else RF(c) &= ~(u64) ZF_;
        return 1; }
    case 0xCE:                                                /* into: #OF is a trap, rip is already behind the instruction */
        if (!(RF(c) & OF_)) return 1;
        c->rip = (u64) in->ip; g_os->exception(c, EXCP_OF); return 3;
    case 0xD6: setr(c, RAX, 1, 0, (RF(c) & CF_) ? 0xff : 0); return 1;      /* salc (undocumented, valid in 32-bit mode) */
    case 0xC4: case 0xC5: {                                   /* les / lds r, m16:16|32 (a register modrm after C4 is a VEX prefix: BMI, handled by the shared code) */
        if (op == 0xC4 && (*in->ip >> 6) == 3) return 0;
        M m; modrm(c, in, &m, 0); if (!m.ismem) return 2;
        u64 off = mrd(m.ea, n); u16 sel = (u16) mrd((u32)(m.ea + (u32) n), 2);
        if (load_sreg32(c, op == 0xC4 ? 0 : 3, sel)) { gp_fault(c); return 3; }
        setr(c, m.reg, n, 0, off); return 1; }
    case 0x9A: case 0xEA: {                                   /* far call / jmp ptr16:16|32: only to the flat user code selector, anything else (0x33: 64-bit mode) is #GP */
        u64 off = n == 2 ? *(u16u*) in->ip : *(u32u*) in->ip; in->ip += n; u16 sel = *(u16u*) in->ip; in->ip += 2;
        if (!far_cs_ok(c, sel)) { gp_fault(c); return 3; }
        if (op == 0x9A) far_push(c, (u64) in->ip, n);
        c->rip = off; return 3; }
    case 0xCA: case 0xCB: {                                   /* retf (imm16): pops eip and cs; nothing changes when the selector is refused */
        u32 rel = 0; if (op == 0xCA) { rel = *(u16u*) in->ip; in->ip += 2; }
        u32 sp = (u32) c->r[RSP]; u64 nip = mrd(sp, n), cs = mrd((u32)(sp + (u32) n), n) & 0xffff;
        if (!far_cs_ok(c, (u16) cs)) { gp_fault(c); return 3; }
        c->sel[1] = (u16) cs; c->r[RSP] = (u32)(sp + 2u * (u32) n + rel); c->rip = n == 2 ? (nip & 0xffff) : (u32) nip; return 3; }
    case 0xFF: {                                              /* far call / jmp m16:16|32 (/3, /5); the other forms are the shared code's */
        int ext = (*in->ip >> 3) & 7;
        if (n == 2 && (ext == 2 || ext == 4)) {                   /* near call / jmp r/m16: the target is 16 bits (read first: the operand may be addressed through esp) */
            M m; modrm(c, in, &m, 0); u64 t = rdm(c, in, &m, 2) & 0xffff;
            if (ext == 2) push_n(c, (u64) in->ip & 0xffff, 2);
            c->rip = t; return 3;
        }
        if (ext != 3 && ext != 5) return 0;
        M m; modrm(c, in, &m, 0); if (!m.ismem) return 2;
        u64 off = mrd(m.ea, n); u16 sel = (u16) mrd((u32)(m.ea + (u32) n), 2);
        if (!far_cs_ok(c, sel)) { gp_fault(c); return 3; }
        if (ext == 3) far_push(c, (u64) in->ip, n);
        c->rip = n == 2 ? (off & 0xffff) : (u32) off; return 3; }
    case 0xCF: {                                              /* iret / iretd: Wine's i386 syscall dispatcher and context restore return to user code this way */
        /* User mode is always CPL 3 and the return is to CPL 3, so the processor pops only EIP, CS and EFLAGS (3 slots; ESP and SS only come with a change of
         * privilege).  Peek first: a #GP leaves the stack as it was.  CS must be the flat 32-bit user code selector; a far return into 64-bit code (0x33)
         * is a mode switch this interpreter does not make: #GP -> SIGSEGV instead of running 32-bit bytes as 64-bit. */
        if (iret32_try(c, n)) { gp_fault(c); return 3; }
        return 3; }
    case 0xCD:                                                /* int n: 0x80 is the i386 system call, 3 is the breakpoint (SIGTRAP), the other vectors are #GP at CPL 3 */
        if (*in->ip == 0x80) { in->ip++; c->rip = (u64) in->ip; g_os->syscall(c); return 3; }
        if (*in->ip == 0x03) { in->ip++; c->rip = (u64) in->ip; g_os->exception(c, EXCP_BP); return 3; }
        gp_fault(c); return 3;
    case 0xF1: c->rip = (u64) in->ip; g_os->exception(c, EXCP_BP); return 3;      /* int1 / icebp: #DB, which Linux delivers as SIGTRAP */
    default: return 0;
    }
}
