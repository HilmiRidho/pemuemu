#!/usr/bin/env python3
"""tests/guests/mksquashfs_min.py - a small SquashFS 4.0 writer for the tests of src/proot/squashfs.inc.h and of the snapd support (loopdev.inc.h).
mksquashfs is not assumed to be installed; this writes the same on-disk format (superblock, data blocks, fragments, inode / directory / fragment / id tables)
with the features the reader has to handle: sparse blocks, fragments, hard links (extended inodes), symbolic links, FIFOs, directories with several headers,
compressed metadata blocks, stored blocks, and the compressions Python has (zlib = "gzip", xz).

usage:  mksquashfs_min.py OUT.snap [--comp none|gzip|xz|xzbcj] [--bs 4096] [--pad]   writes the test tree (see TREE) and prints its manifest to stdout
        (one line per entry: "<type> <path> <mode octal> <size> <sha256 | target>")."""
import hashlib, lzma, struct, sys, zlib

META = 8192
COMP_ID = {"none": 1, "gzip": 1, "xz": 4, "xzbcj": 4}


def pseudo(n, seed):
    """deterministic data: half compressible, half noise"""
    out = bytearray()
    x = seed * 2654435761 & 0xFFFFFFFF
    while len(out) < n:
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        if (x >> 8) & 1:
            out += bytes([65 + (x >> 4) % 20]) * (1 + (x >> 12) % 40)
        else:
            out += struct.pack("<I", x * 2654435761 & 0xFFFFFFFF)
    return bytes(out[:n])


def tree(bs):
    t = []                                     # (path, kind, mode, payload)   kind: d f l p h(ardlink to payload path)
    def d(p, m=0o755): t.append((p, "d", m, None))
    def f(p, data, m=0o644): t.append((p, "f", m, data))
    def l(p, target): t.append((p, "l", 0o777, target))
    d("/"); d("/bin"); d("/meta"); d("/lib"); d("/d1"); d("/d1/d2"); d("/d1/d2/d3"); d("/many"); d("/ro", 0o555)
    f("/hello.txt", b"hello snap\n")
    f("/empty", b"")
    f("/big.bin", pseudo(300000, 1))
    z = bytearray(pseudo(3 * bs + 100, 2)); z[bs:2 * bs] = bytes(bs)          # a block of zeros in the middle: stored sparse
    f("/zeros.bin", bytes(z))
    f("/exact.bin", pseudo(2 * bs, 3))
    f("/bin/run", b"#!/bin/sh\necho hi\n", 0o755)
    f("/suid", b"\x7fELF-not-really", 0o4755)
    f("/meta/snap.yaml", b"name: demo\nversion: '1'\napps:\n  demo:\n    command: bin/run\n")
    f("/d1/d2/d3/deep.txt", b"deep\n" * 50)
    f("/ro/x", b"read-only dir\n")
    l("/lib/link", "../hello.txt"); l("/abs", "/etc/os-release")
    t.append(("/hl1", "f", 0o644, b"shared content\n" * 100)); t.append(("/hl2", "h", 0o644, "/hl1"))
    t.append(("/pipe", "p", 0o644, None))
    for i in range(300): f("/many/f%03d" % i, ("file %d\n" % i).encode())
    return t


class Writer:
    def __init__(self, comp, bs):
        self.comp, self.bs = comp, bs
        self.out = bytearray(96)               # superblock goes here at the end
        self.frag_blocks = []                   # (start, sizeword) of the written fragment blocks
        self.frag_cur = bytearray()
        self.frags = []

    def compress(self, data):
        """-> (bytes, stored?)"""
        if self.comp == "none":
            return data, True
        if self.comp == "gzip":
            c = zlib.compress(data, 9)
        elif self.comp == "xz":
            c = lzma.compress(data, format=lzma.FORMAT_XZ, check=lzma.CHECK_CRC32, preset=6)
        else:
            c = lzma.compress(data, format=lzma.FORMAT_XZ, check=lzma.CHECK_CRC32,
                              filters=[{"id": lzma.FILTER_X86}, {"id": lzma.FILTER_LZMA2, "preset": 6}])
        return (c, False) if len(c) < len(data) else (data, True)

    def meta(self, stream, allow_compress=True):
        """metadata blocks of a byte stream: returns (bytes, [start offset of each block relative to the beginning])"""
        out, starts = bytearray(), []
        for i in range(0, max(len(stream), 1), META):
            blk = stream[i:i + META]
            c, stored = self.compress(blk) if allow_compress else (blk, True)
            starts.append(len(out))
            out += struct.pack("<H", len(c) | (0x8000 if stored else 0)) + c
        return bytes(out), starts

    def data_block(self, blk):
        c, stored = self.compress(blk)
        word = len(c) | ((1 << 24) if stored else 0)
        return c, word

    def flush_frag(self):
        if not self.frag_cur:
            return
        c, word = self.data_block(bytes(self.frag_cur))
        self.frags.append((len(self.out), word)); self.out += c; self.frag_cur = bytearray()

    def add_file(self, data):
        """write a file's data; returns (start, blocklist, frag index, frag offset)"""
        bs = self.bs
        start = len(self.out); words = []
        nfull = len(data) // bs
        tail = data[nfull * bs:]
        for i in range(nfull):
            blk = data[i * bs:(i + 1) * bs]
            if not any(blk):
                words.append(0); continue                                  # sparse
            c, w = self.data_block(blk); self.out += c; words.append(w)
        fi, fo = 0xFFFFFFFF, 0
        if tail:
            if len(self.frag_cur) + len(tail) > bs:
                self.flush_frag()
            fi, fo = len(self.frags), len(self.frag_cur)
            self.frag_cur += tail
        return start, words, fi, fo


def build(comp, bs, pad=False):
    w = Writer(comp, bs)
    ents = tree(bs)
    by_path = {p: i for i, (p, *_ ) in enumerate(ents)}
    # data first
    files = {}
    for p, k, m, pl in ents:
        if k == "f":
            files[p] = (w.add_file(pl), len(pl))
    w.flush_frag()
    # children of each directory
    kids = {}
    for p, k, m, pl in ents:
        if p != "/":
            par = p.rsplit("/", 1)[0] or "/"
            kids.setdefault(par, []).append(p)
    for v in kids.values():
        v.sort(key=lambda s: s.rsplit("/", 1)[1].encode())
    # inode numbers: children before parents is not required; number in tree order, root last of the directories
    num = {}
    n = 0
    for p, *_ in ents:
        n += 1; num[p] = n
    link_target = {p: pl for p, k, m, pl in ents if k == "h"}
    ino_of = {p: num[link_target.get(p, p)] for p in num}
    kind_of = {p: k for p, k, *_ in ents}
    # which regular files have several names -> extended inode
    nlinks = {}
    for p in num:
        nlinks[ino_of[p]] = nlinks.get(ino_of[p], 0) + 1
    # directory table first: stored (uncompressed) metadata blocks, so a directory's position is known without compressing
    # sizes of the inodes: fixed except for block lists, so lay the inode stream out first (positions only), then fill in
    order = [p for p, k, *_ in ents if k != "h"]
    def isz(p):
        k = kind_of[p]
        if k == "d": return 16 + 16
        if k == "f":
            (start, words, fi, fo), size = files[p]
            return (16 + 40 if nlinks[ino_of[p]] > 1 else 16 + 16) + 4 * len(words)
        if k == "l": return 16 + 8 + len(link_target_of[p]) if False else 16 + 8 + len(lnk[p])
        return 16 + 4
    lnk = {p: pl.encode() for p, k, m, pl in ents if k == "l"}
    link_target_of = lnk
    pos, ipos = 0, {}
    for p in order:
        ipos[p] = pos; pos += isz(p)
    # the directory stream (needs inode references = compressed positions of the inode blocks, known only after the inode table is compressed).
    # Circular, so: compress the inode table twice - the first time with zero directory positions (the sizes do not change) to learn the block starts.
    def dir_stream(iref):
        ds, dpos = bytearray(), {}
        for p in order:
            if kind_of[p] != "d":
                continue
            dpos[p] = len(ds)
            lst = bytearray()
            cs = kids.get(p, [])
            i = 0
            while i < len(cs):
                grp = [cs[i]]
                blk = iref(cs[i]) >> 16
                j = i + 1
                while j < len(cs) and len(grp) < 256 and (iref(cs[j]) >> 16) == blk:
                    grp.append(cs[j]); j += 1
                base = ino_of[grp[0]]
                lst += struct.pack("<III", len(grp) - 1, blk, base)
                for c in grp:
                    nm = c.rsplit("/", 1)[1].encode()
                    t = {"d": 1, "f": 2, "h": 2, "l": 3, "p": 6}[kind_of[c]]
                    lst += struct.pack("<HhHH", iref(c) & 0xFFFF, ino_of[c] - base, t, len(nm) - 1) + nm
                i = j
            ds += lst
            dpos[p] = (dpos[p], len(lst))
        return bytes(ds), dpos

    def inode_stream(dstart_of, parent_of):
        s = bytearray()
        for p in order:
            k = kind_of[p]
            mode = [m for q, kk, m, pl in ents if q == p][0]
            ino = ino_of[p]
            if k == "d":
                typ = 1; base = struct.pack("<HHHHII", typ, mode, 0, 0, 1700000000, ino)
                off, size = dstart_of[p]
                blk, o = divmod(off, META)
                s += base + struct.pack("<IIHHI", blk * (META + 2), 2 + len(kids.get(p, [])), size + 3, o, ino_of[parent_of[p]])
            elif k == "f":
                (start, words, fi, fo), size = files[p]
                if nlinks[ino] > 1:
                    s += struct.pack("<HHHHII", 9, mode, 0, 0, 1700000000, ino) + struct.pack("<QQQIIIII", start, size, 0, nlinks[ino], fi, fo, 0xFFFFFFFF, 0)[:40]
                else:
                    s += struct.pack("<HHHHII", 2, mode, 0, 0, 1700000000, ino) + struct.pack("<IIII", start, fi, fo, size)
                s += b"".join(struct.pack("<I", x) for x in words)
            elif k == "l":
                s += struct.pack("<HHHHII", 3, mode, 0, 0, 1700000000, ino) + struct.pack("<II", 1, len(lnk[p])) + lnk[p]
            elif k == "p":
                s += struct.pack("<HHHHII", 6, mode, 0, 0, 1700000000, ino) + struct.pack("<I", 1)
        return bytes(s)

    parent_of = {p: (p.rsplit("/", 1)[0] or "/") for p in order if p != "/"}; parent_of["/"] = "/"
    # pass 1: zero positions
    zero_d = {p: (0, 0) for p in order if kind_of[p] == "d"}
    # the directory sizes are needed in the inode (size field), so compute the stream with fake irefs first
    ds0, dpos0 = dir_stream(lambda p: 0)
    # sizes of listings do not depend on the references except through the grouping by block; the grouping depends on the references: iterate
    iref_tab = {p: 0 for p in order}
    for _ in range(6):
        ds, dpos = dir_stream(lambda p, t=iref_tab: t[p if p in t else link_target[p]])
        ist = inode_stream(dpos, parent_of)
        ib, istarts = w.meta(ist)
        new = {}
        for p in order:
            blk, off = divmod(ipos[p], META)
            new[p] = (istarts[blk] << 16) | off
        if new == iref_tab:
            break
        iref_tab = new
    else:
        raise SystemExit("directory / inode layout does not settle")
    dblocks, _ = w.meta(ds, allow_compress=False)
    t_ino = len(w.out); w.out += ib
    t_dir = len(w.out); w.out += dblocks
    # fragment table
    fent = b"".join(struct.pack("<QII", s, sw, 0) for s, sw in w.frags)
    fb, fstarts = w.meta(fent) if fent else (b"", [])
    t_frag = len(w.out)
    base = t_frag; w.out += fb
    t_frag = len(w.out); w.out += b"".join(struct.pack("<Q", base + s) for s in fstarts)
    # id table: one id (0)
    idb, idstarts = w.meta(struct.pack("<I", 0))
    base = len(w.out); w.out += idb
    t_id = len(w.out); w.out += struct.pack("<Q", base + idstarts[0])
    used = len(w.out)
    if pad:
        w.out += bytes((-len(w.out)) % 4096)
    flags = 0x2 | (0x1 if comp == "none" else 0) | 0x10 * 0 | 0x8 * (1 if comp == "none" else 0)
    rootref = iref_tab["/"]
    sb = struct.pack("<IIIIIHHHHHHQQQQQQQQ", 0x73717368, len(order), 1700000000, bs, len(w.frags), COMP_ID[comp],
                     bs.bit_length() - 1, flags, 1, 4, 0, rootref, used, t_id, 0xFFFFFFFFFFFFFFFF, t_ino, t_dir, t_frag, 0xFFFFFFFFFFFFFFFF)
    w.out[0:96] = sb
    return bytes(w.out), ents


def manifest(ents):
    lines = []
    for p, k, m, pl in ents:
        if k == "d": lines.append("d %s %o 0 -" % (p, m))
        elif k == "f": lines.append("f %s %o %d %s" % (p, m, len(pl), hashlib.sha256(pl).hexdigest()))
        elif k == "h": lines.append("h %s %o 0 %s" % (p, m, pl))
        elif k == "l": lines.append("l %s %o 0 %s" % (p, m, pl))
        else: lines.append("p %s %o 0 -" % (p, m))
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    a = sys.argv[1:]
    out = a[0]; comp = "gzip"; bs = 4096; pad = "--pad" in a
    if "--comp" in a: comp = a[a.index("--comp") + 1]
    if "--bs" in a: bs = int(a[a.index("--bs") + 1])
    img, ents = build(comp, bs, pad)
    open(out, "wb").write(img)
    sys.stdout.write(manifest(ents))
