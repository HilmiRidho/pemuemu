/* src/lib/fetch.inc.h - pemu's own downloader (HTTP and HTTPS): DNS over UDP, HTTP/1.1, HTTPS with TLS 1.3.  Pure C, no libc, no external program.
 * Fragment of proot.h (not self-contained): uses sha_init / sha_update / sha_final (decompress_ext.inc.h), host_* and host_syscall_e(HOP_*) (host/host.h). SPDX-License-Identifier: Apache-2.0
 *
 *   fetch_url(url, out, &buf, &len)   out == NULL: the body goes to a malloc'd, NUL terminated *buf (*len bytes, at most 32 MiB);  out != NULL: the body is saved to that file, with a progress line on stderr.  0 = ok
 *
 * What it does:  http:// and https://, redirects (301/302/303/307/308, at most 8), Content-Length / chunked / until-close bodies, IPv4 only, an https_proxy ([http://][user:pass@]host[:port], CONNECT, Basic auth; no_proxy),
 *                names from /etc/hosts, resolvers from /etc/resolv.conf ($PREFIX/etc/resolv.conf) or 1.1.1.1 / 8.8.8.8 when there is none.
 * TLS 1.3 only, one cipher suite (TLS_CHACHA20_POLY1305_SHA256), one group (x25519).  Every record is authenticated and the server's Finished is checked, but the server's CERTIFICATE IS NOT
 * VERIFIED (that needs X.509, RSA / ECDSA and a CA store): the traffic is encrypted, a man in the middle is not detected.
 */

/* ---------------------------------------------------------------- crypto: SHA-256 HMAC / HKDF (the hash is dec_sha), ChaCha20-Poly1305, X25519 */
typedef struct { struct dec_sha i, o; } nf_hmac;
static void nf_hmac_init(nf_hmac *h, const unsigned char *k, size_t kl) {
    unsigned char b[64] = { 0 }, t[64]; if (kl > 64) { struct dec_sha s; sha_init(&s); sha_update(&s, k, kl); sha_final(&s, b); } else memcpy(b, k, kl);
    for (int i = 0; i < 64; i++) t[i] = b[i] ^ 0x36;
    sha_init(&h->i); sha_update(&h->i, t, 64);
    for (int i = 0; i < 64; i++) t[i] = b[i] ^ 0x5c;
    sha_init(&h->o); sha_update(&h->o, t, 64);
}
static void nf_hmac_final(nf_hmac *h, unsigned char out[32]) { unsigned char d[32]; sha_final(&h->i, d); sha_update(&h->o, d, 32); sha_final(&h->o, out); }
static void nf_hmac_all(const unsigned char *k, size_t kl, const unsigned char *m, size_t ml, unsigned char out[32]) { nf_hmac h; nf_hmac_init(&h, k, kl); sha_update(&h.i, m, ml); nf_hmac_final(&h, out); }
/* HKDF-Expand-Label (RFC 8446 7.1) for lengths <= 32: one HMAC block */
static void nf_expand(const unsigned char sec[32], const char *label, const unsigned char *ctx, size_t cl, unsigned char *out, size_t ol) {
    unsigned char info[2 + 1 + 6 + 12 + 1 + 32 + 1]; size_t n = 0, ll = strlen(label);
    info[n++] = (unsigned char) (ol >> 8); info[n++] = (unsigned char) ol; info[n++] = (unsigned char) (6 + ll);
    memcpy(info + n, "tls13 ", 6); n += 6; memcpy(info + n, label, ll); n += ll;
    info[n++] = (unsigned char) cl; if (cl) memcpy(info + n, ctx, cl); n += cl; info[n++] = 1;
    unsigned char t[32]; nf_hmac_all(sec, 32, info, n, t); memcpy(out, t, ol);
}
static void nf_derive(const unsigned char sec[32], const char *label, const struct dec_sha *th, unsigned char out[32]) {   /* Derive-Secret(sec, label, transcript so far) */
    struct dec_sha c = *th; unsigned char h[32]; sha_final(&c, h); nf_expand(sec, label, h, 32, out, 32);
}

static inline uint32_t nf_rol(uint32_t v, int n) { return v << n | v >> (32 - n); }
static inline uint32_t nf_le32(const unsigned char *p) { return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24; }
static inline void nf_put_le32(unsigned char *p, uint32_t v) { p[0] = (unsigned char) v; p[1] = (unsigned char) (v >> 8); p[2] = (unsigned char) (v >> 16); p[3] = (unsigned char) (v >> 24); }
#define NF_QR(a, b, c, d) a += b; d = nf_rol(d ^ a, 16); c += d; b = nf_rol(b ^ c, 12); a += b; d = nf_rol(d ^ a, 8); c += d; b = nf_rol(b ^ c, 7)
static void nf_chacha_block(const unsigned char key[32], uint32_t ctr, const unsigned char nonce[12], unsigned char out[64]) {
    uint32_t s[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 }, x[16];
    for (int i = 0; i < 8; i++) s[4 + i] = nf_le32(key + 4 * i);
    s[12] = ctr; for (int i = 0; i < 3; i++) s[13 + i] = nf_le32(nonce + 4 * i);
    memcpy(x, s, sizeof s);
    for (int i = 0; i < 10; i++) {
        NF_QR(x[0], x[4], x[8], x[12]); NF_QR(x[1], x[5], x[9], x[13]); NF_QR(x[2], x[6], x[10], x[14]); NF_QR(x[3], x[7], x[11], x[15]);
        NF_QR(x[0], x[5], x[10], x[15]); NF_QR(x[1], x[6], x[11], x[12]); NF_QR(x[2], x[7], x[8], x[13]); NF_QR(x[3], x[4], x[9], x[14]);
    }
    for (int i = 0; i < 16; i++) nf_put_le32(out + 4 * i, x[i] + s[i]);
}
static void nf_chacha_xor(const unsigned char key[32], uint32_t ctr, const unsigned char nonce[12], const unsigned char *in, unsigned char *out, size_t n) {
    unsigned char ks[64];
    for (; n; ctr++) { nf_chacha_block(key, ctr, nonce, ks); size_t m = n < 64 ? n : 64; for (size_t i = 0; i < m; i++) out[i] = in[i] ^ ks[i]; in += m; out += m; n -= m; }
}
typedef struct { uint32_t r[5], h[5], pad[4]; unsigned char buf[16]; size_t nb; } nf_poly;
static void nf_poly_blocks(nf_poly *p, const unsigned char *m, size_t n, uint32_t hibit) {
    const uint32_t M = 0x3ffffff, r0 = p->r[0], r1 = p->r[1], r2 = p->r[2], r3 = p->r[3], r4 = p->r[4], s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4];
    for (; n >= 16; m += 16, n -= 16) {
        h0 += nf_le32(m) & M; h1 += (nf_le32(m + 3) >> 2) & M; h2 += (nf_le32(m + 6) >> 4) & M; h3 += (nf_le32(m + 9) >> 6) & M; h4 += (nf_le32(m + 12) >> 8) | hibit;
        uint64_t d0 = (uint64_t) h0 * r0 + (uint64_t) h1 * s4 + (uint64_t) h2 * s3 + (uint64_t) h3 * s2 + (uint64_t) h4 * s1;
        uint64_t d1 = (uint64_t) h0 * r1 + (uint64_t) h1 * r0 + (uint64_t) h2 * s4 + (uint64_t) h3 * s3 + (uint64_t) h4 * s2;
        uint64_t d2 = (uint64_t) h0 * r2 + (uint64_t) h1 * r1 + (uint64_t) h2 * r0 + (uint64_t) h3 * s4 + (uint64_t) h4 * s3;
        uint64_t d3 = (uint64_t) h0 * r3 + (uint64_t) h1 * r2 + (uint64_t) h2 * r1 + (uint64_t) h3 * r0 + (uint64_t) h4 * s4;
        uint64_t d4 = (uint64_t) h0 * r4 + (uint64_t) h1 * r3 + (uint64_t) h2 * r2 + (uint64_t) h3 * r1 + (uint64_t) h4 * r0;
        uint32_t c = (uint32_t) (d0 >> 26); h0 = (uint32_t) d0 & M; d1 += c; c = (uint32_t) (d1 >> 26); h1 = (uint32_t) d1 & M; d2 += c; c = (uint32_t) (d2 >> 26); h2 = (uint32_t) d2 & M;
        d3 += c; c = (uint32_t) (d3 >> 26); h3 = (uint32_t) d3 & M; d4 += c; c = (uint32_t) (d4 >> 26); h4 = (uint32_t) d4 & M; h0 += c * 5; c = h0 >> 26; h0 &= M; h1 += c;
    }
    p->h[0] = h0; p->h[1] = h1; p->h[2] = h2; p->h[3] = h3; p->h[4] = h4;
}
static void nf_poly_init(nf_poly *p, const unsigned char k[32]) {
    memset(p, 0, sizeof *p);
    p->r[0] = nf_le32(k) & 0x3ffffff; p->r[1] = (nf_le32(k + 3) >> 2) & 0x3ffff03; p->r[2] = (nf_le32(k + 6) >> 4) & 0x3ffc0ff;
    p->r[3] = (nf_le32(k + 9) >> 6) & 0x3f03fff; p->r[4] = (nf_le32(k + 12) >> 8) & 0x00fffff;
    for (int i = 0; i < 4; i++) p->pad[i] = nf_le32(k + 16 + 4 * i);
}
static void nf_poly_update(nf_poly *p, const unsigned char *m, size_t n) {
    if (p->nb) { size_t t = 16 - p->nb; if (t > n) t = n; memcpy(p->buf + p->nb, m, t); p->nb += t; m += t; n -= t; if (p->nb < 16) return; nf_poly_blocks(p, p->buf, 16, 1u << 24); p->nb = 0; }
    size_t f = n & ~(size_t) 15; if (f) { nf_poly_blocks(p, m, f, 1u << 24); m += f; n -= f; }
    if (n) { memcpy(p->buf, m, n); p->nb = n; }
}
static void nf_poly_pad16(nf_poly *p) { static const unsigned char z[16] = { 0 }; if (p->nb) nf_poly_update(p, z, 16 - p->nb); }
static void nf_poly_final(nf_poly *p, unsigned char tag[16]) {
    if (p->nb) { p->buf[p->nb] = 1; memset(p->buf + p->nb + 1, 0, 15 - p->nb); nf_poly_blocks(p, p->buf, 16, 0); }
    const uint32_t M = 0x3ffffff; uint32_t h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4], c;
    c = h1 >> 26; h1 &= M; h2 += c; c = h2 >> 26; h2 &= M; h3 += c; c = h3 >> 26; h3 &= M; h4 += c; c = h4 >> 26; h4 &= M; h0 += c * 5; c = h0 >> 26; h0 &= M; h1 += c;
    uint32_t g0 = h0 + 5; c = g0 >> 26; g0 &= M; uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= M; uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= M;
    uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= M; uint32_t g4 = h4 + c - (1u << 26);
    uint32_t mk = (g4 >> 31) - 1, nm = ~mk; h0 = (h0 & nm) | (g0 & mk); h1 = (h1 & nm) | (g1 & mk); h2 = (h2 & nm) | (g2 & mk); h3 = (h3 & nm) | (g3 & mk); h4 = (h4 & nm) | (g4 & mk);
    uint64_t f; uint32_t o0 = h0 | h1 << 26, o1 = h1 >> 6 | h2 << 20, o2 = h2 >> 12 | h3 << 14, o3 = h3 >> 18 | h4 << 8;
    f = (uint64_t) o0 + p->pad[0]; nf_put_le32(tag, (uint32_t) f); f = (uint64_t) o1 + p->pad[1] + (f >> 32); nf_put_le32(tag + 4, (uint32_t) f);
    f = (uint64_t) o2 + p->pad[2] + (f >> 32); nf_put_le32(tag + 8, (uint32_t) f); f = (uint64_t) o3 + p->pad[3] + (f >> 32); nf_put_le32(tag + 12, (uint32_t) f);
}
static void nf_aead_tag(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad, size_t al, const unsigned char *ct, size_t cl, unsigned char tag[16]) {
    unsigned char blk[64], lens[16]; nf_chacha_block(key, 0, nonce, blk);
    nf_poly p; nf_poly_init(&p, blk);
    nf_poly_update(&p, aad, al); nf_poly_pad16(&p); nf_poly_update(&p, ct, cl); nf_poly_pad16(&p);
    for (int i = 0; i < 8; i++) { lens[i] = (unsigned char) ((uint64_t) al >> (8 * i)); lens[8 + i] = (unsigned char) ((uint64_t) cl >> (8 * i)); }
    nf_poly_update(&p, lens, 16); nf_poly_final(&p, tag);
}
static void nf_seal(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad, size_t al, const unsigned char *in, size_t n, unsigned char *out) {   /* out: n + 16 */
    nf_chacha_xor(key, 1, nonce, in, out, n); nf_aead_tag(key, nonce, aad, al, out, n, out + n);
}
static int nf_open(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad, size_t al, const unsigned char *in, size_t n, unsigned char *out) {   /* in: n + 16; 0 = ok */
    unsigned char tag[16]; nf_aead_tag(key, nonce, aad, al, in, n, tag);
    unsigned char d = 0; for (int i = 0; i < 16; i++) d |= tag[i] ^ in[n + i];
    if (d) return -1;
    nf_chacha_xor(key, 1, nonce, in, out, n); return 0;
}

/* X25519 (TweetNaCl's field arithmetic: 16 limbs of 16 bits) */
typedef int64_t nf_gf[16];
static void nf_car(nf_gf o) { for (int i = 0; i < 16; i++) { o[i] += 1LL << 16; int64_t c = o[i] >> 16; o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15); o[i] -= c * (1LL << 16); } }
static void nf_sel(nf_gf p, nf_gf q, int b) { int64_t c = ~((int64_t) b - 1); for (int i = 0; i < 16; i++) { int64_t t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; } }
static void nf_pack(unsigned char *o, const nf_gf n) {
    nf_gf m, t; int b; for (int i = 0; i < 16; i++) t[i] = n[i];
    nf_car(t); nf_car(t); nf_car(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed; for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1); b = (int) ((m[15] >> 16) & 1); m[14] &= 0xffff; nf_sel(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) { o[2 * i] = (unsigned char) (t[i] & 0xff); o[2 * i + 1] = (unsigned char) (t[i] >> 8); }
}
static void nf_unpack(nf_gf o, const unsigned char *n) { for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((int64_t) n[2 * i + 1] << 8); o[15] &= 0x7fff; }
static void nf_add(nf_gf o, const nf_gf a, const nf_gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void nf_sub(nf_gf o, const nf_gf a, const nf_gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void nf_mul(nf_gf o, const nf_gf a, const nf_gf b) {
    int64_t t[31]; for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    nf_car(o); nf_car(o);
}
static void nf_inv(nf_gf o, const nf_gf i) { nf_gf c; for (int a = 0; a < 16; a++) c[a] = i[a]; for (int a = 253; a >= 0; a--) { nf_mul(c, c, c); if (a != 2 && a != 4) nf_mul(c, c, i); } for (int a = 0; a < 16; a++) o[a] = c[a]; }
static void nf_x25519(unsigned char q[32], const unsigned char n[32], const unsigned char p[32]) {
    static const nf_gf k121665 = { 0xDB41, 1 };
    unsigned char z[32]; int64_t x[80]; nf_gf a, b, c, d, e, f;
    for (int i = 0; i < 31; i++) z[i] = n[i];
    z[31] = (n[31] & 127) | 64; z[0] &= 248;
    nf_unpack(x, p);
    for (int i = 0; i < 16; i++) { b[i] = x[i]; d[i] = a[i] = c[i] = 0; }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        nf_sel(a, b, r); nf_sel(c, d, r);
        nf_add(e, a, c); nf_sub(a, a, c); nf_add(c, b, d); nf_sub(b, b, d); nf_mul(d, e, e); nf_mul(f, a, a); nf_mul(a, c, a); nf_mul(c, b, e);
        nf_add(e, a, c); nf_sub(a, a, c); nf_mul(b, a, a); nf_sub(c, d, f); nf_mul(a, c, k121665); nf_add(a, a, d); nf_mul(c, c, a); nf_mul(a, d, f); nf_mul(d, b, x); nf_mul(b, e, e);
        nf_sel(a, b, r); nf_sel(c, d, r);
    }
    for (int i = 0; i < 16; i++) { x[i + 16] = a[i]; x[i + 32] = c[i]; x[i + 48] = b[i]; x[i + 64] = d[i]; }
    nf_inv(x + 32, x + 32); nf_mul(x + 16, x + 16, x + 32);
    nf_pack(q, x + 16);
}

/* ---------------------------------------------------------------- the connection: socket, DNS, TLS 1.3 records */
#define NF_MAXREC   (16384 + 256)
#define NF_TIMEO    30                 /* seconds without a byte from the peer (connect, send, receive) */
static struct nf_conn {
    int fd, tls, eof;
    unsigned char ck[32], civ[12], sk[32], siv[12], cts[32], sts[32];   /* keys, IVs and traffic secrets (client / server write) */
    uint64_t cseq, sseq; int cenc, senc;                                /* the record layer is encrypted from the handshake keys on */
    unsigned char rec[5 + NF_MAXREC];                                   /* one record from the wire */
    unsigned char pt[NF_MAXREC]; size_t pp, pl;                         /* plaintext not yet read by the caller (TLS application data, or raw socket bytes) */
    unsigned char hsb[1 << 17]; size_t hsl;                             /* handshake bytes not yet parsed */
} nf;
static void nf_err(const char *what, const char *why) { fprintf(stderr, "pemu: fetch: %s%s%s\n", what, why ? ": " : "", why ? why : ""); }
static void nf_rand(void *b, size_t n) { unsigned char *p = b; while (n) { long r = host_syscall_e(HOP_getrandom, p, n, 0); if (r <= 0) { if (r < 0 && errno == EINTR) continue; host_exit(97); } p += r; n -= (size_t) r; } }
static void nf_settimeo(int fd, int s) { struct { long s, us; } tv = { s, 0 }; host_syscall_e(HOP_setsockopt, fd, 1 /* SOL_SOCKET */, 20 /* SO_RCVTIMEO */, &tv, sizeof tv); host_syscall_e(HOP_setsockopt, fd, 1, 21 /* SO_SNDTIMEO */, &tv, sizeof tv); }
static int nf_sendall(int fd, const void *b, size_t n) {
    const unsigned char *p = b;
    while (n) { long r = host_syscall_e(HOP_sendto, fd, p, n, 0x4000 /* MSG_NOSIGNAL */, 0, 0); if (r < 0 && errno == EINTR) continue; if (r <= 0) return -1; p += r; n -= (size_t) r; }
    return 0;
}
static ssize_t nf_recvraw(int fd, void *b, size_t n) {          /* >0 bytes, 0 = closed, -1 = error / timeout */
    for (;;) { ssize_t r = host_read(fd, b, n); if (r < 0 && errno == EINTR) continue; return r; }
}
static int nf_recvall(int fd, void *b, size_t n) { unsigned char *p = b; while (n) { ssize_t r = nf_recvraw(fd, p, n); if (r <= 0) return -1; p += r; n -= (size_t) r; } return 0; }

/* IPv4: "a.b.c.d" -> 4 bytes (network order) */
static int nf_ip4(const char *s, unsigned char ip[4]) {
    for (int i = 0; i < 4; i++) {
        if (*s < '0' || *s > '9') return -1;
        unsigned v = 0, d = 0;
        while (*s >= '0' && *s <= '9') { v = v * 10 + (unsigned) (*s++ - '0'); if (++d > 3) return -1; }
        if (v > 255 || (i < 3 && *s++ != '.')) return -1;
        ip[i] = (unsigned char) v;
    }
    return *s == 0 || *s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' ? 0 : -1;
}
static int nf_hosts_lookup(const char *name, unsigned char ip[4]) {
    int fd = host_open("/etc/hosts", O_RDONLY); if (fd < 0) return -1;
    static char b[8192]; ssize_t n = nf_recvraw(fd, b, sizeof b - 1); host_close(fd); if (n <= 0) return -1; b[n] = 0;
    char *sp = NULL;
    for (char *l = strtok_r(b, "\n", &sp); l; l = strtok_r(NULL, "\n", &sp)) {
        char *c = strchr(l, '#'); if (c) *c = 0;
        unsigned char a[4]; if (nf_ip4(l, a) < 0) continue;
        char *w = l + strcspn(l, " \t");
        while (*w) {
            w += strspn(w, " \t\r"); size_t k = strcspn(w, " \t\r"); if (!k) break;
            if (strlen(name) == k && !strncasecmp(w, name, k)) { memcpy(ip, a, 4); return 0; }
            w += k;
        }
    }
    return -1;
}
static int nf_dns_query(const unsigned char srv[4], const char *name, unsigned char ip[4]) {
    unsigned char q[300], r[1024]; size_t n = 12; unsigned char id[2]; nf_rand(id, 2);
    memset(q, 0, 12); q[0] = id[0]; q[1] = id[1]; q[2] = 1; q[5] = 1;
    for (const char *p = name; *p; ) {
        size_t l = strcspn(p, "."); if (l == 0 || l > 63 || n + l + 6 > sizeof q) return -1;
        q[n++] = (unsigned char) l; memcpy(q + n, p, l); n += l; p += l; if (*p == '.') p++;
    }
    q[n++] = 0; q[n++] = 0; q[n++] = 1; q[n++] = 0; q[n++] = 1;                                   /* A, IN */
    int fd = (int) host_syscall_e(HOP_socket, 2 /* AF_INET */, 2 /* SOCK_DGRAM */, 0); if (fd < 0) return -1;
    nf_settimeo(fd, 3);
    unsigned char sa[16] = { 2, 0, 0, 53 }; memcpy(sa + 4, srv, 4);
    int rc = -1;
    for (int try = 0; try < 2 && rc < 0; try++) {
        if (host_syscall_e(HOP_sendto, fd, q, n, 0, sa, sizeof sa) < 0) break;
        long m = host_syscall_e(HOP_recvfrom, fd, r, sizeof r, 0, 0, 0);
        if (m < 12 || r[0] != id[0] || r[1] != id[1] || !(r[2] & 0x80) || (r[3] & 15)) continue;
        size_t p = 12; int qd = r[4] << 8 | r[5], an = r[6] << 8 | r[7];
        for (; qd > 0 && p < (size_t) m; qd--) { while (p < (size_t) m && r[p]) { if ((r[p] & 0xc0) == 0xc0) { p++; break; } p += r[p] + 1u; } p += 5; }
        for (; an > 0 && p + 12 <= (size_t) m; an--) {
            while (p < (size_t) m && r[p]) { if ((r[p] & 0xc0) == 0xc0) { p++; break; } p += r[p] + 1u; }
            p++; if (p + 10 > (size_t) m) break;
            int ty = r[p] << 8 | r[p + 1], cl = r[p + 2] << 8 | r[p + 3], rl = r[p + 8] << 8 | r[p + 9]; p += 10;
            if (p + (size_t) rl > (size_t) m) break;
            if (ty == 1 && cl == 1 && rl == 4) { memcpy(ip, r + p, 4); rc = 0; break; }
            p += (size_t) rl;
        }
    }
    host_close(fd); return rc;
}
static int nf_resolve(const char *name, unsigned char ip[4]) {
    if (nf_ip4(name, ip) == 0) return 0;
    if (!strcasecmp(name, "localhost")) { ip[0] = 127; ip[1] = ip[2] = 0; ip[3] = 1; return 0; }
    if (nf_hosts_lookup(name, ip) == 0) return 0;
    unsigned char srv[4][4]; int ns = 0; const char *pf = getenv("PREFIX"); char alt[PATH_MAX] = "";
    if (pf) snprintf(alt, sizeof alt, "%s/etc/resolv.conf", pf);
    const char *files[2] = { "/etc/resolv.conf", alt };
    for (int k = 0; k < 2 && !ns; k++) {
        if (!*files[k]) continue;
        int fd = host_open(files[k], O_RDONLY); if (fd < 0) continue;
        static char b[4096]; ssize_t n = nf_recvraw(fd, b, sizeof b - 1); host_close(fd); if (n <= 0) continue; b[n] = 0;
        char *sp = NULL;
        for (char *l = strtok_r(b, "\n", &sp); l && ns < 4; l = strtok_r(NULL, "\n", &sp))
            if (!strncmp(l, "nameserver", 10) && (l[10] == ' ' || l[10] == '\t')) { char *a = l + 10 + strspn(l + 10, " \t"); if (nf_ip4(a, srv[ns]) == 0) ns++; }
    }
    if (!ns) { nf_ip4("1.1.1.1", srv[0]); nf_ip4("8.8.8.8", srv[1]); ns = 2; }     /* Termux / Android and containers often have no resolv.conf */
    for (int i = 0; i < ns; i++) if (nf_dns_query(srv[i], name, ip) == 0) return 0;
    return -1;
}
static int nf_tcp(const unsigned char ip[4], int port) {
    int fd = (int) host_syscall_e(HOP_socket, 2, 1 /* SOCK_STREAM */, 0); if (fd < 0) return -1;
    nf_settimeo(fd, NF_TIMEO);
    unsigned char sa[16] = { 2, 0, (unsigned char) (port >> 8), (unsigned char) port }; memcpy(sa + 4, ip, 4);
    for (;;) { long r = host_syscall_e(HOP_connect, fd, sa, sizeof sa); if (r < 0 && errno == EINTR) continue; if (r < 0) { host_close(fd); return -1; } break; }
    return fd;
}

/* ---- TLS records */
static int tls_send_rec(int type, const unsigned char *d, size_t n) {
    static unsigned char o[5 + NF_MAXREC + 16];
    if (!nf.cenc) { o[0] = (unsigned char) type; o[1] = 3; o[2] = 3; o[3] = (unsigned char) (n >> 8); o[4] = (unsigned char) n; memcpy(o + 5, d, n); return nf_sendall(nf.fd, o, 5 + n); }
    static unsigned char in[NF_MAXREC]; memcpy(in, d, n); in[n] = (unsigned char) type;
    size_t cl = n + 1 + 16; o[0] = 23; o[1] = 3; o[2] = 3; o[3] = (unsigned char) (cl >> 8); o[4] = (unsigned char) cl;
    unsigned char nonce[12]; memcpy(nonce, nf.civ, 12); for (int i = 0; i < 8; i++) nonce[11 - i] ^= (unsigned char) (nf.cseq >> (8 * i));
    nf.cseq++; nf_seal(nf.ck, nonce, o, 5, in, n + 1, o + 5);
    return nf_sendall(nf.fd, o, 5 + cl);
}
/* next record: *type and the plaintext in nf.rec + 5 (decrypted in place), *len.  CCS is skipped.  Returns 0, -1 error, 1 = clean end (close_notify / FIN) */
static int tls_read_rec(int *type, unsigned char **data, size_t *len) {
    for (;;) {
        ssize_t r = nf_recvraw(nf.fd, nf.rec, 5);
        if (r == 0) return 1;
        if (r < 0) return -1;
        if (r < 5 && nf_recvall(nf.fd, nf.rec + r, (size_t) (5 - r)) < 0) return -1;
        size_t n = (size_t) nf.rec[3] << 8 | nf.rec[4]; if (n > NF_MAXREC || nf.rec[1] != 3) return -1;
        if (nf_recvall(nf.fd, nf.rec + 5, n) < 0) return -1;
        if (nf.rec[0] == 20) continue;                                             /* change_cipher_spec, compat only */
        if (!nf.senc || nf.rec[0] != 23) { *type = nf.rec[0]; *data = nf.rec + 5; *len = n; return 0; }
        if (n < 17) return -1;
        unsigned char nonce[12]; memcpy(nonce, nf.siv, 12); for (int i = 0; i < 8; i++) nonce[11 - i] ^= (unsigned char) (nf.sseq >> (8 * i));
        nf.sseq++;
        if (nf_open(nf.sk, nonce, nf.rec, 5, nf.rec + 5, n - 16, nf.rec + 5) < 0) { nf_err("TLS", "bad record MAC"); return -1; }
        size_t m = n - 16; while (m && !nf.rec[5 + m - 1]) m--;                        /* strip the zero padding, the last byte is the real type */
        if (!m) return -1;
        *type = nf.rec[5 + m - 1]; *data = nf.rec + 5; *len = m - 1; return 0;
    }
}
static void nf_keys(const unsigned char sec[32], unsigned char key[32], unsigned char iv[12]) { nf_expand(sec, "key", NULL, 0, key, 32); nf_expand(sec, "iv", NULL, 0, iv, 12); }
static int tls_hs_msg(struct dec_sha *th, unsigned char **msg, size_t *ml, int *ty) {  /* next complete handshake message in nf.hsb (not consumed); reads records as needed */
    for (;;) {
        if (nf.hsl >= 4) { size_t l = (size_t) nf.hsb[1] << 16 | (size_t) nf.hsb[2] << 8 | nf.hsb[3]; if (l + 4 > sizeof nf.hsb) return -1; if (nf.hsl >= l + 4) { *msg = nf.hsb; *ml = l + 4; *ty = nf.hsb[0]; (void) th; return 0; } }
        int t; unsigned char *d; size_t n; int r = tls_read_rec(&t, &d, &n); if (r) return -1;
        if (t == 21) { nf_err("TLS", "alert from the server during the handshake"); return -1; }
        if (t != 22 || nf.hsl + n > sizeof nf.hsb) return -1;
        memcpy(nf.hsb + nf.hsl, d, n); nf.hsl += n;
    }
}
static void nf_hs_eat(size_t n) { memmove(nf.hsb, nf.hsb + n, nf.hsl - n); nf.hsl -= n; }
static int tls_handshake(const char *host) {
    unsigned char priv[32], pub[32], base[32] = { 9 }, ch[600]; size_t n = 0; struct dec_sha th;
    nf_rand(priv, 32); nf_x25519(pub, priv, base);
    size_t hl = strlen(host); if (hl > 200) return -1;
    #define P8(v)  ch[n++] = (unsigned char) (v)
    #define P16(v) (P8((v) >> 8), P8(v))
    #define PB(p, l) (memcpy(ch + n, (p), (l)), n += (l))
    P8(1); P8(0); P16(0);                                                          /* ClientHello, length patched below */
    P16(0x0303); nf_rand(ch + n, 32); n += 32; P8(32); nf_rand(ch + n, 32); n += 32; /* random, legacy session id (middlebox compat) */
    P16(2); P16(0x1303); P8(1); P8(0);                                              /* TLS_CHACHA20_POLY1305_SHA256, no compression */
    size_t el = n; P16(0);
    P16(0); P16(hl + 5); P16(hl + 3); P8(0); P16(hl); PB(host, hl);                 /* server_name */
    P16(10); P16(4); P16(2); P16(0x001d);                                           /* supported_groups: x25519 */
    P16(13); P16(14); P16(12); P16(0x0403); P16(0x0804); P16(0x0805); P16(0x0806); P16(0x0401); P16(0x0501); /* signature_algorithms */
    P16(43); P16(3); P8(2); P16(0x0304);                                            /* supported_versions: TLS 1.3 */
    P16(51); P16(38); P16(36); P16(0x001d); P16(32); PB(pub, 32);                   /* key_share */
    ch[el] = (unsigned char) ((n - el - 2) >> 8); ch[el + 1] = (unsigned char) (n - el - 2);
    ch[2] = (unsigned char) ((n - 4) >> 8); ch[3] = (unsigned char) (n - 4);
    sha_init(&th); sha_update(&th, ch, n);
    if (tls_send_rec(22, ch, n)) return -1;
    #undef P8
    #undef P16
    #undef PB
    unsigned char *m; size_t ml; int ty;
    nf.hsl = 0; if (tls_hs_msg(&th, &m, &ml, &ty) || ty != 2 || ml < 4 + 2 + 32 + 1) { nf_err("TLS", "no ServerHello"); return -1; }
    sha_update(&th, m, ml);
    {   /* ServerHello */
        size_t p = 4 + 2; static const unsigned char hrr[32] = { 0xCF,0x21,0xAD,0x74,0xE5,0x9A,0x61,0x11,0xBE,0x1D,0x8C,0x02,0x1E,0x65,0xB8,0x91,0xC2,0xA2,0x11,0x16,0x7A,0xBB,0x8C,0x5E,0x07,0x9E,0x09,0xE2,0xC8,0xA8,0x33,0x9C };
        if (!memcmp(m + p, hrr, 32)) { nf_err("TLS", "server asked for another group (HelloRetryRequest)"); return -1; }
        p += 32; size_t sl = m[p++]; p += sl; if (p + 3 + 2 > ml) return -1;
        if ((m[p] << 8 | m[p + 1]) != 0x1303 || m[p + 2] != 0) { nf_err("TLS", "the server did not take TLS_CHACHA20_POLY1305_SHA256"); return -1; }
        p += 3; size_t xl = (size_t) m[p] << 8 | m[p + 1]; p += 2; if (p + xl > ml) return -1;
        const unsigned char *srvkey = NULL; int v13 = 0;
        for (size_t e = p; e + 4 <= p + xl; ) {
            int et = m[e] << 8 | m[e + 1]; size_t el2 = (size_t) m[e + 2] << 8 | m[e + 3]; e += 4; if (e + el2 > p + xl) return -1;
            if (et == 43 && el2 == 2 && m[e] == 3 && m[e + 1] == 4) v13 = 1;
            if (et == 51 && el2 == 36 && m[e] == 0 && m[e + 1] == 0x1d && m[e + 2] == 0 && m[e + 3] == 32) srvkey = m + e + 4;
            e += el2;
        }
        if (!v13 || !srvkey) { nf_err("TLS", "the server does not speak TLS 1.3 with x25519"); return -1; }
        unsigned char shared[32], zero[32] = { 0 }, early[32], hs[32], der[32], emp[32], chs[32], shs[32]; struct dec_sha e0;
        nf_x25519(shared, priv, srvkey); { unsigned char o = 0; for (int i = 0; i < 32; i++) o |= shared[i]; if (!o) return -1; }
        nf_hmac_all(zero, 32, zero, 32, early);                                    /* HKDF-Extract(0, 0) */
        sha_init(&e0); sha_final(&e0, emp); nf_expand(early, "derived", emp, 32, der, 32);
        nf_hmac_all(der, 32, shared, 32, hs);                                      /* handshake secret */
        nf_derive(hs, "c hs traffic", &th, chs); nf_derive(hs, "s hs traffic", &th, shs);
        nf_keys(chs, nf.ck, nf.civ); nf_keys(shs, nf.sk, nf.siv); nf.cseq = nf.sseq = 0; nf.senc = 1;
        nf_hs_eat(ml);
        unsigned char fkey[32], want[32], ms[32], zero1[32] = { 0 };
        /* the rest of the server's flight: EncryptedExtensions, Certificate, CertificateVerify (read, hashed, NOT verified), Finished */
        for (;;) {
            if (tls_hs_msg(&th, &m, &ml, &ty)) { nf_err("TLS", "handshake failed"); return -1; }
            if (ty == 13) { nf_err("TLS", "the server wants a client certificate"); return -1; }
            if (ty == 20) {
                nf_expand(shs, "finished", NULL, 0, fkey, 32);
                struct dec_sha c = th; unsigned char h[32]; sha_final(&c, h); nf_hmac_all(fkey, 32, h, 32, want);
                if (ml != 4 + 32 || memcmp(m + 4, want, 32)) { nf_err("TLS", "bad Finished from the server"); return -1; }
                sha_update(&th, m, ml); nf_hs_eat(ml); break;
            }
            sha_update(&th, m, ml); nf_hs_eat(ml);
        }
        nf_expand(hs, "derived", emp, 32, der, 32);
        nf_hmac_all(der, 32, zero1, 32, ms);                                       /* master secret */
        nf_derive(ms, "c ap traffic", &th, nf.cts); nf_derive(ms, "s ap traffic", &th, nf.sts);
        /* client Finished, under the client handshake keys; then the application keys */
        unsigned char fin[4 + 32], h2[32]; struct dec_sha c2 = th; sha_final(&c2, h2);
        nf_expand(chs, "finished", NULL, 0, fkey, 32); fin[0] = 20; fin[1] = 0; fin[2] = 0; fin[3] = 32; nf_hmac_all(fkey, 32, h2, 32, fin + 4);
        static const unsigned char ccs[6] = { 20, 3, 3, 0, 1, 1 }; if (nf_sendall(nf.fd, ccs, sizeof ccs)) return -1;
        nf.cenc = 1; if (tls_send_rec(22, fin, sizeof fin)) return -1;
        nf_keys(nf.cts, nf.ck, nf.civ); nf_keys(nf.sts, nf.sk, nf.siv); nf.cseq = nf.sseq = 0;
    }
    return 0;
}
/* fill nf.pt with the next application data (TLS) or bytes (plain); sets nf.eof at a clean end.  0 = ok (pl > 0 or eof), -1 = error */
static int nf_fill(void) {
    nf.pp = nf.pl = 0;
    if (!nf.tls) { ssize_t r = nf_recvraw(nf.fd, nf.pt, sizeof nf.pt); if (r < 0) return -1; if (r == 0) nf.eof = 1; nf.pl = (size_t) r; return 0; }
    for (;;) {
        int t; unsigned char *d; size_t n; int r = tls_read_rec(&t, &d, &n);
        if (r == 1) { nf.eof = 1; return 0; }                                      /* FIN without close_notify: the caller checks the length */
        if (r < 0) return -1;
        if (t == 23) { if (!n) continue; memcpy(nf.pt, d, n); nf.pl = n; return 0; }
        if (t == 21) { if (n >= 2 && d[1] == 0) { nf.eof = 1; return 0; } nf_err("TLS", "alert from the server"); return -1; }
        if (t == 22) {                                                              /* post-handshake: NewSessionTicket (ignored), KeyUpdate */
            for (size_t o = 0; o + 4 <= n; ) {
                size_t l = (size_t) d[o + 1] << 16 | (size_t) d[o + 2] << 8 | d[o + 3]; if (o + 4 + l > n) break;
                if (d[o] == 24 && l == 1) {
                    unsigned char ns[32]; nf_expand(nf.sts, "traffic upd", NULL, 0, ns, 32); memcpy(nf.sts, ns, 32); nf_keys(nf.sts, nf.sk, nf.siv); nf.sseq = 0;
                    if (d[o + 4] == 1) { static const unsigned char ku[5] = { 24, 0, 0, 1, 0 }; if (tls_send_rec(22, ku, 5)) return -1;
                        nf_expand(nf.cts, "traffic upd", NULL, 0, ns, 32); memcpy(nf.cts, ns, 32); nf_keys(nf.cts, nf.ck, nf.civ); nf.cseq = 0; }
                }
                o += 4 + l;
            }
            continue;
        }
        return -1;
    }
}
static ssize_t nf_read(void *dst, size_t n) {            /* >0 bytes, 0 = end, -1 = error */
    if (nf.pp == nf.pl) { if (nf.eof) return 0; if (nf_fill() < 0) return -1; if (nf.pp == nf.pl) return 0; }
    size_t m = nf.pl - nf.pp; if (m > n) m = n; memcpy(dst, nf.pt + nf.pp, m); nf.pp += m; return (ssize_t) m;
}
static int nf_write(const void *b, size_t n) {
    if (!nf.tls) return nf_sendall(nf.fd, b, n);
    const unsigned char *p = b; while (n) { size_t m = n > 16384 ? 16384 : n; if (tls_send_rec(23, p, m)) return -1; p += m; n -= m; }
    return 0;
}
static int nf_line(char *l, size_t cap) {                /* one line without the CRLF; 0 = ok, -1 = error / end */
    size_t n = 0; for (;;) { char c; if (nf_read(&c, 1) != 1) return -1; if (c == '\n') break; if (n + 1 < cap) l[n++] = c; }
    while (n && l[n - 1] == '\r') n--;
    l[n] = 0;
    return 0;
}

/* ---------------------------------------------------------------- URL, HTTP, the sink */
struct nf_url { char host[256], path[2048], user[512]; int port, https; };   /* user: "name:password" as written in the URL, only ever sent to a proxy */
static int nf_parse_url(const char *u, struct nf_url *o) {
    memset(o, 0, sizeof *o);
    if (!strncasecmp(u, "https://", 8)) { o->https = 1; u += 8; o->port = 443; } else if (!strncasecmp(u, "http://", 7)) { u += 7; o->port = 80; } else return -1;
    size_t hl = strcspn(u, "/?#"); const char *at = memchr(u, '@', hl); if (at) { if ((size_t) (at - u) < sizeof o->user) memcpy(o->user, u, (size_t) (at - u)); hl -= (size_t) (at + 1 - u); u = at + 1; }
    const char *c = memchr(u, ':', hl); size_t nl = c ? (size_t) (c - u) : hl;
    if (!nl || nl >= sizeof o->host || u[0] == '[') return -1;
    memcpy(o->host, u, nl);
    if (c) { long p = 0; for (const char *q = c + 1; q < u + hl; q++) { if (*q < '0' || *q > '9') return -1; p = p * 10 + (*q - '0'); if (p > 65535) return -1; } if (!p) return -1; o->port = (int) p; }
    const char *pa = u + hl; size_t pl = strcspn(pa, "#");
    if (*pa != '/') { o->path[0] = '/'; if (pl + 2 > sizeof o->path) return -1; memcpy(o->path + 1, pa, pl); o->path[pl + 1] = 0; }
    else { if (pl + 1 > sizeof o->path) return -1; memcpy(o->path, pa, pl); o->path[pl] = 0; }
    return 0;
}
struct nf_sink { int fd; char *buf; size_t n, cap; uint64_t total, expect; int show; int lastpct; uint64_t lastmb; };
static void nf_progress(struct nf_sink *s, int done) {
    if (!s->show) return;
    char l[96]; uint64_t mb = s->total >> 20;
    if (s->expect) { int pct = (int) (s->total * 100 / s->expect); if (!done && pct == s->lastpct && mb == s->lastmb) return; s->lastpct = pct; snprintf(l, sizeof l, "\r  %3d%%  %llu / %llu MiB ", pct, (unsigned long long) mb, (unsigned long long) (s->expect >> 20)); }
    else { if (!done && mb == s->lastmb) return; snprintf(l, sizeof l, "\r  %llu MiB ", (unsigned long long) mb); }
    s->lastmb = mb; host_write(2, l, strlen(l)); if (done) host_write(2, "\n", 1);
}
static int nf_sink_put(struct nf_sink *s, const unsigned char *p, size_t n) {
    if (s->fd >= 0) { while (n) { ssize_t w = host_write(s->fd, p, n); if (w < 0 && errno == EINTR) continue; if (w <= 0) { nf_err("write error", strerror(errno)); return -1; } p += w; n -= (size_t) w; s->total += (uint64_t) w; } nf_progress(s, 0); return 0; }
    if (s->total + n > (32u << 20)) { nf_err("answer", "too big (over 32 MiB)"); return -1; }
    if (s->n + n + 1 > s->cap) { size_t nc = s->cap ? s->cap : 1 << 16; while (nc < s->n + n + 1) nc *= 2; char *nb = realloc(s->buf, nc); if (!nb) return -1; s->buf = nb; s->cap = nc; }
    memcpy(s->buf + s->n, p, n); s->n += n; s->buf[s->n] = 0; s->total += n; return 0;
}
static void nf_close(void) { if (nf.fd >= 0) host_close(nf.fd); nf.fd = -1; }
/* is `host` listed in no_proxy?  "*" = every host; "example.com", ".example.com" and "*.example.com" = the domain and its subdomains */
static int nf_noproxy(const char *host) {
    const char *p = getenv("no_proxy"); if (!p) p = getenv("NO_PROXY"); if (!p) return 0;
    size_t hl = strlen(host);
    while (*p) {
        size_t l = strcspn(p, ", "); const char *q = p; p += l; p += strspn(p, ", ");
        if (l == 1 && *q == '*') return 1;
        if (l && *q == '*') { q++; l--; }
        if (l && *q == '.') { q++; l--; }
        if (l && l <= hl && !strncasecmp(q, host + hl - l, l) && (l == hl || host[hl - l - 1] == '.')) return 1;
    }
    return 0;
}
/* the proxy for `u` into *px: 1 = use it, 0 = connect directly (plain HTTP always does) */
static int nf_proxy(const struct nf_url *u, struct nf_url *px) {
    if (!u->https) return 0;
    const char *e = getenv("https_proxy"); if (!e || !*e) e = getenv("HTTPS_PROXY");
    if (!e || !*e || nf_noproxy(u->host)) return 0;
    char full[1024]; snprintf(full, sizeof full, "%s%s", strstr(e, "://") ? "" : "http://", e);
    return nf_parse_url(full, px) == 0 && !px->https;
}
static int nf_hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
/* "Proxy-Authorization: Basic ...\r\n" for the percent-encoded "name:password" of a proxy URL; empty without one.  cap >= 720 */
static void nf_proxy_auth(const char *user, char *out, size_t cap) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned char d[512]; size_t n = 0; out[0] = 0; if (!*user) return;
    for (const char *p = user; *p && n < sizeof d; p++) {
        int hi, lo;
        if (*p == '%' && (hi = nf_hex(p[1])) >= 0 && (lo = nf_hex(p[2])) >= 0) { d[n++] = (unsigned char) (hi << 4 | lo); p += 2; }
        else d[n++] = (unsigned char) *p;
    }
    size_t o = (size_t) snprintf(out, cap, "Proxy-Authorization: Basic ");
    for (size_t i = 0; i < n && o + 8 < cap; i += 3) {
        uint32_t v = (uint32_t) d[i] << 16 | (i + 1 < n ? (uint32_t) d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
        out[o++] = t[v >> 18]; out[o++] = t[(v >> 12) & 63]; out[o++] = i + 1 < n ? t[(v >> 6) & 63] : '='; out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    snprintf(out + o, cap - o, "\r\n");
}
/* one GET.  Returns 0 = done, 1 = redirect (*loc), -1 = error */
static int nf_has(const char *h, const char *w) { size_t n = strlen(w); for (; *h; h++) if (!strncasecmp(h, w, n)) return 1; return 0; }   /* case-insensitive strstr */
static int nf_got_status;                                 /* set once a status line arrived: after that a failure is not retried */
static int nf_get_once(const struct nf_url *u, struct nf_sink *sk, char *loc, size_t locsz) {
    unsigned char ip[4]; struct nf_url px; int proxy = nf_proxy(u, &px); char auth[720] = ""; if (proxy) nf_proxy_auth(px.user, auth, sizeof auth);
    nf_got_status = 0; nf.fd = -1; nf.tls = 0; nf.eof = 0; nf.pp = nf.pl = 0; nf.cenc = nf.senc = 0; nf.cseq = nf.sseq = 0; nf.hsl = 0;
    if (nf_resolve(proxy ? px.host : u->host, ip) < 0) { nf_err("cannot resolve", proxy ? px.host : u->host); return -1; }
    nf.fd = nf_tcp(ip, proxy ? px.port : u->port); if (nf.fd < 0) { nf_err("cannot connect to", proxy ? px.host : u->host); return -1; }
    if (proxy) {
        char rq[1400]; int n = snprintf(rq, sizeof rq, "CONNECT %s:%d HTTP/1.1\r\nHost: %s:%d\r\n%s\r\n", u->host, u->port, u->host, u->port, auth);
        char l[512]; int code = 0;
        if (nf_sendall(nf.fd, rq, (size_t) n) || nf_line(l, sizeof l) || sscanf(l, "HTTP/%*s %d", &code) != 1) { nf_err("proxy", "no answer"); nf_close(); return -1; }
        if (code != 200) { nf_got_status = 1; char m[64]; snprintf(m, sizeof m, "the proxy refused the connection (HTTP %d)", code); nf_err(m, NULL); nf_close(); return -1; }
        while (nf_line(l, sizeof l) == 0 && *l) ;
        nf.pp = nf.pl = 0;
    }
    if (u->https) { nf.tls = 1; if (tls_handshake(u->host)) { nf_close(); return -1; } }
    char rq[2400]; int dp = (u->https ? u->port == 443 : u->port == 80);
    int n = snprintf(rq, sizeof rq, "GET %s HTTP/1.1\r\nHost: %s", u->path, u->host); if (!dp) n += snprintf(rq + n, sizeof rq - (size_t) n, ":%d", u->port);
    n += snprintf(rq + n, sizeof rq - (size_t) n, "\r\nUser-Agent: pemu\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n");
    if (n <= 0 || (size_t) n >= sizeof rq || nf_write(rq, (size_t) n)) { nf_err("send failed", NULL); nf_close(); return -1; }
    char l[4096]; int code = 0, chunked = 0, rc = -1; long long clen = -1;
    if (nf_line(l, sizeof l) || sscanf(l, "HTTP/%*s %d", &code) != 1) { nf_err("no HTTP answer", NULL); goto out; }
    loc[0] = 0; nf_got_status = 1;
    for (;;) {
        if (nf_line(l, sizeof l)) { nf_err("the answer ended in the headers", NULL); goto out; }
        if (!*l) break;
        if (!strncasecmp(l, "content-length:", 15)) clen = strtoll(l + 15, NULL, 10);
        else if (!strncasecmp(l, "transfer-encoding:", 18) && nf_has(l + 18, "chunked")) chunked = 1;
        else if (!strncasecmp(l, "location:", 9)) { const char *v = l + 9 + strspn(l + 9, " \t"); snprintf(loc, locsz, "%s", v); }
        else if (!strncasecmp(l, "content-encoding:", 17) && !nf_has(l + 17, "identity")) { nf_err("the server compressed the answer (not supported)", NULL); goto out; }
    }
    if (code >= 300 && code < 400 && code != 304 && *loc) { rc = 1; goto out; }
    if (code < 200 || code >= 300) { char m[64]; snprintf(m, sizeof m, "HTTP error %d", code); nf_err(m, u->host); goto out; }
    sk->expect = clen > 0 && !chunked ? (uint64_t) clen : 0;
    {
        static unsigned char b[1 << 16];
        if (chunked) {
            for (;;) {
                if (nf_line(l, sizeof l)) { nf_err("truncated chunked answer", NULL); goto out; }
                unsigned long long cs = strtoull(l, NULL, 16); if (!cs) break;
                while (cs) { ssize_t r = nf_read(b, cs < sizeof b ? (size_t) cs : sizeof b); if (r <= 0) { nf_err("truncated chunked answer", NULL); goto out; } if (nf_sink_put(sk, b, (size_t) r)) goto out; cs -= (unsigned long long) r; }
                if (nf_line(l, sizeof l)) goto out;                                    /* the CRLF after the chunk */
            }
        } else {
            uint64_t got = 0;
            for (;;) {
                size_t want = sizeof b; if (clen >= 0 && (uint64_t) clen - got < want) want = (size_t) ((uint64_t) clen - got);
                if (!want) break;
                ssize_t r = nf_read(b, want); if (r < 0) { nf_err("receive error", NULL); goto out; } if (r == 0) break;
                if (nf_sink_put(sk, b, (size_t) r)) goto out;
                got += (uint64_t) r;
            }
            if (clen >= 0 && got != (uint64_t) clen) { nf_err("the download was cut short", NULL); goto out; }
        }
        rc = 0;
    }
out:
    nf_close(); return rc;
}
static int fetch_url(const char *url, const char *out, char **buf, size_t *len) {
    struct nf_sink sk; memset(&sk, 0, sizeof sk); sk.fd = -1; sk.lastpct = -1; sk.lastmb = ~0ull;
    char cur[2400]; snprintf(cur, sizeof cur, "%s", url);
    if (out) { sk.fd = host_open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (sk.fd < 0) { nf_err(out, strerror(errno)); return -1; } sk.show = 1; }
    int rc = -1;
    for (int hop = 0; hop <= 8; hop++) {
        struct nf_url u; if (nf_parse_url(cur, &u)) { nf_err("unsupported URL", cur); break; }
        char loc[2048]; int r = -1;
        for (int attempt = 0; attempt < 3; attempt++) {                              /* --retry 2: only a connection that did not even deliver a status line is repeated */
            sk.total = 0; sk.n = 0; if (sk.fd >= 0) { host_syscall_e(HOP_ftruncate, sk.fd, 0); host_lseek(sk.fd, 0, SEEK_SET); }
            r = nf_get_once(&u, &sk, loc, sizeof loc); if (r >= 0 || nf_got_status) break;
        }
        if (r < 0) break;
        if (r == 0) { rc = 0; break; }
        if (u.https && !strncasecmp(loc, "http://", 7)) { nf_err("refusing a redirect from https to http", NULL); break; }
        if (loc[0] == '/') { char o[2400]; snprintf(o, sizeof o, "%s://%s:%d%s", u.https ? "https" : "http", u.host, u.port, loc); snprintf(cur, sizeof cur, "%s", o); }
        else if (!strncasecmp(loc, "http://", 7) || !strncasecmp(loc, "https://", 8)) snprintf(cur, sizeof cur, "%s", loc);
        else { char o[2400]; char *sl = strrchr(u.path, '/'); int k = sl ? (int) (sl - u.path) + 1 : 1; snprintf(o, sizeof o, "%s://%s:%d%.*s%s", u.https ? "https" : "http", u.host, u.port, k, u.path, loc); snprintf(cur, sizeof cur, "%s", o); }
        if (hop == 8) nf_err("too many redirects", NULL);
    }
    if (sk.fd >= 0) { if (rc == 0) nf_progress(&sk, 1); host_close(sk.fd); }
    if (rc == 0 && !out) { if (!sk.buf) { sk.buf = malloc(1); if (!sk.buf) return -1; sk.buf[0] = 0; } *buf = sk.buf; *len = sk.n; return 0; }
    if (rc != 0) free(sk.buf);
    return rc;
}
