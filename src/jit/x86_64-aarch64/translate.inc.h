/* src/jit/x86_64-aarch64/translate.inc.h - JIT translation, dispatch, hooks. SPDX-License-Identifier: Apache-2.0 */
/* ------------------------------------------------------------ translation, dispatch, hooks */
static void jit_stw_locked(void) {                       /* flush the whole cache. jmu held, the caller is not active */
    JT *me = &t_jt;
    __atomic_store_n(&g_jstop, 1, __ATOMIC_SEQ_CST);
    for (JT *t = jreg; t; t = t->next) if (t != me) __atomic_or_fetch((u64*) t->pp, 1ULL, __ATOMIC_SEQ_CST);     /* bit 0: leave the cache (no signal has number 0) */
    for (JT *t = jreg; t; t = t->next) if (t != me) while (__atomic_load_n(&t->active, __ATOMIC_SEQ_CST)) sched_yield();
    jflush();
    __atomic_add_fetch(&g_jgen, 1, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_jstop, 0, __ATOMIC_SEQ_CST);
}
static void jit_flush_req(void) {
    pthread_mutex_lock(&jmu);
    if (__atomic_exchange_n(&g_jflush_req, 0, __ATOMIC_ACQ_REL)) jit_stw_locked();
    pthread_mutex_unlock(&jmu);
}

/* Flags at a block exit. A block used to assume the flags live at every exit and so wrote the lazy flag state before each one. Looking at the code
 * the exit leads to shows that they are usually dead: the first instruction that touches them overwrites them without reading them (the next cmp, test,
 * add, ...). Returns 1 only when that is certain: instructions are decoded from pages this block has already read (so no new page is touched and the
 * pages are in jpg, which flushes the cache when they change), and anything unknown, indirect or flag-reading counts as "live". */
static int jflags_dead(u64 ip, const JI *ji, int n) {
    for (int k = 0; k < 24; k++) {
        if ((ip & 0xfff) > 4096 - 16) return 0;
        int seen = 0;
        for (int i = 0; i < n; i++) if ((ji[i].ip >> 12) == (ip >> 12)) { seen = 1; break; }
        if (!seen) return 0;
        JI t;
        if (!jdecode(&t, ip)) return 0;
        if (t.fr) return 0;
        if (t.fw) return 1;
        if (t.op == JO_JMP) { ip = t.target; continue; }
        if (jop_ends(t.op) || t.op == JO_FBT || t.op == JO_SYSCALL) return 0;
        ip += t.len;
    }
    return 0;
}
/* Can the flags of an instruction of this kind be left in the host flags and be read by this jcc alone? (the same table jmapcc uses) */
static int jmap_ok(int kind, int x86cc) { int sv = fl.kind, cc; fl.kind = kind; int m = jmapcc(x86cc, &cc); fl.kind = sv; return m == 0; }

/* host register (bit 7: 64-bit) of the one operand of a test r, r / cmp r, 0 on a pinned register when the jcc behind it (x86 condition x86cc) is je / jne, else -1 */
static int jcb_reg(const JI *p, int x86cc) {
    if ((x86cc != 4 && x86cc != 5) || p->op != JO_ALU || p->sz < 4 || p->at != OT_REG || !p->nost) return -1;
    int r = j_preg(p, 0, p->sz);
    if (r < 0) return -1;
    if (p->t == 4 && p->bt == OT_REG && p->br == p->ar) return r | (p->sz == 8 ? 128 : 0);
    if (p->t == 7 && p->bt == OT_IMM && !(p->imm & szmask(p->sz))) return r | (p->sz == 8 ? 128 : 0);
    return -1;
}
static int jit_rwx_at(u64 pc) { pthread_mutex_lock(&jmu); int r = jit_is_rwx(pc); pthread_mutex_unlock(&jmu); return r; }
/* The head of a block from a writable + executable page: compare the guest bytes [pc, end) with what was translated, leave with c->patch = 2 when they differ.
 * The first word is a nop that jtranslate_one() later turns into "b newer block". Only x0-x2 are used and no host flag is touched. */
static void jx_check(u64 pc, u64 end) {
    u32 *bad[JMAXI * 2 + 2]; int nb = 0;
    E(0xD503201Fu);                                            /* nop */
    a_movia(0, pc);
    for (u64 p = pc; p < end; ) {
        u64 left = end - p, v = 0;
        int sz = left >= 8 ? 8 : left >= 4 ? 4 : left >= 2 ? 2 : 1;
        memcpy(&v, (const void*) p, (size_t) sz);
        a_ldst_s(sz == 8 ? 3 : sz == 4 ? 2 : sz == 2 ? 1 : 0, 1, 1, 0, 0);       /* ldur(b|h) w1 / x1, [x0] */
        a_movi(2, v);
        a_logsh(2, 1, 1, 2, 0, 0);                             /* eor x1, x1, x2 */
        bad[nb++] = a_cbz_fwd(1, 1);
        p += (u64) sz;
        if (p < end) a_addi(0, 0, 0, (u32) sz, 0);
    }
    u32 *ok = a_b_fwd();
    for (int i = 0; i < nb; i++) jpatch19(bad[i]);
    a_movi(0, 2); c_st(0, OFF_PATCH); a_movi(0, pc); c_st(0, OFF_RIP); a_b(jepi);
    jpatch26(ok);
}
static void jtranslate_one(u64 pc, int redo) {             /* the caller is not active; the block is found with jfind() afterwards. redo: replace a stale block */
    JI ji[JMAXI]; int n; u64 ip;
    int chk = (g_jopt & JOPT_RWX) && jit_rwx_at(pc);
again:;
    n = 0; ip = pc;
    int nheavy = 0;                                       /* inline x87 instructions (hundreds of words each), see JX87_MAX */
    int sb = !chk && (g_jopt & JOPT_SB), rsb = !chk && (g_jopt & JOPT_RSB);
    while (n < JMAXI) {                                   /* decoding reads guest code but touches no JIT state: a fault here is the guest's fault, and no lock is held */
        JI *j = &ji[n];
        if (!jdecode(j, ip)) { memset(j, 0, sizeof *j); j->ip = ip; j->op = JO_FBT; j->fr = j->fw = 1; n++; break; }
        n++;
        if (chk) { }                                       /* the code an exit leads to may change: flags are live at every exit */
        else if (j->op == JO_JCC) { j->dt = (u8) jflags_dead(j->target, ji, n); j->dn = (u8) jflags_dead(j->ip + j->len, ji, n); }
        else if (j->op == JO_JMP) j->dt = (u8) jflags_dead(j->target, ji, n);
        /* Superblock: keep translating along the likely path. Only addresses on pages this block already reads are followed, so that
         * decoding never touches a page the guest has not reached yet (it could be unmapped: the fault belongs to the guest, later). */
        if (j->op == JO_JMP && sb && n < JMAXI && (j->target & 0xfff) <= 4096 - 16) {
            int ok = 0;
            for (int k = 0; k < n; k++) { if (ji[k].ip == j->target) { ok = 0; break; } if ((ji[k].ip >> 12) == (j->target >> 12)) ok = 1; }
            if (ok) { j->op = JO_NOP; j->cnt = j->target <= j->ip; ip = j->target; continue; }
        }
        if (j->op == JO_JCC && sb && n < JMAXI && j->target > j->ip) { j->cnt = 1; ip = j->ip + j->len; continue; }       /* forward: assume not taken */
        if ((j->op == JO_CALL || j->op == JO_CALLI) && rsb && n < JMAXI) {                                                /* the callee returns here through the return stack buffer */
#ifdef PEMU_JIT_ABI_FLAGS
            j->fw = 1;
#else
            j->fr = 1;
#endif
            j->cnt = 1; ip = j->ip + j->len; continue;
        }
        ip += j->len;
        if (jterm(j)) break;
        if (((j->op == JO_HCI && j->fx >= 7) || (j->op == JO_SSEN && j->t == SN_VGF && j->sz)) && ++nheavy >= JX87_MAX) break;      /* the block stays within JBLOCK_MAX words */
    }
    u64 endip = ip;
    if (!chk && n && !jterm(&ji[n - 1])) ji[n - 1].dn = (u8) jflags_dead(endip, ji, n);       /* the block ends by falling through */
    u64 jc_pg[JC_NPG], jc_ph[JC_NPG]; int jc_np = g_jpers && !chk ? jc_pages(ji, n, jc_pg, jc_ph) : 0;      /* the guest code this block is made from (persistent cache) */
    pthread_mutex_lock(&jmu);
    if (!redo && jfind(pc)) { pthread_mutex_unlock(&jmu); return; }       /* another thread was faster */
    if (!chk && (g_jopt & JOPT_RWX))                             /* the block reaches into a writable + executable page, or the page became one meanwhile */
        for (int i = 0; i < n; i++)
            if (jit_is_rwx(ji[i].ip) || (ji[i].len && jit_is_rwx(ji[i].ip + ji[i].len - 1))) { pthread_mutex_unlock(&jmu); chk = 1; goto again; }
    if ((u64)(jlim - jcur) < 2 * JBLOCK_MAX || jmapn + 4 * JMAXI > JMAP_CAP || jhn * 2 > (1u << JH_BITS) || jpgn > (1u << JPG_BITS) / 2) jit_stw_locked();   /* jpg: open addressing with no other exit, a full table would loop in jpg_add */
    for (int i = 0; i < n; i++)
        if (ji[i].op == JO_FB || ji[i].op == JO_FBT) {                  /* not translated: runs in the interpreter (once per opcode variant in the log) */
            if ((ji[i].ip & 0xfff) > 4096 - 16) continue;      /* page-end instructions are not counted (they were interpreted one by one before too) */
            u8 qb_[16]; const u8 *q_ = jbytes(ji[i].ip, qb_); char nm_[40]; if (jfb_bydesign(q_)) continue;
            jfb_keyname(jfb_key(q_), nm_);
            PEMU_NEG("jit-fallback", jfb_key(q_), "rip=%#llx instruction [%s] is not translated, runs in the interpreter: %02x %02x %02x %02x %02x %02x",
                     (unsigned long long) ji[i].ip, nm_, q_[0], q_[1], q_[2], q_[3], q_[4], q_[5]);
        }
    if (g_jstats)
        for (int i = 0; i < n; i++)
            if (ji[i].op == JO_FB || ji[i].op == JO_FBT) {
                if ((ji[i].ip & 0xfff) <= 4096 - 16) { u8 qb_[16]; const u8 *q_ = jbytes(ji[i].ip, qb_); jfbh[jfb_idx(q_)]++; jfbv[jfb_key(q_)]++; JST3(jfb3, ji[i].ip); JSTV(jfbx, q_); jst_fb++; }
            }
    for (int i = 0; i < n; i++) {                                 /* pages that now hold translated code */
        jpg_add(ji[i].ip >> 12);
        if (ji[i].len) jpg_add((ji[i].ip + ji[i].len - 1) >> 12);
    }
    /* flag liveness, backwards. Flags are assumed live when the block ends. With -DPEMU_JIT_ABI_FLAGS they are assumed dead
     * across call/ret (the SysV ABI does not preserve them): faster, but wrong for assembly that returns a result in the flags. */
#ifdef PEMU_JIT_ABI_FLAGS
    int live = (ji[n - 1].op == JO_CALL || ji[n - 1].op == JO_RET || ji[n - 1].op == JO_CALLI) ? 0 : 1;
#else
    int live = 1;
#endif
    if (ji[n - 1].op == JO_JMP) live = !ji[n - 1].dt;                 /* the exits of the last instruction: dead when the code they lead to overwrites the flags first */
    else if (!jterm(&ji[n - 1])) live = !ji[n - 1].dn;
    for (int i = n - 1; i >= 0; i--) {
        ji[i].lva = (u8) live;
        if (ji[i].fr) live = 1; else if (ji[i].fw) live = 0;
        ji[i].lvb = (u8) live;
    }
    for (int i = 0; i + 1 < n; i++) {                                 /* a flag producer read only by the jcc right after it, whose exits all find the flags dead */
        JI *c = &ji[i + 1];
        if (c->op != JO_JCC || !(g_jopt & JOPT_FUSE)) continue;
        int freeexit = c->cnt ? (!c->lva && c->dt) : (c->dt && c->dn);
        if (ji[i].op == JO_PTEST && c->t >= 2 && c->t <= 5) {            /* ptest + b / ae / e / ne, the flags dead afterwards: the host flags are set from the two 64-bit tests, no helper call */
            if (freeexit) { ji[i].fuse = 3; ji[i].fn = c->t; }
            continue;
        }
        int kind = jfuse_form(&ji[i]);
        if (kind < 0 || !jmap_ok(kind, c->t)) continue;
        if (freeexit) {
            ji[i].fuse = 1;
            int cbr = jcb_reg(&ji[i], c->t);                              /* test r, r / cmp r, 0 + je / jne: cbz / cbnz */
            if (cbr >= 0) { ji[i].cb = 1; c->cb = 1; c->cbr = (u8) cbr; }
        }
        else if (ji[i].sz >= 4) ji[i].fuse = 2;                       /* the exits that may read the flags rebuild them (fl_mat) */
        if (ji[i].fuse == 1 && ji[i].sz < 4 && c->t >= 2 && c->t <= 7) ji[i].fn = 1;      /* b, ae, e, ne, be, a: Z and C only */
    }
    if (!g_jmt && pin(RSP) >= 0)                            /* consecutive push / pop of pinned registers (function prologues and epilogues): one stp / ldp for two */
        for (int i = 0; i + 1 < n; i++) {
            JI *a = &ji[i], *b = &ji[i + 1];
            if (a->op != b->op || (a->op != JO_PUSH && a->op != JO_POP) || a->at != OT_REG || b->at != OT_REG) continue;
            int ra = j_preg(a, 0, a->sz), rb2 = j_preg(b, 0, b->sz);            /* sz: the stack slot, 8 or (i386) 4 */
            if (ra < 0 || rb2 < 0 || a->ar == RSP || b->ar == RSP) continue;
            if (a->op == JO_POP && ra == rb2) continue;                        /* ldp with the same destination twice is unpredictable */
            a->pr = 1; b->pr = 2; i++;
        }
    if (g_jc_verify) jcur += jc_jitter();
    u32 *start = jcur;
    jt_start = start; jt_pc = pc; jnrel = 0; jpers_bad = 0;
    u32 jc_k0 = jmapn;
    memset(&fl, 0, sizeof fl);
    int ended = 0; jnstub = 0;
    u64 codeend = ji[n - 1].ip + ji[n - 1].len;
    if (chk && codeend > pc) {                                   /* a fault while reading the bytes is reported at pc */
        u32 k = jmapn; jm_off[k] = (u32)((u8*) jcur - (u8*) jbase); jm_pc[k] = pc;
        __atomic_store_n(&jmapn, k + 1, __ATOMIC_RELEASE);
        jx_check(pc, codeend);
    }
    for (int i = 0; i < n && !ended; i++) {
        u32 k = jmapn; jm_off[k] = (u32)((u8*) jcur - (u8*) jbase); jm_pc[k] = ji[i].ip;
        __atomic_store_n(&jmapn, k + 1, __ATOMIC_RELEASE);          /* the entry is complete before the fault handler of another thread can see it */
        ended = jemit(&ji[i]);
    }
    if (!ended) { fl_flush(ji[n - 1].lva); jx_direct(ji[n - 1].ip, endip); }
    jstubs_emit();
    if (g_jpers && !chk) {                                        /* persistent cache: keep this block, or (verify mode) compare it with the stored one */
        if (jc_vr) jc_verify(jc_vr, start, jc_k0);
        else if (!jpers_bad && jc_np > 0) jc_record(pc, start, jc_k0, jc_pg, jc_ph, jc_np);
    }
    jst_blocks++; jst_ins += (unsigned) n; jst_words += (unsigned long long)(jcur - start);
    j_sync_icache(start, jcur);
    jt_start = NULL; jt_pc = 0;
    u32 *old = redo ? jfind(pc) : NULL;                           /* (looked up after a possible flush above) */
    if (old) {                                                    /* branches, the inline caches and the return stack still reach the old head: send them on */
        if (*old == 0xD503201Fu) { *old = 0x14000000u | ((u32)(start - old) & 0x3ffffff); j_sync_icache(old, old + 1); }
        jreplace(pc, start);
    } else jins(pc, start);                                       /* published: other threads may run it from now on */
    pthread_mutex_unlock(&jmu);
    if (jc_wreq) jcache_flush();
}
/* The persistent cache first: a block stored by an earlier run (same guest bytes at the same address) is copied instead of translated. */
static void jtranslate(u64 pc) {
    u64 t0 = g_jstats ? jc_ns() : 0;
    int hit = g_jpers && !jit_rwx_at(pc) && !jit_rwx_at(pc + JMAXI * 15) && jcache_try(pc);      /* stored blocks carry no byte check */
    if (!hit) jtranslate_one(pc, 0);
    jc_vr = NULL;
    if (g_jstats) __atomic_fetch_add(hit ? &jst_lns : &jst_tns, jc_ns() - t0, __ATOMIC_RELAXED);
}

#define JSTOP 0x1000ULL
#ifdef PEMU_JIT_EMBED
static __thread u64 jemb_stack[8192];
#endif
static void jit_enter(CPU *c, u32 *code) {
    JT *t = &t_jt;
#ifdef PEMU_JIT_EMBED
    u64 x[32] = {0};
    x[0] = (u64) c; x[1] = (u64) code; x[2] = (u64)(void*) t->pp; x[3] = (u64) t->ic; x[30] = JSTOP; x[31] = (u64)(jemb_stack + 8192);
    embed_run(x, (u64) jenter, JSTOP);
#else
    ((void (*)(CPU*, u32*, volatile u64*, JEnt*)) (void*) jenter)(c, code, t->pp, t->ic);
#endif
}

/* A thread that has seen a flush starts again with an empty inline cache and no pending chain patch. */
static void jit_rsb_clear(CPU *c) { c->rsbi = 0; for (int i = 0; i < RSB_N; i++) { c->rsb[i][0] = ~0ULL; c->rsb[i][1] = 0; } }
static void jit_resync(JT *t, CPU *c) {
    memset(t->ic, 0, sizeof(JEnt) << JIC_BITS);
    c->patch = 0; jit_rsb_clear(c);
    t->gen = g_jgen;
#ifndef PEMU_JIT_EMBED
    __asm__ volatile("isb" ::: "memory");
#endif
}
static inline void jreg_enter(JT *t, CPU *c) {
    for (;;) {
        __atomic_store_n(&t->active, 1, __ATOMIC_SEQ_CST);
        if (!__atomic_load_n(&g_jstop, __ATOMIC_SEQ_CST)) break;
        __atomic_store_n(&t->active, 0, __ATOMIC_SEQ_CST);      /* a flush is running: wait for it */
        pthread_mutex_lock(&jmu); pthread_mutex_unlock(&jmu);
    }
    if (__builtin_expect(t->gen != __atomic_load_n(&g_jgen, __ATOMIC_ACQUIRE), 0)) jit_resync(t, c);
}
static inline void jreg_leave(JT *t) { __atomic_store_n(&t->active, 0, __ATOMIC_SEQ_CST); }

static void jit_dispatch(CPU *c) {
    JT *t = &t_jt;
    for (;;) {
        if (__builtin_expect(__atomic_load_n(&g_jflush_req, __ATOMIC_ACQUIRE), 0)) jit_flush_req();
        u64 pc = c->rip;
        if (c->patch == 3) {                                  /* a block ended at syscall: outside the cache, so a blocking call never holds up a flush */
            c->patch = 0;
            c->rip = pc + 2; c->r[RCX] = c->rip; c->r[11] = RF(c); g_os->syscall(c); return;
        }
        if (c->patch == 2) {                                  /* a block found its guest bytes changed (self-modifying code): translate it again */
            c->patch = 0;
            jtranslate_one(pc, 1);
            continue;
        }
        if (c->patch == 1) {                                  /* the block ended with an instruction the translator does not handle: interpret it here */
            c->patch = 0;
            if (__builtin_expect(g_jstats, 0)) if ((pc & 0xfff) <= 4096 - 16) { u8 qb_[16]; const u8 *q_ = jbytes(pc, qb_); jdyn[jfb_idx(q_)]++; jdynv[jfb_key(q_)]++; JST3(jdyn3, pc); JSTV(jdynx, q_); jst_dyn++; }
            if (!c->m32 && ((const u8*) pc)[0] == 0x0F && ((const u8*) pc)[1] == 0x05) {   /* syscall: what step() does for it, without decoding the instruction again */
                c->rip = pc + 2; c->r[RCX] = c->rip; c->r[11] = RF(c); g_os->syscall(c); return;
            }
            if (c->m32) step32(c); else step(c);
            return;
        }
        jreg_enter(t, c);
        u32 *code = jfind(pc);
        if (!code) {
            jreg_leave(t);
            if (!(g_jopt & JOPT_RWX) && jit_rwx_at(pc)) { c->patch = 0; if (c->m32) step32(c); else step(c); return; }     /* interpret: see header comment */
            jtranslate(pc);
            continue;
        }
        if (c->patch) {                                       /* chain: turn the exit's b (or bl, bit 0) into a branch to the new code */
            u64 pv = c->patch; u32 *site = (u32*)(pv & ~3ULL);
            *site = ((pv & 1) ? 0x94000000u : 0x14000000u) | ((u32)(code - site) & 0x3ffffff);
            j_sync_icache(site, site + 1); c->patch = 0; jst_chain++;
        }
        t->ic[icidx(pc)].pc = pc; t->ic[icidx(pc)].code = code;
        if (__builtin_expect(!c->jcpt, 0)) jh_cpt_build(c);   /* j_cpuid()'s table */
        if (__builtin_expect(!c->jcrct, 0)) jh_crc_build(c);  /* j_crc32c_sw()'s table */
        jit_enter(c, code);
        jreg_leave(t);
        if (c->patch == 3 && !__atomic_load_n(PENDP(), __ATOMIC_RELAXED)) continue;      /* syscall now; with a pending signal the run loop handles that first */
        return;
    }
}

static u64 jit_pc2rip(void *u) {
    u64 pc;
#ifdef PEMU_JIT_EMBED
    (void) u; pc = embed_pc(); embed_clear();
#else
    pc = (u64) ((ucontext_t*) u)->uc_mcontext.pc;
#endif
    if (!pc || !jbase || pc < (u64) jbase || pc >= (u64) jcur) return 0;
    u32 off = (u32)(pc - (u64) jbase), lo = 0, hi = __atomic_load_n(&jmapn, __ATOMIC_ACQUIRE);
    if (!hi) return 0;
    while (hi - lo > 1) { u32 mid = (lo + hi) / 2; if (jm_off[mid] <= off) lo = mid; else hi = mid; }
    return jm_off[lo] <= off ? jm_pc[lo] : 0;
}
/* the FPSIMD record of the signal frame: __reserved holds { u32 magic, u32 size } records; FPSIMD_MAGIC is followed by fpsr, fpcr, vregs[32] */
static const u8 *jit_sig_vregs(void *u) {
#ifdef PEMU_JIT_EMBED
    (void) u; return (const u8*) embed_v();
#elif defined(__aarch64__)
    const u8 *p = (const u8*) ((ucontext_t*) u)->uc_mcontext.__reserved, *end = p + 4096;
    while (p + 8 <= end) {
        u32 magic = *(const u32*) p, size = *(const u32*) (p + 4);
        if (magic == 0x46508001u) return p + 16;
        if (!magic || size < 8 || size > (u32)(end - p)) break;
        p += size;
    }
    return NULL;
#else
    (void) u; return NULL;
#endif
}
static void jit_fault(void *u, CPU *c) {                          /* fault in translated code: guest rip and the pinned registers come from the signal context */
    u64 regs[16], r;
    for (int i = 0; i < 16; i++) {
        int h = jpin_map[i];
        if (h < 0) continue;
#ifdef PEMU_JIT_EMBED
        regs[i] = embed_x(h);
#else
        regs[i] = ((ucontext_t*) u)->uc_mcontext.regs[h];
#endif
    }
    u8 xmm[16][16]; const u8 *vr = jxmm_n ? jit_sig_vregs(u) : NULL;
    if (vr) memcpy(xmm, vr + 16 * 16, sizeof xmm);                 /* v16..v31 */
    r = jit_pc2rip(u);                                            /* (the embedded interpreter's state is cleared here) */
    if (!r) return;
    c->rip = r;
    for (int i = 0; i < 16; i++) if (jpin_map[i] >= 0) c->r[i] = regs[i];
    if (vr) memcpy(c->x, xmm, 16u * (size_t) jxmm_n);
}
static void jit_region_abort(void) { __atomic_store_n(&t_jt.active, 0, __ATOMIC_SEQ_CST); }      /* after a fault longjmp'ed out of the cache */

/* Changes of the guest's address space, reported by the OS layer (which decodes its own system calls: guest/x86_64/linux/jit_hooks.inc.h).
 * The JIT knows no system call numbers; it only needs to know which pages may hold translated code.  prot: JMEM_W / JMEM_X of the new protection;
 * "fixed" = the new mapping may replace pages that are already mapped.  Only calls that succeeded are reported (except jit_mem_epoch, which is
 * called for every mapping call, successful or not). */
static void jit_mem_epoch(void) {
    if (g_jpers) __atomic_add_fetch(&g_jc_epoch, 1, __ATOMIC_RELEASE);       /* the persistent cache's page hashes are remembered only until the next mapping call */
}
/* Wine maps and re-protects memory all the time (reservations, heaps, stacks, image sections); almost none of it holds translated code.
 * Each function decides without the lock whether the call can matter at all: jmu is also held by every thread that translates a block. */
static void jit_mem_mapped(u64 hint, u64 len, int prot, int fixed, u64 at) {          /* mmap that returned `at` */
    int wx = (prot & JMEM_X) && (prot & JMEM_W);
    if (!wx && !(fixed && jit_range_may_hold_code(hint, len))) return;
    pthread_mutex_lock(&jmu);                                     /* jpg / jrwx are shared with the translators */
    if (wx) jit_note_rwx(at, len);
    if (fixed && jit_has_code(hint, len)) __atomic_store_n(&g_jflush_req, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&jmu);
}
static void jit_mem_protected(u64 addr, u64 len, int prot) {                            /* mprotect that succeeded */
    int wx = (prot & JMEM_X) && (prot & JMEM_W);
    if (!wx && !jit_range_may_hold_code(addr, len)) return;
    pthread_mutex_lock(&jmu);
    if (wx) jit_note_rwx(addr, len);                              /* writable and executable: blocks from here check their bytes */
    else if (!(prot & JMEM_X) && jit_has_code(addr, len)) __atomic_store_n(&g_jflush_req, 1, __ATOMIC_RELEASE);   /* code pages stop being executable: leave them */
    /* r-x over pages that were translated as r-x changes nothing: the code cannot have been written in between (that needs a write
     * permission, and giving that up again is the call above), so the translations stay valid. Wine and V8 do this all the time. */
    pthread_mutex_unlock(&jmu);
}
static void jit_mem_unmapped(u64 addr, u64 len) {                                      /* munmap, or the old range of an mremap, that succeeded */
    if (!jit_range_may_hold_code(addr, len)) return;
    pthread_mutex_lock(&jmu);
    if (jit_has_code(addr, len)) __atomic_store_n(&g_jflush_req, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&jmu);
}
#ifdef PEMU_JIT_PROF
static void jit_prof_report(void);
#endif
static void jit_report(void) {
    jcache_flush();                                               /* the blocks translated by this process go to the persistent cache */
#ifdef PEMU_JIT_PROF
    jit_prof_report();
#endif
    if (!g_jstats) return;
    g_jstats = 0;
    { const char *sp_ = getenv("PEMU_JIT_STATS");          /* PEMU_JIT_STATS=/some/path: one file per process, <path>.<pid> (the stderr of Wine's processes is usually lost) */
      if (sp_ && sp_[0] == '/') { char fn_[600]; snprintf(fn_, sizeof fn_, "%s.%d", sp_, (int) host_getpid()); if (!freopen(fn_, "a", stderr)) return; setvbuf(stderr, NULL, _IONBF, 0); } }
    fprintf(stderr, "pemu jit: %llu blocks, %llu guest instructions translated (%.1f AArch64 instructions each), %llu chained exits, %llu cache flushes\n",
            jst_blocks, jst_ins, jst_ins ? (double) jst_words / (double) jst_ins : 0.0, jst_chain, jst_flush);
    fprintf(stderr, "pemu jit: %llu flag producers fused with their jcc, %llu jcc exits that skip the flag spill (flags dead there)\n", jst_fused, jst_xdead);
    fprintf(stderr, "pemu jit: %llu guest accesses with ldar/ldapr/stlr\n", jst_acq);
    if (g_jpers) fprintf(stderr, "pemu jit cache: %llu blocks loaded (%.2f ms), %llu translated (%.2f ms), %llu not in the file, %llu recorded (%llu bytes written), verify: %llu equal, %llu MISMATCH\n",
                         jst_cload, (double) jst_lns / 1e6, jst_blocks, (double) jst_tns / 1e6, jst_cmiss, jst_crec, jst_cbytes, jst_cverok, jst_cbad);
    fprintf(stderr, "pemu jit: %u translated instructions fall back to the interpreter; opcodes by number of sites:", jst_fb);
    for (int k = 0; k < 8; k++) {
        int b = -1; for (int i = 0; i < 512; i++) if (jfbh[i] && (b < 0 || jfbh[i] > jfbh[b])) b = i;
        if (b < 0) break;
        fprintf(stderr, " %s%02x x%u", b >= 256 ? "0f " : "", b & 255, jfbh[b]); jfbh[b] = 0;
    }
    fprintf(stderr, "\n");
    fprintf(stderr, "pemu jit: %llu interpreter fallbacks executed; most executed opcodes (count):", jst_dyn);
    for (int k = 0; k < 12; k++) {
        int b = -1; for (int i = 0; i < 512; i++) if (jdyn[i] && (b < 0 || jdyn[i] > jdyn[b])) b = i;
        if (b < 0) break;
        fprintf(stderr, " %s%02x x%llu", b >= 256 ? "0f " : "", b & 255, jdyn[b]); jdyn[b] = 0;
    }
    fprintf(stderr, "\n");
    { unsigned long long tot = 0; for (int i = 0; i < (1 << 14); i++) tot += jst_hci[i];
      fprintf(stderr, "pemu jit: %llu SSE/MMX/x87 instructions run through a C helper (JO_HCI); most executed [66 f3 f2 bits, class 0=0F 1=0F38 2=0F3A 3=x87 4=0FAE, opcode]:", tot);
      for (int k = 0; k < 12; k++) {
          int b = -1; for (int i = 0; i < (1 << 14); i++) if (jst_hci[i] && (b < 0 || jst_hci[i] > jst_hci[b])) b = i;
          if (b < 0) break;
          fprintf(stderr, " [p%d c%d %02x] x%llu", b >> 11, (b >> 8) & 7, b & 255, jst_hci[b]); jst_hci[b] = 0;
      }
      fprintf(stderr, "\n"); }
    { unsigned long long tot = 0; for (int i = 0; i < (1 << 13); i++) tot += jst_hv[i];
      fprintf(stderr, "pemu jit: %llu VEX instructions run through vex_avx() from the translated code (map/pp/L/opcode):", tot);
      for (int k = 0; k < 40; k++) {
          int b = -1; for (int i = 0; i < (1 << 13); i++) if (jst_hv[i] && (b < 0 || jst_hv[i] > jst_hv[b])) b = i;
          if (b < 0) break;
          fprintf(stderr, " %d/%d/%d/%02x x%llu", b >> 11, (b >> 9) & 3, (b >> 8) & 1, b & 255, jst_hv[b]); jst_hv[b] = 0;
      }
      fprintf(stderr, "\n"); }
    fprintf(stderr, "pemu jit: fallback variants by sites (prefixes, /reg, r=register m=memory form):");
    for (int k = 0; k < 8; k++) {
        int b = -1; for (int i = 0; i < (1 << 18); i++) if (jfbv[i] && (b < 0 || jfbv[i] > jfbv[b])) b = i;
        if (b < 0) break;
        char nm[40]; jfb_keyname((unsigned) b, nm); fprintf(stderr, " [%s] x%u", nm, jfbv[b]); jfbv[b] = 0;
    }
    fprintf(stderr, "\n");
    for (int pass = 0; pass < 2; pass++) {                       /* 0F 38 / 0F 3A: the third opcode byte, which the variant lines above cannot show */
        int any = 0; for (int i = 0; i < 512; i++) if (pass ? jdyn3[i] : jfb3[i]) any = 1;
        if (!any) continue;
        fprintf(stderr, "pemu jit: 0f 38 / 0f 3a third opcode byte, %s:", pass ? "executed fallbacks (count)" : "translated sites");
        for (int k = 0; k < 12; k++) {
            int b = -1;
            for (int i = 0; i < 512; i++) if ((pass ? jdyn3[i] : jfb3[i]) && (b < 0 || (pass ? jdyn3[i] > jdyn3[b] : jfb3[i] > jfb3[b]))) b = i;
            if (b < 0) break;
            fprintf(stderr, " %s/%02x x%llu", b >= 256 ? "3a" : "38", b & 255, pass ? jdyn3[b] : (unsigned long long) jfb3[b]);
            if (pass) jdyn3[b] = 0; else jfb3[b] = 0;
        }
        fprintf(stderr, "\n");
    }
    for (int pass = 0; pass < 2; pass++) {                       /* VEX (C4 / C5): map / pp / L / opcode, which the variant lines cannot tell apart */
        int any = 0; for (int i = 0; i < (1 << 13); i++) if (pass ? jdynx[i] : jfbx[i]) any = 1;
        if (!any) continue;
        fprintf(stderr, "pemu jit: VEX map/pp/L/opcode, %s:", pass ? "executed fallbacks (count)" : "fallback sites");
        for (int k = 0; k < 40; k++) {
            int b = -1;
            for (int i = 0; i < (1 << 13); i++) if ((pass ? jdynx[i] : jfbx[i]) && (b < 0 || (pass ? jdynx[i] > jdynx[b] : jfbx[i] > jfbx[b]))) b = i;
            if (b < 0) break;
            fprintf(stderr, " %d/%d/%d/%02x x%llu", b >> 11, (b >> 9) & 3, (b >> 8) & 1, b & 255, pass ? jdynx[b] : (unsigned long long) jfbx[b]);
            if (pass) jdynx[b] = 0; else jfbx[b] = 0;
        }
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "pemu jit: executed fallback variants:");
    for (int k = 0; k < 12; k++) {
        int b = -1; for (int i = 0; i < (1 << 18); i++) if (jdynv[i] && (b < 0 || jdynv[i] > jdynv[b])) b = i;
        if (b < 0) break;
        char nm[40]; jfb_keyname((unsigned) b, nm); fprintf(stderr, " [%s] x%llu", nm, jdynv[b]); jdynv[b] = 0;
    }
    fprintf(stderr, "\n");
    fflush(stderr);                                       /* pemu leaves through a raw exit_group: nothing flushes stdio afterwards */
}

static void *jmap(size_t n) {
    void *p = host_mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
static int jit_init(void) {
    void *m = host_mmap(NULL, JCACHE_SZ, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (m == MAP_FAILED) return -1;                               /* no executable memory: stay with the interpreter */
    jbase = m; jlim = jbase + JCACHE_SZ / 4;
    jh = jmap(sizeof(JEnt) << JH_BITS); jpg = jmap(sizeof(u64) << JPG_BITS);
    jm_off = jmap(4ul * JMAP_CAP); jm_pc = jmap(8ul * JMAP_CAP);
    if (!jh || !jpg || !jm_off || !jm_pc) return -1;
    { const char *eo = getenv("PEMU_JIT_OPT");                /* a bad value used to become 0 = every option off = nearly everything a jit-fallback */
      if (eo && *eo) {
          char *end = NULL; unsigned long v; unsigned def = g_jopt;
          errno = 0; v = strtoul(eo, &end, 0);
          if (errno || end == eo || *end || v > 0xffffffffUL) PEMU_NEG("error", 6, "PEMU_JIT_OPT=%.40s is not a number: ignored, the default mask %#x is used", eo, def);
          else {
              g_jopt = (unsigned) v;
              if (g_jopt != def) PEMU_NEG("error", 7, "PEMU_JIT_OPT=%#x overrides the default %#x: options off %#x run in the interpreter (jit-fallback). Unset it to translate them", g_jopt, def, def & ~g_jopt);
          }
      } }
    for (int i = 0; i < 8; i++) {                                 /* the register map: see tcg_target.inc.h */
        jpin_map[i] = (g_jopt & JOPT_PIN) ? (s8) jpin_base[i] : -1;
        jpin_map[8 + i] = (g_jopt & JOPT_PIN16) && !g_j32 ? (s8) jpin_ext[i] : -1;     /* i386 has no r8..r15: nothing to save around a helper call or at a block exit */
    }
#ifdef PEMU_JIT_EMBED
    g_jcrc = (g_jopt & JOPT_FPN) && !getenv("PEMU_JIT_NOCRC");  /* PEMU_JIT_NOCRC: test the table loop of a host without FEAT_CRC32 */
    g_jrng = 0;                                                   /* the interpreter of tests/oracle/aarch64/ has no RNDR */
    g_jacq = !(g_jopt & JOPT_ACQ) ? 0 : getenv("PEMU_JIT_LDAPR") ? 2 : 1;      /* the interpreter of tests/oracle/aarch64/ executes ldar/stlr, and ldapr (PEMU_EMBED only) */
    g_jrcpc = !!(g_jopt & JOPT_RCPC);                             /* the interpreter of tests/oracle/aarch64/ executes ldapur/stlur (and aborts on a misaligned one) */
#else
    g_jcrc = (g_jopt & JOPT_FPN) && (getauxval(AT_HWCAP) & (1ul << 7));          /* HWCAP_CRC32 */
    g_jrng = (g_jopt & JOPT_NAT) && (getauxval(26 /* AT_HWCAP2 */) & (1ul << 16));     /* HWCAP2_RNG */
    g_jacq = !(g_jopt & JOPT_ACQ) ? 0 : (getauxval(AT_HWCAP) & (1ul << 15)) ? 2 : 1;   /* HWCAP_LRCPC: FEAT_LRCPC (ldapr) */
    g_jrcpc = (g_jopt & JOPT_RCPC) && (getauxval(AT_HWCAP) & (1ul << 26));      /* HWCAP_ILRCPC: FEAT_LRCPC2 (ldapur/stlur) */
#endif
    jxmm_n = !(g_jopt & JOPT_XMM) ? 0 : g_j32 ? 8 : 16;          /* before the trampoline is emitted */
    jcur = jbase;
    jenter = jcur;                                                /* void jenter(CPU *c, void *code, volatile u64 *pend, JEnt *ic) */
    E(0xA9800000u | (u32)(-12 & 0x7f) << 15 | 30u << 10 | 31u << 5 | 29u);           /* stp x29, x30, [sp, #-96]! */
    a_stp(27, 28, 31, 16); a_stp(25, 26, 31, 32); a_stp(19, 20, 31, 48); a_stp(21, 22, 31, 64); a_stp(23, 24, 31, 80);
    a_mov(28, 0); c_st(2, OFF_JPP); c_st(3, OFF_JIC);              /* the thread's pending word and inline cache are reached through the CPU struct */
    j_pin_fill();                                                 /* the guest registers into their host registers */
    j_xmm_xfer(1);
    E(0xD5033FDFu);                                               /* isb: code other threads translated is visible */
    a_br(1);
    jepi = jcur;
    j_xmm_xfer(0);
    j_pin_spill();
    a_ldp(25, 26, 31, 32); a_ldp(27, 28, 31, 16); a_ldp(19, 20, 31, 48); a_ldp(21, 22, 31, 64); a_ldp(23, 24, 31, 80);
    E(0xA8C00000u | 12u << 15 | 30u << 10 | 31u << 5 | 29u);                         /* ldp x29, x30, [sp], #96 */
    E(0xD65F03C0u);                                               /* ret */
    jcur = jbase + JTRAMP;
    j_sync_icache(jbase, jcur);
    g_jstats = getenv("PEMU_JIT_STATS") != NULL;
    jcache_init();                                                /* PEMU_JIT_CACHE: persistent translation cache (jcache.inc.h) */
    return 0;
}
/* Every guest thread registers once before it runs translated code; see the comment at JT. */
static void jit_thread_init(void) {
    JT *t = &t_jt;
    t->ic = jmap(sizeof(JEnt) << JIC_BITS);
    if (!t->ic) return;                                           /* this thread stays with the interpreter (run() checks t_jt.ic) */
    t->pp = PENDP(); t->active = 0;
    pthread_mutex_lock(&jmu);
    t->gen = g_jgen; t->next = jreg; jreg = t;
    pthread_mutex_unlock(&jmu);
}
static void jit_thread_exit(void) {
    JT *t = &t_jt;
    if (!t->ic) return;
    pthread_mutex_lock(&jmu);
    for (JT **pp = &jreg; *pp; pp = &(*pp)->next) if (*pp == t) { *pp = t->next; break; }
    pthread_mutex_unlock(&jmu);
    host_munmap(t->ic, sizeof(JEnt) << JIC_BITS); t->ic = NULL;
}
static void jit_mt_enable(void) {                                 /* the guest is about to get its second thread */
    if (g_jmt) return;
    pthread_mutex_lock(&jmu);
    g_jmt = 1; jit_stw_locked();                                  /* everything translated so far has no memory barriers */
    pthread_mutex_unlock(&jmu);
}
static void jit_atfork(int phase) {                               /* 0 before fork(), 1 in the parent after it, 2 in the child */
    if (phase == 0) { pthread_mutex_lock(&jmu); return; }
    if (phase == 2) { jreg = t_jt.ic ? &t_jt : NULL; t_jt.next = NULL; jcache_atfork_child(); }      /* the other threads do not exist in the child */
    pthread_mutex_unlock(&jmu);
}
#ifdef PEMU_JIT_PROF
#include "prof.inc.h"
#endif
