/*
 * FAT16/FAT32: find a file in a directory and load it; list a directory;
 * write a file (below).
 * The card has an MBR whose first FAT partition holds the file system, as
 * cards are sold and as ic705_emu.py makes them; a card formatted without a
 * partition table (the boot sector at sector 0) works too. Long names are
 * skipped: files are found by their 8.3 name, e.g. BOOT.BIN.
 */
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#undef LOG_TAG          /* the host tests include the file under test after this one */
#include "sd.h"

static uint8_t sec[512] __attribute__((aligned(4)));
static uint32_t cached;                 /* sector in sec[] when cache_valid */
static int cache_valid;                 /* zero-initialised: also runs from flash (sdhook) */
static int dirty;                       /* sec[] changed, not yet written (see write_back) */
static uint8_t vbuf[32 * 512] __attribute__((aligned(4)));     /* read-back; fat_mount's */

struct volume {
    uint32_t fat_lba;           /* first FAT */
    uint32_t root_lba;          /* FAT16: the fixed root directory */
    uint32_t root_sectors;      /* FAT16: its size; FAT32: 0 */
    uint32_t root_cluster;      /* FAT32: first cluster of the root directory */
    uint32_t data_lba;          /* cluster 2 */
    uint32_t spc;               /* sectors per cluster */
    uint32_t clusters;
    uint32_t fats, fat_size;    /* number of FATs, sectors each */
    uint32_t fsinfo_lba;        /* FAT32: the FSInfo sector, or 0 */
    int fat32;
    uint32_t id;                /* the volume serial number (0: none): tells cards apart */
};
static struct volume v;

static uint32_t le16(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | le16(p + 2) << 16;
}

static int write_back(void);

static int read_sector(uint32_t lba)
{
    int r;

    if (cache_valid && lba == cached)
        return 0;
    if ((r = write_back()))
        return r;                       /* the changed sector kept, to be written again */
    r = sd_read(lba, 1, sec);
    cached = lba;
    cache_valid = !r;
    return r;
}

static int is_boot_sector(const uint8_t *b)
{
    uint32_t spc = b[13];

    return le16(b + 510) == 0xAA55 && le16(b + 11) == 512 && spc && !(spc & (spc - 1)) &&
           le16(b + 14) && (b[16] == 1 || b[16] == 2);
}

/*
 * The card's boot sector read into vbuf, not through the cache: sec[] may
 * hold a sector still to be written (its write failed, see write_back),
 * and it is written only to the card it came from. Mounted again (the
 * same volume: the same layout and serial number) it stays, to be written
 * as before; another card's mount drops it, with a W line, as nothing of
 * the old card may go to the new. A mount that fails keeps it and the old
 * volume, for that card to come back. Two cards with the same layout and
 * serial number (one copied sector by sector from the other) are taken
 * for one.
 */
int fat_mount(void)
{
    uint8_t *b = vbuf;
    uint32_t part = 0, reserved, fats, entries, total, fat_size;
    struct volume n;
    int r;

    cache_valid = 0;                    /* a new card may be in the slot (a changed sector stays) */
    if ((r = sd_read(0, 1, b)))
        return r;
    if (le16(b + 510) != 0xAA55)
        return E_NOFS;
    if (!is_boot_sector(b)) {           /* an MBR: take the first FAT partition */
        for (int i = 0; i < 4 && !part; i++) {
            const uint8_t *e = b + 446 + 16 * i;
            uint8_t type = e[4];

            if (type == 0x04 || type == 0x06 || type == 0x0E || type == 0x0B || type == 0x0C)
                part = le32(e + 8);
        }
        if (!part)
            return E_NOFS;
        if ((r = sd_read(part, 1, b)))
            return r;
        if (!is_boot_sector(b))
            return E_NOFS;
    }
    n.spc = b[13];
    reserved = le16(b + 14);
    fats = b[16];
    entries = le16(b + 17);
    total = le16(b + 19) ? le16(b + 19) : le32(b + 32);
    fat_size = le16(b + 22) ? le16(b + 22) : le32(b + 36);

    n.fat_lba = part + reserved;
    n.root_lba = n.fat_lba + fats * fat_size;
    n.root_sectors = (entries * 32 + 511) / 512;
    n.data_lba = n.root_lba + n.root_sectors;
    n.clusters = (total - (n.data_lba - part)) / n.spc;
    if (n.clusters < 4085)
        return E_FAT12;
    n.fat32 = n.clusters >= 65525;
    n.root_cluster = n.fat32 ? le32(b + 44) : 0;
    n.fats = fats;
    n.fat_size = fat_size;
    n.fsinfo_lba = n.fat32 && le16(b + 48) ? part + le16(b + 48) : 0;
    /* the extended boot signature, then the serial number */
    n.id = n.fat32 ? (b[66] == 0x29 ? le32(b + 67) : 0) : (b[38] == 0x29 ? le32(b + 39) : 0);

    if (dirty && memcmp(&n, &v, sizeof n)) {
        dirty = 0;                      /* the old card's: never written to this one */
        log_write(LOG_WARN, "card", "card changed before a write was done; "
                  "run a disk check on the old card (chkdsk /f, fsck.fat -a)");
    }
    v = n;
    return 0;
}

const char *fat_type(void)
{
    return v.fat32 ? "FAT32" : "FAT16";
}

/* *@n: the cluster after @c, or 0 at the end of the chain; 0 or a card
 * error (not taken as the end: a directory or file would look shorter) */
static int next(uint32_t c, uint32_t *n)
{
    uint32_t off = c * (v.fat32 ? 4 : 2), x;
    int r;

    *n = 0;
    if ((r = read_sector(v.fat_lba + off / 512)))
        return r;
    x = v.fat32 ? le32(sec + off % 512) & 0x0FFFFFFFu : le16(sec + off % 512);
    *n = x >= 2 && x < v.clusters + 2 ? x : 0;
    return 0;
}

static uint32_t cluster_lba(uint32_t c)
{
    return v.data_lba + (c - 2) * v.spc;
}

/* Call @fn for each file and directory in a directory until it returns
 * non-zero: @dir is the directory's first cluster, or 0 for the root.
 * @fn must not read sectors: @e points into sec[]. A directory that goes
 * on past 4096 sectors (2 MiB, 65536 entries: the most one can hold) is
 * E_CHAIN, its chain looping or broken: not its end, which would say a
 * file is not there that may be. */
static int walk(uint32_t dir, int (*fn)(const uint8_t *e, void *ctx), void *ctx)
{
    uint32_t cluster = dir ? dir : v.root_cluster;
    uint32_t lba = v.root_lba, left = dir ? 0 : v.root_sectors;
    uint32_t sectors = 0;
    int r;

    for (;;) {
        if (!left) {                    /* FAT32: on to the next cluster */
            if (cluster < 2)
                return 0;
            lba = cluster_lba(cluster);
            left = v.spc;
            if ((r = next(cluster, &cluster)))
                return r;
        }
        if (++sectors > 4096)
            return E_CHAIN;             /* more than a directory can hold: a loop */
        if ((r = read_sector(lba)))
            return r;
        for (int i = 0; i < 512; i += 32) {
            const uint8_t *e = sec + i;

            if (e[0] == 0)
                return 0;               /* end of the directory */
            if (e[0] == 0xE5 || (e[11] & 0x0F) == 0x0F || e[11] & 0x08)
                continue;               /* deleted, long-name part, volume label */
            if ((r = fn(e, ctx)))
                return r;
        }
        lba++;
        left--;
    }
}

struct find {
    char name[11];
    int want_dir;
    uint32_t cluster, size, stamp;
};

static int match(const uint8_t *e, void *ctx)
{
    struct find *f = ctx;

    for (int i = 0; i < 11; i++)
        if (e[i] != (uint8_t)f->name[i])
            return 0;
    if (!(e[11] & 0x10) != !f->want_dir)
        return 0;                       /* a file where a directory is wanted, or the reverse */
    f->cluster = le16(e + 26) | (v.fat32 ? le16(e + 20) << 16 : 0);
    f->size = le32(e + 28);
    f->stamp = le16(e + 24) << 16 | le16(e + 22);   /* the last write's date, time */
    return 1;
}

/* "boot.bin" -> "BOOT    BIN" */
static void name83(const char *name, char *out)
{
    int i = 0;

    memset(out, ' ', 11);
    for (; *name && *name != '.' && i < 8; name++)
        out[i++] = *name >= 'a' && *name <= 'z' ? *name - 32 : *name;
    if (*name == '.')
        for (name++, i = 8; *name && i < 11; name++)
            out[i++] = *name >= 'a' && *name <= 'z' ? *name - 32 : *name;
}

int fat_find(const char *name, uint32_t *cluster, uint32_t *size)
{
    return fat_find_in(0, name, 0, cluster, size);
}

int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    return fat_find_stamp(dir, name, want_dir, cluster, size, 0);
}

int fat_find_stamp(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size,
                   uint32_t *stamp)
{
    struct find f;
    int r;

    f.want_dir = want_dir;
    name83(name, f.name);
    r = walk(dir, match, &f);
    if (r < 0)
        return r;
    if (!r)
        return E_NOFILE;
    *cluster = f.cluster;
    *size = f.size;
    if (stamp)
        *stamp = f.stamp;
    return 0;
}


int fat_map(uint32_t cluster, uint32_t size, uint32_t *lba, int max, uint32_t *spc)
{
    uint32_t n = (size + v.spc * 512 - 1) / (v.spc * 512);
    int r;

    if (!size)
        return E_EMPTY;
    if (n > (uint32_t)max)
        return E_TOOBIG;
    for (uint32_t i = 0; i < n; i++) {
        if (cluster < 2)
            return E_CHAIN;
        lba[i] = cluster_lba(cluster);
        if (i + 1 < n && (r = next(cluster, &cluster)))
            return r;
    }
    *spc = v.spc;
    return (int)n;
}

int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room)
{
    uint32_t sectors = (size + 511) / 512;

    if (!size)
        return E_EMPTY;
    if (sectors * 512 > room)
        return E_TOOBIG;
    while (sectors) {
        uint32_t first = cluster, n = 1, count, nx;
        int r;

        if (cluster < 2)
            return E_CHAIN;
        /* one transfer for a run of consecutive clusters */
        while (n * v.spc < sectors) {
            if ((r = next(cluster, &nx)))
                return r;
            if (nx != cluster + 1)
                break;
            cluster = nx;
            n++;
        }
        count = n * v.spc < sectors ? n * v.spc : sectors;
        if ((r = sd_read(cluster_lba(first), count, dest)))
            return r;
        dest += count * 512;
        sectors -= count;
        if (sectors && (r = next(cluster, &cluster)))
            return r;
    }
    return 0;
}

void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size)
{
    r->first = r->cluster = cluster;
    r->size = size;
    r->index = 0;
}

int fat_read_at(struct fat_reader *r, uint32_t offset, uint8_t *dest, uint32_t n)
{
    uint32_t bytes = v.spc * 512, sectors = (n + 511) / 512;
    int e;

    if (offset & 511 || offset > r->size || n > r->size - offset)
        return E_TOOBIG;
    while (sectors) {
        uint32_t want = offset / bytes, in = offset % bytes / 512, k = v.spc - in;

        if (want < r->index) {          /* back: the chain from its start */
            r->cluster = r->first;
            r->index = 0;
        }
        while (r->index < want) {
            uint32_t nx;

            if (r->cluster < 2)
                return E_CHAIN;
            if ((e = next(r->cluster, &nx)))
                return e;               /* where it was: a retry may work */
            r->cluster = nx;
            r->index++;
        }
        if (r->cluster < 2)
            return E_CHAIN;             /* the chain ended before the size */
        if (k > sectors)
            k = sectors;
        if ((e = sd_read(cluster_lba(r->cluster) + in, k, dest)))
            return e;
        dest += k * 512;
        offset += k * 512;
        sectors -= k;
    }
    return 0;
}

/*
 * Writing. fat_write() replaces
 * or creates a file in a directory, in an order that keeps the old file
 * whole until the new one is complete:
 *
 *   1. a new cluster chain, the data written and read back;
 *   2. the directory entry pointed at the new chain (one sector write);
 *   3. the old chain freed.
 *
 * Power lost before 2 leaves the old file and some lost clusters; after 2,
 * the new file and perhaps the old chain still marked in use. FAT sectors
 * go to every FAT copy. On FAT32 the FSInfo free count is set to "unknown".
 * A card error after 2, in 3, is E_NOTFREED: the new file is there, the
 * old chain (some of it) lost clusters. One in the FSInfo write is none:
 * the count is a hint (free_count_hint), nothing is left unfreed.
 *
 * A sector whose write fails (any FAT copy) stays changed in the cache:
 * it is not read over, and the next write-back writes it again, every
 * copy. Dropped instead, allocations other calls still count on (a
 * stream's chain between its parts) would be lost from the FAT. A
 * directory sector, an entry's change, is the exception: its write
 * failing is the call's error, the change dropped (see entry_written).
 */
static uint32_t hint = 2;               /* where to look for a free cluster */

static int write_back(void)
{
    int r = 0;

    if (!dirty)
        return 0;
    if (cached >= v.fat_lba && cached < v.fat_lba + v.fat_size) {
        for (uint32_t i = 0; i < v.fats && !r; i++)
            r = sd_write(cached + i * v.fat_size, 1, sec);
    } else {
        r = sd_write(cached, 1, sec);
    }
    dirty = r != 0;
    return r;
}

static void put16(uint8_t *p, uint32_t x)
{
    p[0] = x;
    p[1] = x >> 8;
}

static void put32(uint8_t *p, uint32_t x)
{
    put16(p, x);
    put16(p + 2, x >> 16);
}

static int fat_get(uint32_t c, uint32_t *val)
{
    uint32_t off = c * (v.fat32 ? 4 : 2);
    int r = read_sector(v.fat_lba + off / 512);

    if (!r)
        *val = v.fat32 ? le32(sec + off % 512) & 0x0FFFFFFFu : le16(sec + off % 512);
    return r;
}

static int fat_set(uint32_t c, uint32_t val)
{
    uint32_t off = c * (v.fat32 ? 4 : 2);
    int r = read_sector(v.fat_lba + off / 512);
    uint8_t *p = sec + off % 512;

    if (r)
        return r;
    if (v.fat32)
        put32(p, (le32(p) & 0xF0000000u) | (val & 0x0FFFFFFFu));
    else
        put16(p, val);
    dirty = 1;
    return 0;
}

/*
 * FAT32: the FSInfo free count set to "unknown" after a call that is done
 * (its entry written, an old chain given back and the FAT written), no
 * error returned (not E_NOTFREED either) if that cannot be. The count is
 * a hint: the FAT is the truth, and the count may be wrong (a card taken
 * out between a write and its FSInfo update, a system that never updates
 * it), so whoever uses it must check it is in range and may count the
 * FAT instead; a disk check sets it right. The call has done what it was
 * asked; a failed write is kept in the cache, to be written with the next.
 */
static void free_count_hint(void)
{
    if (v.fsinfo_lba && !read_sector(v.fsinfo_lba) &&
        le32(sec) == 0x41615252u && le32(sec + 484) == 0x61417272u) {
        put32(sec + 488, 0xFFFFFFFFu);  /* free count: unknown */
        dirty = 1;
    }
    write_back();
}

static uint32_t eoc(void)
{
    return v.fat32 ? 0x0FFFFFFFu : 0xFFFFu;
}

/* a free cluster, marked as the end of a chain and linked after @prev */
static int alloc(uint32_t prev, uint32_t *out)
{
    for (uint32_t i = 0; i < v.clusters; i++) {
        uint32_t c = 2 + (hint - 2 + i) % v.clusters, e;
        int r;

        if ((r = fat_get(c, &e)))
            return r;
        if (e)
            continue;
        if ((r = fat_set(c, eoc())))
            return r;
        if (prev && (r = fat_set(prev, c))) {
            if (fat_set(c, 0))          /* not linked: given back (a failed write of it kept) */
                log_write(LOG_WARN, "card", "a new cluster not freed; "
                          "run a disk check (chkdsk /f, fsck.fat -a)");
            return r;
        }
        hint = c + 1;
        *out = c;
        return 0;
    }
    return E_FULL;
}

static int free_chain(uint32_t c)
{
    for (uint32_t n = 0; c >= 2 && c < v.clusters + 2 && n < v.clusters; n++) {
        uint32_t nx;
        int r;

        if ((r = fat_get(c, &nx)) || (r = fat_set(c, 0)))
            return r;
        c = nx;
    }
    return 0;
}

/* write @count sectors at @lba from @p and read them back */
static int write_run(uint32_t lba, uint32_t count, const uint8_t *p)
{
    int r;

    if ((r = sd_write(lba, count, p)))
        return r;
    while (count) {
        uint32_t n = count > 32 ? 32 : count;

        if ((r = sd_read(lba, n, vbuf)))
            return r;
        for (uint32_t i = 0; i < n * 512; i++)
            if (vbuf[i] != p[i])
                return E_VERIFY;
        lba += n;
        p += n * 512;
        count -= n;
    }
    return 0;
}

/* the data at the end of a chain: *@first its first cluster (0: a new
 * chain, then the first cluster of it), *@last its last (0: none yet).
 * Every part but the last a whole number of clusters. */
static int write_chain(const uint8_t *data, uint32_t size, uint32_t *first, uint32_t *last)
{
    uint32_t bytes = v.spc * 512, prev = *last, run_start = 0, run_len = 0;
    const uint8_t *run_data = data;
    static uint8_t tail[512] __attribute__((aligned(4)));
    int r;

    for (uint32_t off = 0; off < size; off += bytes) {
        uint32_t c;

        if ((r = alloc(prev, &c)))
            return r;
        if (!*first)
            *first = c;
        if (run_len && c == prev + 1) {
            run_len++;
        } else {
            if (run_len && (r = write_run(cluster_lba(run_start), run_len * v.spc, run_data)))
                return r;
            run_start = c;
            run_len = 1;
            run_data = data + off;
        }
        prev = c;
        *last = c;
    }
    if (!run_len)
        return 0;
    /* the last run: whole sectors from @data, the last part through tail[] */
    {
        uint32_t left = size - (run_data - data);
        uint32_t whole = left / 512, rest = left % 512;

        if (whole && (r = write_run(cluster_lba(run_start), whole, run_data)))
            return r;
        if (rest) {
            memset(tail, 0, sizeof tail);
            memcpy(tail, run_data + whole * 512, rest);
            if ((r = write_run(cluster_lba(run_start) + whole, 1, tail)))
                return r;
        }
    }
    return 0;
}

/* Where @name83 is in directory @dir (0: the root), or the first free
 * slot; *@index -1 if it is not there and no slot is free (dir_grow makes
 * one). Past 4096 sectors, E_CHAIN (as walk). */
static int dir_slot(uint32_t dir, const char *n83, uint32_t *lba_out, int *index, int *found)
{
    uint32_t cluster = dir ? dir : v.root_cluster;
    uint32_t lba = v.root_lba, left = dir ? 0 : v.root_sectors;
    int r;

    *found = 0;
    *index = -1;
    for (uint32_t sectors = 0;; sectors++) {
        if (!left) {
            if (cluster < 2)
                break;
            lba = cluster_lba(cluster);
            left = v.spc;
            if ((r = next(cluster, &cluster)))
                return r;
        }
        if (sectors >= 4096)
            return E_CHAIN;             /* more than a directory can hold: a loop */
        if ((r = read_sector(lba)))
            return r;
        for (int i = 0; i < 16; i++) {
            const uint8_t *e = sec + 32 * i;
            int k = 0;

            if (e[0] == 0 || e[0] == 0xE5) {
                if (*index < 0) {
                    *lba_out = lba;
                    *index = i;
                }
                if (e[0] == 0)
                    return 0;           /* the end: no such file */
                continue;
            }
            if ((e[11] & 0x0F) == 0x0F || e[11] & 0x18)
                continue;               /* long-name part, label, directory */
            while (k < 11 && e[k] == (uint8_t)n83[k])
                k++;
            if (k == 11) {
                *lba_out = lba;
                *index = i;
                *found = 1;
                return 0;
            }
        }
        lba++;
        left--;
    }
    return 0;
}

static uint8_t blank[512] __attribute__((aligned(4)));  /* never written to */

/* Directory @dir (0: the root), with no free slot, made a cluster longer:
 * *@lba_out its first sector, all free slots. E_DIRFULL if it cannot be:
 * FAT16's root (its size is fixed), or 4096 sectors already, the most a
 * directory can hold. The new cluster is zeroed, and marked as a chain's
 * end on the card, before the directory's last one points at it: power
 * lost before that leaves a lost cluster, after it a longer directory,
 * never one that shows what the cluster held before. */
static int dir_grow(uint32_t dir, uint32_t *lba_out)
{
    uint32_t last = dir ? dir : v.root_cluster, c, nx, sectors = v.spc;
    int r;

    if (!last)
        return E_DIRFULL;
    for (;; last = nx, sectors += v.spc) {
        if (sectors > 4096)
            return E_CHAIN;
        if ((r = next(last, &nx)))
            return r;
        if (!nx)
            break;
    }
    if ((r = fat_get(last, &nx)))
        return r;
    if (nx < (v.fat32 ? 0x0FFFFFF8u : 0xFFF8u))
        return E_CHAIN;                 /* no end mark: a broken chain, left for a disk check */
    if (sectors + v.spc > 4096)
        return E_DIRFULL;
    if ((r = alloc(0, &c)))
        return r;
    r = write_back();
    for (uint32_t i = 0; i < v.spc && !r; i++)
        r = write_run(cluster_lba(c) + i, 1, blank);
    if (r || (r = fat_set(last, c))) {
        if (free_chain(c))              /* (a failed write-back is kept, written later) */
            log_write(LOG_WARN, "card", "a new cluster not freed; "
                      "run a disk check (chkdsk /f, fsck.fat -a)");
        write_back();
        return r;
    }
    if ((r = write_back()))
        return r;                       /* the link kept, written with the next: a longer directory */
    free_count_hint();
    *lba_out = cluster_lba(c);
    return 0;
}

/* After the write of directory sector @lba, cached, failed: 1 if the card
 * has it all the same (a write said failed may have been done), taken as
 * written; 0 if not, the change dropped (the sector as the card has it,
 * not written later); -1, the change dropped too, if the sector cannot be
 * read: not known which the card has. */
static int entry_written(uint32_t lba)
{
    int r = sd_read(lba, 1, vbuf);

    if (!r && !memcmp(vbuf, sec, 512)) {
        dirty = 0;
        return 1;
    }
    dirty = cache_valid = 0;
    return r ? -1 : 0;
}

/* the entry of @name in @dir points at the chain from @first, @size bytes
 * long; the file's old chain, if any, is given back (E_NOTFREED if that
 * fails: the entry is written). A full directory grows (dir_grow). The
 * chain is freed if the entry cannot be made. The entry's write failing
 * is the error, the file as it was: the change is dropped, not written
 * later (as fat_delete's), so the sector
 * is first written of any change still waiting in it. The sector is read
 * back first: if the card has the entry after all, it is written; if it
 * cannot be read, the chain is kept (lost clusters, a W line), never
 * given back while the file may point at it. */
static int set_entry(uint32_t dir, const char *name, uint32_t first, uint32_t size,
                     uint16_t date, uint16_t time)
{
    char n83[11];
    uint32_t lba, old = 0;
    int index, found, r;
    uint8_t *e;

    name83(name, n83);
    if ((r = dir_slot(dir, n83, &lba, &index, &found)))
        goto fail;
    if (index < 0) {
        if ((r = dir_grow(dir, &lba)))
            goto fail;
        index = 0;
    }
    /* read the directory sector again, the cached sector (the FAT's, or
     * this one with another call's change) written first */
    if ((r = write_back()) || (r = read_sector(lba)))
        goto fail;
    e = sec + 32 * index;
    if (found) {
        old = le16(e + 26) | (v.fat32 ? le16(e + 20) << 16 : 0);
    } else {
        memset(e, 0, 32);
        memcpy(e, n83, 11);
        e[11] = 0x20;                   /* archive */
        put16(e + 14, time);            /* created */
        put16(e + 16, date);
    }
    put16(e + 18, date);                /* accessed */
    put16(e + 20, v.fat32 ? first >> 16 : 0);
    put16(e + 22, time);                /* written */
    put16(e + 24, date);
    put16(e + 26, first);
    put32(e + 28, size);
    dirty = 1;
    if ((r = write_back()) && (found = entry_written(lba)) <= 0) {
        if (found < 0) {                /* not known: the chain kept, perhaps the file's */
            log_write(LOG_WARN, "card", "a new file's space not freed; "
                      "run a disk check (chkdsk /f, fsck.fat -a)");
            return r;
        }
        if (first && old == first)
            return r;                   /* the chain is the file's own: kept */
        goto fail;
    }
    if (old && old != first && (free_chain(old) || write_back()))
        return E_NOTFREED;
    free_count_hint();                  /* FAT32: FSInfo, a hint: not the call's error */
    return 0;

fail:
    fat_stream_cancel(&(struct fat_stream){ first, 0, 0 });
    return r;
}

/* Delete file @name from @dir: its entry (and the long-name parts just
 * before it in the same sector) marked free, then its chain given back.
 * Power lost in between leaves only lost clusters; a card error then,
 * E_NOTFREED (the file is gone). The entry's write failing is the error,
 * the file kept: the change is dropped, not written later (which would
 * leave its clusters lost), so the sector is first written of any change
 * still waiting in it; unless the card has it after all (deleted, the
 * clusters given back) or cannot say (the clusters kept, a W line). */
int fat_delete(uint32_t dir, const char *name)
{
    char n83[11];
    uint32_t lba, first;
    int index, found, r;
    uint8_t *e;

    name83(name, n83);
    if ((r = dir_slot(dir, n83, &lba, &index, &found)))
        return r;
    if (!found)
        return E_NOFILE;
    if ((r = write_back()) || (r = read_sector(lba)))
        return r;
    e = sec + 32 * index;
    first = le16(e + 26) | (v.fat32 ? le16(e + 20) << 16 : 0);
    e[0] = 0xE5;
    for (int i = index - 1; i >= 0 && (sec[32 * i + 11] & 0x0F) == 0x0F; i--)
        sec[32 * i] = 0xE5;             /* its long name */
    dirty = 1;
    if ((r = write_back()) && (found = entry_written(lba)) <= 0) {
        if (found < 0)                  /* not known: the clusters kept, perhaps the file's */
            log_write(LOG_WARN, "card", "a deleted file's space not known; "
                      "run a disk check (chkdsk /f, fsck.fat -a)");
        return r;                       /* not deleted: the sector as the card has it */
    }
    if (first && (free_chain(first) || write_back()))
        return E_NOTFREED;
    free_count_hint();                  /* FAT32: FSInfo, a hint: not the call's error */
    return 0;
}

/* Rename: the entry's 8.3 name rewritten in place; a long name just
 * before it in the same sector is marked free (it would no longer match).
 * The entry's write failing is the error, the old name: the change is
 * dropped, not written later (see entry_written), so the sector is first
 * written of any change still waiting in it; renamed (0) if the card has
 * it after all. */
int fat_rename(uint32_t dir, const char *from, const char *to)
{
    char old83[11], new83[11];
    uint32_t lba;
    int index, found, r;
    uint8_t *e;

    name83(from, old83);
    name83(to, new83);
    if ((r = dir_slot(dir, new83, &lba, &index, &found)))
        return r;
    if (found)
        return E_UNUSABLE;
    if ((r = dir_slot(dir, old83, &lba, &index, &found)))
        return r;
    if (!found)
        return E_NOFILE;
    if ((r = write_back()) || (r = read_sector(lba)))
        return r;
    e = sec + 32 * index;
    memcpy(e, new83, 11);
    for (int i = index - 1; i >= 0 && (sec[32 * i + 11] & 0x0F) == 0x0F; i--)
        sec[32 * i] = 0xE5;             /* its long name */
    dirty = 1;
    if ((r = write_back()) && entry_written(lba) <= 0)
        return r;                       /* not renamed (or not known which name the card has) */
    return 0;
}

int fat_write(uint32_t dir, const char *name, const uint8_t *data, uint32_t size,
              uint16_t date, uint16_t time)
{
    struct fat_stream s = { 0, 0, 0 };
    int r;

    if ((r = fat_stream_add(&s, data, size)))
        return r;
    return fat_stream_end(&s, dir, name, date, time);
}

/* Append to a file: the data into the last cluster's free part and new
 * clusters linked after it, a sector at a time through vbuf's second
 * sector (write_run reads one sector back into its first), then the
 * entry's size. Power lost before the entry is written leaves the file
 * as it was, perhaps with clusters past its size. A failure gives the
 * new clusters back, the file as it was; the entry's write failing too
 * (dropped, not written later: see entry_written), unless the card has
 * it after all (done) or cannot say (the clusters kept, a W line). */
int fat_append(uint32_t dir, const char *name, const uint8_t *data, uint32_t n, uint16_t date,
               uint16_t time)
{
    uint8_t *stage = vbuf + 512;
    uint32_t bytes = v.spc * 512, lba, first = 0, size = 0, cur = 0, old_last = 0, pos, done = 0;
    char n83[11];
    int index, found, r, grew = 0;
    uint8_t *e;

    name83(name, n83);
    if ((r = dir_slot(dir, n83, &lba, &index, &found)))
        return r;
    if (found) {
        if ((r = read_sector(lba)))
            return r;
        e = sec + 32 * index;
        first = le16(e + 26) | (v.fat32 ? le16(e + 20) << 16 : 0);
        size = le32(e + 28);
        if (!first && size)
            return E_CHAIN;
    } else if ((r = set_entry(dir, name, 0, 0, date, time)) ||     /* the name, empty, to append to */
               (r = dir_slot(dir, n83, &lba, &index, &found))) {    /* in a grown directory, elsewhere */
        return r;
    }
    if (!n)
        return 0;
    if (size > 0xFFFFFFFFu - n)
        return E_TOOBIG;
    /* the cluster holding the file's last byte (or its first, empty) */
    if (first) {
        uint32_t k = size ? (size - 1) / bytes : 0;

        cur = first;
        for (uint32_t i = 0; i < k; i++) {
            if ((r = next(cur, &cur)))
                return r;
            if (!cur)
                return E_CHAIN;
        }
        old_last = cur;
    }
    for (pos = size; done < n;) {
        uint32_t in = pos % bytes, so = pos % 512, k = 512 - so, s_lba;

        if (k > n - done)
            k = n - done;
        if (!cur || (!in && pos)) {     /* a new cluster after @cur */
            if ((r = alloc(cur, &cur)))
                goto fail;
            if (!first)
                first = cur;
            grew = 1;
        }
        s_lba = cluster_lba(cur) + in / 512;
        if (so) {                       /* the sector's start is the file's: read it */
            if ((r = write_back()) || (r = sd_read(s_lba, 1, stage)))
                goto fail;
        } else {
            memset(stage, 0, 512);
        }
        memcpy(stage + so, data + done, k);
        if ((r = write_run(s_lba, 1, stage)))
            goto fail;
        pos += k;
        done += k;
    }
    if ((r = write_back()) || (r = read_sector(lba)))
        goto fail;
    e = sec + 32 * index;
    put16(e + 18, date);                /* accessed */
    put16(e + 20, v.fat32 ? first >> 16 : 0);
    put16(e + 22, time);                /* written */
    put16(e + 24, date);
    put16(e + 26, first);
    put32(e + 28, pos);
    dirty = 1;
    if ((r = write_back()) && (found = entry_written(lba)) <= 0) {
        if (found < 0) {                /* not known: the clusters kept, perhaps the file's */
            log_write(LOG_WARN, "card", "a file's new size not known; "
                      "run a disk check (chkdsk /f, fsck.fat -a)");
            return r;
        }
        goto fail;                      /* the file as it was */
    }
    if (grew)
        free_count_hint();
    return 0;

fail:
    if (grew) {                         /* the clusters added: back */
        int lost;

        if (old_last) {
            uint32_t added;

            lost = next(old_last, &added) || (added && free_chain(added)) ||
                   fat_set(old_last, eoc());
        } else {
            lost = free_chain(first);
        }
        if (lost)
            log_write(LOG_WARN, "card", "appended space not freed; "
                      "run a disk check (chkdsk /f, fsck.fat -a)");
    }
    write_back();                       /* (alloc's cluster given back, too) */
    return r;
}

/* A file written in parts: the data go to a chain of their own, and the
 * file is the chain only at the end. */
int fat_stream_add(struct fat_stream *s, const uint8_t *data, uint32_t n)
{
    int r = write_chain(data, n, &s->first, &s->last);

    s->size += n;
    if (r)
        fat_stream_cancel(s);
    return r;
}

int fat_stream_end(struct fat_stream *s, uint32_t dir, const char *name, uint16_t date,
                   uint16_t time)
{
    int r = set_entry(dir, name, s->first, s->size, date, time);

    s->first = s->last = s->size = 0;
    return r;
}

void fat_stream_cancel(struct fat_stream *s)
{
    if (s->first)
        free_chain(s->first);           /* give the chain back */
    write_back();
    s->first = s->last = s->size = 0;
}

int fat_done(int r)
{
    if (r != E_NOTFREED)
        return r;
    log_write(LOG_WARN, "card", "old space not freed; run a disk check (chkdsk /f, fsck.fat -a)");
    return 0;
}

/* A directory: one cluster, zeroed, with its "." and ".." entries, then
 * its entry in @dir. Power lost before that entry is written leaves a
 * lost cluster only. The entry's write failing is the error, the cluster
 * given back, unless the card has the entry after all (made, 0) or
 * cannot say (the cluster kept, a W line): never given back while an
 * entry may point at it. */
int fat_mkdir(uint32_t dir, const char *name, uint16_t date, uint16_t time, uint32_t *cluster)
{
    return fat_mkdir_n(dir, name, 0, date, time, cluster);
}

int fat_mkdir_n(uint32_t dir, const char *name, uint32_t entries, uint16_t date, uint16_t time,
                uint32_t *cluster)
{
    char n83[11];
    uint32_t c, lba, size, per = v.spc * 16, want, last, cl;
    int index, found, r;
    uint8_t *e;

    if ((r = fat_find_in(dir, name, 1, cluster, &size)) != E_NOFILE)
        return r;                       /* there already (0), or a card error */
    name83(name, n83);
    if ((r = dir_slot(dir, n83, &lba, &index, &found)))
        return r;
    if (found)
        return E_UNUSABLE;              /* a file has the name */
    if (index < 0) {                    /* @dir is full: a cluster more */
        if ((r = dir_grow(dir, &lba)))
            return r;
        index = 0;
    }
    want = per ? (entries + per - 1) / per : 1;
    if (want < 1)
        want = 1;
    if (want > FAT_MKDIR_MAX_CLUSTERS)
        want = FAT_MKDIR_MAX_CLUSTERS;
    if ((r = alloc(0, &c)))
        return r;
    last = c;
    for (uint32_t k = 1; k < want; k++) {   /* the rest of the chain, linked in the cache */
        uint32_t nx;

        if ((r = alloc(last, &nx))) {
            free_chain(c);              /* nothing written yet: given back in the cache */
            write_back();
            return r;
        }
        last = nx;
    }
    if ((r = write_back())) {           /* the clusters given back in the cache: nothing changed */
        free_chain(c);                  /* its FAT sector is the cached one: no card access */
        write_back();
        return r;
    }
    cache_valid = 0;                    /* sec[] is the first sector's now, not a cache */
    for (uint32_t i = 1; i < v.spc; i++)
        if ((r = write_run(cluster_lba(c) + i, 1, blank)))
            goto fail;
    cl = c;
    for (uint32_t k = 1; k < want; k++) {   /* the chain's other clusters zeroed: no entries */
        if ((r = next(cl, &cl)))
            goto fail;
        for (uint32_t i = 0; i < v.spc; i++)
            if ((r = write_run(cluster_lba(cl) + i, 1, blank)))
                goto fail;
    }
    cache_valid = 0;                    /* next() may have read a FAT sector into sec[]: built below */
    memset(sec, 0, sizeof sec);
    for (int k = 0; k < 2; k++) {       /* "." itself, ".." the parent (0: the root) */
        uint32_t to = k ? dir : c;

        e = sec + 32 * k;
        memset(e, ' ', 11);
        e[0] = '.';
        if (k)
            e[1] = '.';
        e[11] = 0x10;
        put16(e + 14, time);
        put16(e + 16, date);
        put16(e + 18, date);
        put16(e + 20, v.fat32 ? to >> 16 : 0);
        put16(e + 22, time);
        put16(e + 24, date);
        put16(e + 26, to);
    }
    if ((r = write_run(cluster_lba(c), 1, sec)) || (r = read_sector(lba)))
        goto fail;
    e = sec + 32 * index;
    memset(e, 0, 32);
    memcpy(e, n83, 11);
    e[11] = 0x10;                       /* a directory, size 0 */
    put16(e + 14, time);
    put16(e + 16, date);
    put16(e + 18, date);
    put16(e + 20, v.fat32 ? c >> 16 : 0);
    put16(e + 22, time);
    put16(e + 24, date);
    put16(e + 26, c);
    dirty = 1;
    if ((r = write_back()) && (found = entry_written(lba)) <= 0) {
        if (found < 0) {                /* not known: the cluster kept, perhaps the folder's */
            log_write(LOG_WARN, "card", "a new folder's space not freed; "
                      "run a disk check (chkdsk /f, fsck.fat -a)");
            return r;
        }
        goto fail;                      /* not made: the cluster given back */
    }
    *cluster = c;
    free_count_hint();
    return 0;

fail:
    cache_valid = 0;
    dirty = 0;                          /* the entry, if its write failed: not made */
    if (free_chain(c))                  /* (a failed write-back is kept, written later) */
        log_write(LOG_WARN, "card", "a new folder's space not freed; "
                  "run a disk check (chkdsk /f, fsck.fat -a)");
    write_back();
    return r;
}

void fat_size(uint32_t *clusters, uint32_t *cluster_bytes)
{
    *clusters = v.clusters;
    *cluster_bytes = v.spc * 512;
}

/* each FAT sector read once: read_sector() keeps the last */
int fat_count_free(uint32_t *at, uint32_t n, uint32_t *free)
{
    if (*at < 2)
        *at = 2;
    for (; n && *at < v.clusters + 2; n--, ++*at) {
        uint32_t e;
        int r;

        if ((r = fat_get(*at, &e)))
            return r;
        *free += !e;
    }
    return 0;
}

/* Call @fn for each file and directory in directory @dir (0: the root). */
struct each {
    void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx);
    void *ctx;
};

static int each_entry(const uint8_t *e, void *ctx)
{
    struct each *x = ctx;
    char name[13];
    int n = 0;

    for (int i = 0; i < 8 && e[i] != ' '; i++)
        name[n++] = e[i];
    if (e[8] != ' ') {
        name[n++] = '.';
        for (int i = 8; i < 11 && e[i] != ' '; i++)
            name[n++] = e[i];
    }
    name[n] = 0;
    x->fn(name, le32(e + 28), !!(e[11] & 0x10), x->ctx);
    return 0;
}

int fat_dir(uint32_t dir, void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx),
            void *ctx)
{
    struct each x = { fn, ctx };

    return walk(dir, each_entry, &x);
}
