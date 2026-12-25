/* src/proot/bios.inc.h - the firmware view of a rootfs: /sys/firmware/efi, the SMBIOS tables and /sys/class/dmi/id. Fragment of proot.h (not self-contained).
 * SPDX-License-Identifier: Apache-2.0
 *
 * The firmware file is only READ: nothing of it runs, so there are no boot services, no ACPI tables, no memory map and no EFI variables (efivars is empty).
 * On by default with the identity of firmware/OVMF.fd (bios_default.inc.h); --bios FILE takes another OVMF build, --bios none switches it off.
 * The files are real ones in a session directory, bound over the host's /sys paths, so a re-exec'd pemu gets them with the other binds. */
#include "bios_default.inc.h"
static const char *bios_arg;                            /* --bios: NULL = built in, "none" = off, else a firmware file */
static char bios_base[PATH_MAX];                        /* "<tmp>/.pemu-bios-<uid>-<pid>"; "" = nothing made */

/* SMBIOS type 0 of length 0x1a with its three strings (vendor, version, date) -> rec; returns its length, 0 = not found */
static size_t bios_find(const unsigned char *b, size_t n, unsigned char *rec, size_t max) {
    for (size_t i = 0; i + 27 < n; i++) {
        if (b[i] || b[i + 1] != 0x1a || b[i + 4] != 1 || b[i + 5] != 2 || b[i + 8] != 3) continue;
        size_t j = i + 26; int k;
        for (k = 0; k < 3; k++) {
            size_t e = j; while (e < n && e - j < 64 && b[e] >= 32 && b[e] <= 126) e++;
            if (e == j || e >= n || b[e]) break;
            j = e + 1;
        }
        if (k == 3 && j - i + 1 <= max) { memcpy(rec, b + i, j - i); rec[j - i] = 0; return j - i + 1; }
    }
    return 0;
}
/* the record from an OVMF image: stored plainly, or inside its LZMA-compressed firmware volume */
static size_t bios_load(const char *path, unsigned char *rec, size_t max) {
    static const unsigned char guid[16] = { 0x98, 0x58, 0x4e, 0xee, 0x14, 0x39, 0x59, 0x42, 0x9d, 0x6e, 0xdc, 0x7b, 0xd7, 0x94, 0x03, 0xcf };
    const size_t fmax = 16u << 20, umax = 64u << 20;
    int fd = host_open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    unsigned char *f = malloc(fmax), *u = NULL; size_t n = 0, got = 0; ssize_t r;
    while (f && n < fmax && (r = host_read(fd, f + n, fmax - n)) > 0) n += (size_t) r;
    host_close(fd);
    if (f) got = bios_find(f, n, rec, max);
    for (size_t i = 4; f && !got && i + 20 <= n; i++) {
        if (memcmp(f + i, guid, 16)) continue;
        const unsigned char *s = f + i - 4;             /* EFI_GUID_DEFINED_SECTION: size[3] type guid[16] data offset[2] */
        size_t size = s[0] | (size_t) s[1] << 8 | (size_t) s[2] << 16, off = s[20] | (size_t) s[21] << 8;
        if (s[3] != 2 || off >= size || size > n - (i - 4)) continue;
        struct decomp *d; const char *why;
        if (dec_open_mem(s + off, size - off, 0, &d, &why) != 0) continue;
        if (d->kind != PD_RAW && (u = malloc(umax)) != NULL) {
            size_t ul = 0; long c;
            while (ul < umax && (c = dec_read(d, u + ul, umax - ul)) > 0) ul += (size_t) c;
            got = bios_find(u, ul, rec, max);
        }
        dec_close(d);
    }
    free(u); free(f);
    return got;
}
static int bios_put(const char *rel, const void *data, size_t n) {
    char p[PATH_MAX + 64]; snprintf(p, sizeof p, "%s/%s", bios_base, rel);
    int fd = host_open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0444);
    if (fd < 0) return -1;
    int ok = host_write(fd, data, n) == (ssize_t) n;
    host_close(fd);
    return ok ? 0 : -1;
}
static void bios_cleanup(pid_t owner) {
    if (owner == host_getpid() && bios_base[0]) { fuse_rmrf(bios_base); bios_base[0] = 0; }
}
static pid_t bios_owner;
/* called by core_finish() of the launching pemu, after the default binds; -1 = a --bios file that cannot be used */
static int bios_setup(void) {
    unsigned char rec[256]; size_t n;
    if (bios_arg && !strcmp(bios_arg, "none")) return 0;
    if (!bios_arg) { n = sizeof bios_default; memcpy(rec, bios_default, n); }
    else if (!(n = bios_load(bios_arg, rec, sizeof rec))) { core_note(PEMU_ERROR, "--bios %s: cannot read an OVMF BIOS record from it", bios_arg); return -1; }
    for (int i = 0; i < npb; i++) {                     /* the user's own -b under /sys wins */
        const char *g = core_pb[i].g ? core_pb[i].g : core_pb[i].h;
        if (!strncmp(g, "/sys", 4) && (!g[4] || g[4] == '/')) return 0;
    }
    if (ses_dir("bios", bios_base, sizeof bios_base) != 0) { bios_base[0] = 0; core_note(PEMU_WARNING, "no temporary directory: no firmware files in /sys"); return 0; }
    bios_owner = host_getpid();
    static const char *const dirs[] = { "firmware", "firmware/efi", "firmware/efi/efivars", "firmware/dmi", "firmware/dmi/tables", "class", "class/id" };
    char p[PATH_MAX + 64];
    for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) { snprintf(p, sizeof p, "%s/%s", bios_base, dirs[i]); host_mkdir(p, 0755); }

    /* DMI: the type 0 record and the end-of-table record; _SM3_ entry point of SMBIOS 2.8 (the table address is unknown without a boot: 0) */
    unsigned char dmi[sizeof rec + 6], ep[24] = { '_', 'S', 'M', '3', '_', 0, 24, 2, 8, 0, 1 };
    static const unsigned char end[6] = { 127, 4, 0, 0x7f, 0, 0 };
    memcpy(dmi, rec, n); memcpy(dmi + n, end, 6);
    size_t dl = n + 6;
    ep[12] = (unsigned char) dl; ep[13] = (unsigned char) (dl >> 8);
    unsigned sum = 0; for (int i = 0; i < 24; i++) sum += ep[i];
    ep[5] = (unsigned char) (0u - sum);
    int bad = bios_put("firmware/efi/fw_platform_size", "64\n", 3) | bios_put("firmware/dmi/tables/DMI", dmi, dl) | bios_put("firmware/dmi/tables/smbios_entry_point", ep, 24);

    const char *vendor = (const char *) rec + 26, *ver = vendor + strlen(vendor) + 1, *date = ver + strlen(ver) + 1;
    char t[272], squeezed[72]; int l;
    l = snprintf(t, sizeof t, "%s\n", vendor); bad |= bios_put("class/id/bios_vendor", t, (size_t) l);
    l = snprintf(t, sizeof t, "%s\n", ver); bad |= bios_put("class/id/bios_version", t, (size_t) l);
    l = snprintf(t, sizeof t, "%s\n", date); bad |= bios_put("class/id/bios_date", t, (size_t) l);
    /* BIOS release (offsets 0x14/0x15) and EC firmware release (0x16/0x17): as the kernel, no file when both are 0xff */
    char br[8] = "", efr[8] = "";
    if (rec[1] > 0x15 && (rec[0x14] != 0xff || rec[0x15] != 0xff)) {
        snprintf(br, sizeof br, "%u.%u", rec[0x14], rec[0x15]);
        l = snprintf(t, sizeof t, "%s\n", br); bad |= bios_put("class/id/bios_release", t, (size_t) l);
    }
    if (rec[1] > 0x17 && (rec[0x16] != 0xff || rec[0x17] != 0xff)) {
        snprintf(efr, sizeof efr, "%u.%u", rec[0x16], rec[0x17]);
        l = snprintf(t, sizeof t, "%s\n", efr); bad |= bios_put("class/id/ec_firmware_release", t, (size_t) l);
    }
    /* modalias as drivers/firmware/dmi-id.c: printable characters only, no space or ':' */
    const char *const mv[] = { vendor, ver, date, br, efr }, *const mk[] = { "bvn", "bvr", "bd", "br", "efr" };
    char mod[264]; size_t o = (size_t) snprintf(mod, sizeof mod, "dmi:");
    for (int i = 0; i < 5; i++) {
        if (!mv[i][0]) continue;
        size_t q = 0; for (const char *c = mv[i]; *c && q < sizeof squeezed - 1; c++) if (*c > ' ' && *c != ':') squeezed[q++] = *c;
        squeezed[q] = 0;
        o += (size_t) snprintf(mod + o, sizeof mod - o, "%s%s:", mk[i], squeezed);
    }
    l = snprintf(t, sizeof t, "%s\n", mod); bad |= bios_put("class/id/modalias", t, (size_t) l);
    char ue[272]; l = snprintf(ue, sizeof ue, "MODALIAS=%s", t); bad |= bios_put("class/id/uevent", ue, (size_t) l);
    if (bad) { core_note(PEMU_WARNING, "could not write the firmware files: /sys stays the host's"); return 0; }

    static const char *const at[][2] = { { "firmware", "/sys/firmware" }, { "class", "/sys/class/dmi" }, { "class", "/sys/devices/virtual/dmi" } };
    for (unsigned i = 0; i < 3; i++) { snprintf(p, sizeof p, "%s/%s", bios_base, at[i][0]); add_bind(p, at[i][1]); }
    return 0;
}
