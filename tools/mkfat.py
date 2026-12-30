#!/usr/bin/env python3
# mkfat.py - a small FAT16/FAT32 image maker, written from Microsoft's public
# FAT specification ("FAT: General Overview of On-Disk Format", fatgen103) and
# nothing else. No GPL source was read. It exists only so the ShackBox card
# tests (firmware/src/tests/test_*.c) can run where mkfs.vfat / fsck.fat are
# not installed: it stands in for exactly the two commands those tests shell
# out to, and the tests read the images back with our own fat.c, so a wrong
# image is caught at once.
#
# It is a plain super-floppy image (no partition table), 512-byte sectors,
# two FATs, the geometry from the fatgen103 pseudocode. It is NOT a general
# FAT tool: 8.3 upper-case names only (as fat.c itself allows), no long names,
# no timestamps of note. Use the real mkfs.vfat / fsck.fat when they exist;
# this is the fallback the test harness picks up only when they are missing.
#
#   mkfat.py mkfs  [-C] [-F 16|32] [-s SPC] FILE KB   (mkfs.vfat-compatible)
#   mkfat.py fsck  [-n] FILE                          (basic consistency check)
#   mkfat.py mkdir FILE PATH                          (nested folders, 8.3)
#   mkfat.py put   FILE SRC DESTPATH                  (a file into a folder)
#
# The mkfs form also accepts the raw "mkfs.vfat" flag order the tests use,
# e.g.  mkfat.py mkfs -C -F 16 card.img 16384 .

import struct
import sys

SEC = 512


def _ceil_div(a, b):
    return (a + b - 1) // b


class Fat:
    def __init__(self, data):
        self.d = bytearray(data)
        b = self.d
        self.bps = struct.unpack_from("<H", b, 11)[0]
        self.spc = b[13]
        self.rsvd = struct.unpack_from("<H", b, 14)[0]
        self.nfat = b[16]
        self.root_ent = struct.unpack_from("<H", b, 17)[0]
        tot16 = struct.unpack_from("<H", b, 19)[0]
        tot32 = struct.unpack_from("<I", b, 32)[0]
        self.total = tot16 if tot16 else tot32
        fsz16 = struct.unpack_from("<H", b, 22)[0]
        fsz32 = struct.unpack_from("<I", b, 36)[0]
        self.fatsz = fsz16 if fsz16 else fsz32
        self.root_dir_secs = _ceil_div(self.root_ent * 32, self.bps)
        self.first_data = self.rsvd + self.nfat * self.fatsz + self.root_dir_secs
        clusters = (self.total - self.first_data) // self.spc
        self.fat32 = clusters >= 65525
        self.clusters = clusters
        if self.fat32:
            self.root_cluster = struct.unpack_from("<I", b, 44)[0]

    # ---- FAT entry access ----
    def _fat_off(self, n):
        return self.rsvd * self.bps + (n * 4 if self.fat32 else n * 2)

    def get_fat(self, n):
        o = self._fat_off(n)
        if self.fat32:
            return struct.unpack_from("<I", self.d, o)[0] & 0x0FFFFFFF
        return struct.unpack_from("<H", self.d, o)[0]

    def set_fat(self, n, v):
        for f in range(self.nfat):
            o = self.rsvd * self.bps + f * self.fatsz * self.bps + \
                (n * 4 if self.fat32 else n * 2)
            if self.fat32:
                cur = struct.unpack_from("<I", self.d, o)[0] & 0xF0000000
                struct.pack_into("<I", self.d, o, cur | (v & 0x0FFFFFFF))
            else:
                struct.pack_into("<H", self.d, o, v & 0xFFFF)

    def eoc(self):
        return 0x0FFFFFFF if self.fat32 else 0xFFFF

    def is_eoc(self, v):
        return v >= (0x0FFFFFF8 if self.fat32 else 0xFFF8)

    def alloc(self):
        for n in range(2, self.clusters + 2):
            if self.get_fat(n) == 0:
                self.set_fat(n, self.eoc())
                return n
        raise RuntimeError("image full")

    def cluster_lba(self, n):
        return self.first_data + (n - 2) * self.spc

    def cluster_bytes(self):
        return self.spc * self.bps

    def _sec(self, lba):
        return self.d[lba * self.bps: (lba + 1) * self.bps]

    def read_cluster(self, n):
        o = self.cluster_lba(n) * self.bps
        return self.d[o: o + self.cluster_bytes()]

    def write_cluster(self, n, buf):
        o = self.cluster_lba(n) * self.bps
        cb = self.cluster_bytes()
        b = bytearray(cb)
        b[: len(buf)] = buf[:cb]
        self.d[o: o + cb] = b

    # ---- directories (root + subdirs) ----
    def root_dir_region(self):
        # (list_of_lba_sectors) for FAT16 fixed root, or cluster chain FAT32
        if self.fat32:
            return self._chain_secs(self.root_cluster)
        start = self.rsvd + self.nfat * self.fatsz
        return list(range(start, start + self.root_dir_secs))

    def _chain(self, first):
        out = []
        n = first
        seen = 0
        while n and not self.is_eoc(n) and n >= 2:
            out.append(n)
            n = self.get_fat(n)
            seen += 1
            if seen > self.clusters + 2:
                raise RuntimeError("fat loop")
        return out

    def _chain_secs(self, first):
        secs = []
        for c in self._chain(first):
            base = self.cluster_lba(c)
            secs.extend(range(base, base + self.spc))
        return secs

    def _dir_entries(self, secs):
        ents = []
        for s in secs:
            o = s * self.bps
            for e in range(0, self.bps, 32):
                ents.append((o + e, bytes(self.d[o + e: o + e + 32])))
        return ents

    def _find_free_slot(self, kind, first_cluster):
        # kind: 'root16' uses fixed sectors; else a cluster chain we may grow
        if kind == "root16":
            secs = self.root_dir_region()
        else:
            secs = self._chain_secs(first_cluster)
        for off, ent in self._dir_entries(secs):
            if ent[0] in (0x00, 0xE5):
                return off
        # grow a cluster chain (FAT32 root or any subdir)
        if kind == "root16":
            raise RuntimeError("root directory full")
        chain = self._chain(first_cluster)
        new = self.alloc()
        self.set_fat(chain[-1], new)
        self.write_cluster(new, bytearray(self.cluster_bytes()))
        return self.cluster_lba(new) * self.bps

    @staticmethod
    def _pack_name(name):
        name = name.upper()
        if name in (".", ".."):             # the dot entries are not base.ext
            return name.ljust(11).encode("ascii")
        if "." in name:
            base, ext = name.split(".", 1)
        else:
            base, ext = name, ""
        base = base[:8].ljust(8)
        ext = ext[:3].ljust(3)
        return (base + ext).encode("ascii")

    def _write_entry(self, off, name, attr, first_cluster, size):
        e = bytearray(32)
        e[0:11] = self._pack_name(name)
        e[11] = attr
        struct.pack_into("<H", e, 20, (first_cluster >> 16) & 0xFFFF)
        struct.pack_into("<H", e, 26, first_cluster & 0xFFFF)
        struct.pack_into("<I", e, 28, size)
        self.d[off: off + 32] = e

    def _lookup(self, kind, first_cluster, name):
        if kind == "root16":
            secs = self.root_dir_region()
        else:
            secs = self._chain_secs(first_cluster)
        want = self._pack_name(name)
        for off, ent in self._dir_entries(secs):
            if ent[0] in (0x00, 0xE5):
                continue
            if ent[11] & 0x0F == 0x0F:
                continue
            if ent[0:11] == want:
                attr = ent[11]
                fc = (struct.unpack_from("<H", ent, 20)[0] << 16) | \
                     struct.unpack_from("<H", ent, 26)[0]
                size = struct.unpack_from("<I", ent, 28)[0]
                return (off, attr, fc, size)
        return None

    def _root_kind(self):
        return ("root16", 0) if not self.fat32 else ("dir", self.root_cluster)

    def _walk(self, path):
        # return (kind, first_cluster) of the directory named by path parts
        kind, fc = self._root_kind()
        parts = [p for p in path.replace("\\", "/").split("/") if p]
        for p in parts:
            hit = self._lookup(kind, fc, p)
            if not hit or not (hit[1] & 0x10):
                raise RuntimeError("no such dir: %s" % p)
            kind, fc = "dir", hit[2]
        return kind, fc

    def mkdir_path(self, path):
        kind, fc = self._root_kind()
        parts = [p for p in path.replace("\\", "/").split("/") if p]
        for p in parts:
            hit = self._lookup(kind, fc, p)
            if hit:
                if not (hit[1] & 0x10):
                    raise RuntimeError("not a dir: %s" % p)
                kind, fc = "dir", hit[2]
                continue
            new = self.alloc()
            self.write_cluster(new, bytearray(self.cluster_bytes()))
            # "." and ".." in the new directory
            dot = self.cluster_lba(new) * self.bps
            self._write_entry(dot, ".", 0x10, new, 0)
            parent = 0 if (kind == "root16" or (self.fat32 and fc == self.root_cluster)) else fc
            self._write_entry(dot + 32, "..", 0x10, parent, 0)
            slot = self._find_free_slot(kind, fc)
            self._write_entry(slot, p, 0x10, new, 0)
            kind, fc = "dir", new
        return kind, fc

    def put_file(self, dirpath, name, data):
        kind, fc = self._walk(dirpath) if dirpath else self._root_kind()
        first = 0
        if len(data):
            clusters = []
            cb = self.cluster_bytes()
            for i in range(0, len(data), cb):
                c = self.alloc()
                self.write_cluster(c, data[i:i + cb])
                clusters.append(c)
            for i in range(len(clusters) - 1):
                self.set_fat(clusters[i], clusters[i + 1])
            self.set_fat(clusters[-1], self.eoc())
            first = clusters[0]
        slot = self._find_free_slot(kind, fc)
        self._write_entry(slot, name, 0x20, first, len(data))


def geometry(kb, fat_bits, spc):
    total = kb * 1024 // SEC
    nfat = 2
    if fat_bits == 32:
        rsvd = 32
        root_ent = 0
    else:
        rsvd = 1
        root_ent = 512
    root_dir_secs = _ceil_div(root_ent * 32, SEC)
    if spc is None:
        # pick the smallest power-of-two spc that lands in the right range
        for cand in (1, 2, 4, 8, 16, 32, 64):
            tmp1 = total - (rsvd + root_dir_secs)
            if fat_bits == 32:
                tmp2 = (256 * cand + nfat) // 2
            else:
                tmp2 = 256 * cand + nfat
            fatsz = _ceil_div(tmp1, tmp2)
            clusters = (total - (rsvd + nfat * fatsz + root_dir_secs)) // cand
            if fat_bits == 32 and clusters >= 65525:
                spc = cand
                break
            if fat_bits == 16 and 4085 <= clusters <= 65524:
                spc = cand
                break
        if spc is None:
            spc = 1
    tmp1 = total - (rsvd + root_dir_secs)
    if fat_bits == 32:
        tmp2 = (256 * spc + nfat) // 2
    else:
        tmp2 = 256 * spc + nfat
    fatsz = _ceil_div(tmp1, tmp2)
    return total, rsvd, nfat, root_ent, root_dir_secs, fatsz, spc


def make_boot(kb, fat_bits, spc, volid=0x12345678):
    total, rsvd, nfat, root_ent, root_dir_secs, fatsz, spc = \
        geometry(kb, fat_bits, spc)
    first_data = rsvd + nfat * fatsz + root_dir_secs
    clusters = (total - first_data) // spc
    is32 = clusters >= 65525
    img = bytearray(total * SEC)
    b = img
    b[0:3] = b"\xEB\x58\x90" if is32 else b"\xEB\x3C\x90"
    b[3:11] = b"MSWIN4.1"
    struct.pack_into("<H", b, 11, SEC)
    b[13] = spc
    struct.pack_into("<H", b, 14, rsvd)
    b[16] = nfat
    struct.pack_into("<H", b, 17, root_ent)
    if total < 0x10000 and not is32:
        struct.pack_into("<H", b, 19, total)
    else:
        struct.pack_into("<H", b, 19, 0)
        struct.pack_into("<I", b, 32, total)
    b[21] = 0xF8               # media
    struct.pack_into("<H", b, 24, 63)   # sectors/track
    struct.pack_into("<H", b, 26, 255)  # heads
    if is32:
        struct.pack_into("<H", b, 22, 0)
        struct.pack_into("<I", b, 36, fatsz)
        struct.pack_into("<I", b, 44, 2)      # root cluster
        struct.pack_into("<H", b, 48, 1)      # FSInfo sector
        struct.pack_into("<H", b, 50, 6)      # backup boot sector
        b[66] = 0x29
        struct.pack_into("<I", b, 67, volid & 0xFFFFFFFF)
        b[71:82] = b"NO NAME    "
        b[82:90] = b"FAT32   "
    else:
        struct.pack_into("<H", b, 22, fatsz)
        b[38] = 0x29
        struct.pack_into("<I", b, 39, volid & 0xFFFFFFFF)
        b[43:54] = b"NO NAME    "
        b[54:62] = (b"FAT16   " if fat_bits == 16 else b"FAT12   ")
    struct.pack_into("<H", b, 510, 0xAA55)

    def fat_byte_off(n):
        return rsvd * SEC + n * (4 if is32 else 2)
    for f in range(nfat):
        base = rsvd * SEC + f * fatsz * SEC
        if is32:
            struct.pack_into("<I", b, base + 0, 0x0FFFFF00 | 0xF8)
            struct.pack_into("<I", b, base + 4, 0x0FFFFFFF)
            struct.pack_into("<I", b, base + 8, 0x0FFFFFFF)  # root cluster EOC
        else:
            struct.pack_into("<H", b, base + 0, 0xFFF8)
            struct.pack_into("<H", b, base + 2, 0xFFFF)
    if is32:
        # FSInfo (sector 1 and backup at 7)
        for s in (1, 7):
            o = s * SEC
            struct.pack_into("<I", b, o + 0, 0x41615252)
            struct.pack_into("<I", b, o + 484, 0x61417272)
            struct.pack_into("<I", b, o + 488, 0xFFFFFFFF)
            struct.pack_into("<I", b, o + 492, 0xFFFFFFFF)
            struct.pack_into("<H", b, o + 510, 0xAA55)
        # backup boot at sector 6
        b[6 * SEC:7 * SEC] = b[0:SEC]
    return img


def cmd_mkfs(argv):
    fat_bits = 16
    spc = None
    volid = 0x12345678
    # mkfs.vfat flags that take a value we must skip (and -i, which we honor)
    takes_val = {"-n", "-S", "-R", "-r", "-f", "-h", "-b", "-m", "-M", "-l"}
    args = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "-F":
            fat_bits = int(argv[i + 1]); i += 1
        elif a == "-s":
            spc = int(argv[i + 1]); i += 1
        elif a == "-i":
            volid = int(argv[i + 1], 16); i += 1
        elif a in takes_val:
            i += 1  # skip this flag's value
        elif a.startswith("-"):
            pass  # a no-argument flag (-C, -I, -v, ...)
        else:
            args.append(a)
        i += 1
    if len(args) < 2:
        sys.stderr.write("mkfat mkfs: need FILE KB\n")
        return 2
    file, kb = args[0], int(args[1])
    img = make_boot(kb, fat_bits, spc, volid)
    with open(file, "wb") as fp:
        fp.write(img)
    return 0


def cmd_mkdir(argv):
    file, path = argv[0], argv[1]
    with open(file, "rb") as fp:
        fs = Fat(fp.read())
    fs.mkdir_path(path)
    with open(file, "wb") as fp:
        fp.write(fs.d)
    return 0


def cmd_put(argv):
    file, src, dest = argv[0], argv[1], argv[2]
    with open(file, "rb") as fp:
        fs = Fat(fp.read())
    with open(src, "rb") as fp:
        data = fp.read()
    dest = dest.replace("\\", "/")
    if "/" in dest:
        dirpath, name = dest.rsplit("/", 1)
    else:
        dirpath, name = "", dest
    if dirpath:
        fs.mkdir_path(dirpath)
    fs.put_file(dirpath, name, data)
    with open(file, "wb") as fp:
        fp.write(fs.d)
    return 0


def cmd_fsck(argv):
    # basic structural check: boot signature, both FATs equal, no cluster in
    # two chains, every directory entry's chain terminates. Lighter than
    # dosfsck; enough to catch gross corruption fat.c might leave.
    args = [a for a in argv if not a.startswith("-")]
    file = args[0]
    with open(file, "rb") as fp:
        fs = Fat(fp.read())
    if struct.unpack_from("<H", fs.d, 510)[0] != 0xAA55:
        sys.stderr.write("fsck: bad boot signature\n"); return 1
    # FAT copies identical
    for f in range(1, fs.nfat):
        a = fs.rsvd * fs.bps
        b = (fs.rsvd + f * fs.fatsz) * fs.bps
        if fs.d[a:a + fs.fatsz * fs.bps] != fs.d[b:b + fs.fatsz * fs.bps]:
            sys.stderr.write("fsck: FAT copies differ\n"); return 1
    # walk every directory, collect cluster ownership, detect cross-links/loops
    owner = {}

    def walk_dir(kind, fc, depth):
        if depth > 64:
            return 1
        secs = fs.root_dir_region() if kind == "root16" else fs._chain_secs(fc)
        for off, ent in fs._dir_entries(secs):
            if ent[0] in (0x00, 0xE5):
                continue
            if ent[11] & 0x0F == 0x0F:
                continue
            name = ent[0:11]
            if name in (b".          ", b"..         "):
                continue
            first = (struct.unpack_from("<H", ent, 20)[0] << 16) | \
                struct.unpack_from("<H", ent, 26)[0]
            isdir = bool(ent[11] & 0x10)
            size = struct.unpack_from("<I", ent, 28)[0]
            if first >= 2:
                try:
                    chain = fs._chain(first)
                except RuntimeError:
                    sys.stderr.write("fsck: chain loop\n"); return 1
                need = (_ceil_div(size, fs.cluster_bytes()) if not isdir
                        else len(chain))
                if not isdir and need and len(chain) < need:
                    sys.stderr.write("fsck: chain too short\n"); return 1
                for c in chain:
                    if c in owner:
                        sys.stderr.write("fsck: cross-linked cluster\n")
                        return 1
                    owner[c] = name
            if isdir and first >= 2:
                if walk_dir("dir", first, depth + 1):
                    return 1
        return 0

    kind, fc = fs._root_kind()
    rc = walk_dir(kind, fc, 0)
    return rc


def main():
    if len(sys.argv) < 2:
        sys.stderr.write(__doc__ or "mkfat.py: need a subcommand\n")
        return 2
    cmd, rest = sys.argv[1], sys.argv[2:]
    if cmd == "mkfs":
        return cmd_mkfs(rest)
    if cmd == "mkdir":
        return cmd_mkdir(rest)
    if cmd == "put":
        return cmd_put(rest)
    if cmd == "fsck":
        return cmd_fsck(rest)
    sys.stderr.write("mkfat.py: unknown command %s\n" % cmd)
    return 2


if __name__ == "__main__":
    sys.exit(main())
