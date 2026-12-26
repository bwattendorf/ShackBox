/* The online update's lost-cluster sweep (update.h, upd_sweep): after a
 * power cut fs/fat.c leaves at most chains no directory entry points at
 * (a stream not yet named, a deleted file's chain not yet given back) and
 * FAT copies that differ (a FAT sector written to the first copy only).
 * fat.c reads and writes the first copy first, so it is the truth: the
 * others are made equal to it; then every chain whose first cluster no
 * directory entry and no other cluster points at is given back through
 * fat_stream_cancel(), unless some cluster of it is also reached another
 * way (then it is left, for a disk check). Directories are only read.
 *
 * The card is read here past fat.c's cache, so fat.c must hold no changed
 * sector (true after any of its calls returned, and at start). Anything
 * that does not add up (a cluster number out of range, a directory loop,
 * a tree deeper than SWEEP_DEPTH) stops the sweep before it frees
 * anything. Tested on card images against fsck.fat (tests/test_update.c). */
#include "update.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "sd.h"

#define SWEEP_DEPTH 16                  /* folders inside folders, at most */

static struct {
    uint32_t fat_lba, fats, fat_size, root_lba, root_sectors, data_lba, spc, clusters, root_cluster;
    int fat32;
} sw;

static uint8_t *sw_ref, *sw_multi;            /* reached at all; reached twice */
static uint8_t *sw_fsec, *sw_dsec, *sw_csec;     /* a FAT sector, a directory sector, a compared one */
static uint32_t sw_fat_at, sw_dir_at;
static int sw_fat_ok, sw_dir_ok;

/* one sector, tried twice: a card's passing error is no reason to stop */
static int sw_read(uint32_t lba, uint32_t n, uint8_t *b)
{
    int r = sd_read(lba, n, b);

    if (!r)
        return 0;
    upd_card_pause();
    return sd_read(lba, n, b);
}

static uint32_t sw_le16(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

static uint32_t sw_le32(const uint8_t *p)
{
    return sw_le16(p) | sw_le16(p + 2) << 16;
}

/* the volume, as fat_mount() finds it (the first FAT partition of an MBR,
 * or a boot sector at 0) */
static int sw_volume(void)
{
    uint8_t *b = sw_csec;
    uint32_t part = 0, reserved, entries, total, spc;
    int r;

    if ((r = sw_read(0, 1, b)))
        return r;
    if (sw_le16(b + 510) != 0xAA55)
        return E_NOFS;
    spc = b[13];
    if (!(sw_le16(b + 510) == 0xAA55 && sw_le16(b + 11) == 512 && spc && !(spc & (spc - 1)) && sw_le16(b + 14) &&
          (b[16] == 1 || b[16] == 2))) {
        for (int i = 0; i < 4 && !part; i++) {
            uint8_t type = b[446 + 16 * i + 4];

            if (type == 0x04 || type == 0x06 || type == 0x0E || type == 0x0B || type == 0x0C)
                part = sw_le32(b + 446 + 16 * i + 8);
        }
        if (!part)
            return E_NOFS;
        if ((r = sw_read(part, 1, b)))
            return r;
        spc = b[13];
        if (!(sw_le16(b + 510) == 0xAA55 && sw_le16(b + 11) == 512 && spc && !(spc & (spc - 1)) && sw_le16(b + 14) &&
              (b[16] == 1 || b[16] == 2)))
            return E_NOFS;
    }
    sw.spc = spc;
    reserved = sw_le16(b + 14);
    sw.fats = b[16];
    entries = sw_le16(b + 17);
    total = sw_le16(b + 19) ? sw_le16(b + 19) : sw_le32(b + 32);
    sw.fat_size = sw_le16(b + 22) ? sw_le16(b + 22) : sw_le32(b + 36);
    sw.fat_lba = part + reserved;
    sw.root_lba = sw.fat_lba + sw.fats * sw.fat_size;
    sw.root_sectors = (entries * 32 + 511) / 512;
    sw.data_lba = sw.root_lba + sw.root_sectors;
    if (total < sw.data_lba - part + spc)
        return E_NOFS;
    sw.clusters = (total - (sw.data_lba - part)) / spc;
    if (sw.clusters < 4085)
        return E_FAT12;
    sw.fat32 = sw.clusters >= 65525;
    sw.root_cluster = sw.fat32 ? sw_le32(b + 44) : 0;
    return 0;
}

/* entry kinds */
enum { SW_FREE, SW_NEXT, SW_END, SW_BAD, SW_WRONG };

static int sw_fat_entry(uint32_t c, uint32_t *next, int *kind)
{
    uint32_t off = c * (sw.fat32 ? 4 : 2), lba = sw.fat_lba + off / 512, e;
    int r;

    if (!sw_fat_ok || sw_fat_at != lba) {
        sw_fat_ok = 0;
        if ((r = sw_read(lba, 1, sw_fsec)))
            return r;
        sw_fat_at = lba;
        sw_fat_ok = 1;
    }
    e = sw.fat32 ? sw_le32(sw_fsec + off % 512) & 0x0FFFFFFFu : sw_le16(sw_fsec + off % 512);
    *next = e;
    if (!e)
        *kind = SW_FREE;
    else if (e >= 2 && e < sw.clusters + 2)
        *kind = SW_NEXT;
    else if (e == (sw.fat32 ? 0x0FFFFFF7u : 0xFFF7u))
        *kind = SW_BAD;
    else if (e >= (sw.fat32 ? 0x0FFFFFF8u : 0xFFF8u))
        *kind = SW_END;
    else
        *kind = SW_WRONG;
    return 0;
}

static int sw_bit(const uint8_t *m, uint32_t c)
{
    return m[c >> 3] >> (c & 7) & 1;
}

static void sw_mark(uint32_t c)
{
    if (sw_bit(sw_ref, c))
        sw_multi[c >> 3] |= (uint8_t)(1u << (c & 7));
    sw_ref[c >> 3] |= (uint8_t)(1u << (c & 7));
}

static uint32_t sw_map_bytes(void)
{
    return ((sw.clusters + 2 + 7) / 8 + 3) & ~3u;
}

uint32_t upd_sweep_need(void)
{
    uint32_t clusters, cb;

    fat_size(&clusters, &cb);
    return 2 * ((((clusters + 2 + 7) / 8) + 3) & ~3u) + 3 * 512;
}

/* the other FAT copies made equal to the first */
static int sw_mirror(uint32_t *mirrored)
{
    for (uint32_t s = 0; s < sw.fat_size; s++) {
        int r;

        if ((r = sw_read(sw.fat_lba + s, 1, sw_dsec)))
            return r;
        sw_dir_ok = 0;
        for (uint32_t i = 1; i < sw.fats; i++) {
            if ((r = sw_read(sw.fat_lba + i * sw.fat_size + s, 1, sw_csec)))
                return r;
            if (memcmp(sw_dsec, sw_csec, 512)) {
                if ((r = sd_write(sw.fat_lba + i * sw.fat_size + s, 1, sw_dsec)))
                    return r;
                ++*mirrored;
            }
        }
    }
    return 0;
}

static uint32_t sw_cluster_lba(uint32_t c)
{
    return sw.data_lba + (c - 2) * sw.spc;
}

/* every directory entry's first cluster marked, the tree walked depth
 * first (the frames: where each open folder is) */
static int sw_walk_tree(void)
{
    struct frame {
        uint32_t cluster, lba, left, idx, sectors;
    } st[SWEEP_DEPTH];
    int top = 0, r;

    if (sw.fat32) {
        if (sw.root_cluster < 2 || sw.root_cluster >= sw.clusters + 2)
            return E_CHAIN;
        sw_mark(sw.root_cluster);
        st[0] = (struct frame){ sw.root_cluster, sw_cluster_lba(sw.root_cluster), sw.spc, 0, 1 };
    } else {
        st[0] = (struct frame){ 0, sw.root_lba, sw.root_sectors, 0, 1 };
    }
    while (top >= 0) {
        struct frame *f = &st[top];
        const uint8_t *e;
        uint32_t first;

        if (f->idx == 16) {             /* on to the next sector */
            f->idx = 0;
            f->lba++;
            if (!--f->left) {
                uint32_t nx;
                int kind;

                if (f->cluster < 2) {   /* FAT16's fixed root: its end */
                    top--;
                    continue;
                }
                if ((r = sw_fat_entry(f->cluster, &nx, &kind)))
                    return r;
                if (kind == SW_END) {
                    top--;
                    continue;
                }
                if (kind != SW_NEXT)
                    return E_CHAIN;
                f->cluster = nx;
                f->lba = sw_cluster_lba(nx);
                f->left = sw.spc;
            }
            if (++f->sectors > 4096)
                return E_CHAIN;         /* more than a folder holds: a loop */
        }
        if (!sw_dir_ok || sw_dir_at != f->lba) {
            sw_dir_ok = 0;
            if ((r = sw_read(f->lba, 1, sw_dsec)))
                return r;
            sw_dir_at = f->lba;
            sw_dir_ok = 1;
        }
        e = sw_dsec + 32 * f->idx++;
        if (e[0] == 0) {                /* the folder's end */
            top--;
            continue;
        }
        if (e[0] == 0xE5 || (e[11] & 0x0F) == 0x0F || e[11] & 0x08 || e[0] == '.')
            continue;                   /* deleted, long-name part, label, "." and ".." */
        first = sw_le16(e + 26) | (sw.fat32 ? sw_le16(e + 20) << 16 : 0);
        if (!first) {
            if (e[11] & 0x10)
                return E_CHAIN;         /* a folder with no cluster */
            continue;                   /* an empty file */
        }
        if (first < 2 || first >= sw.clusters + 2)
            return E_CHAIN;
        if (e[11] & 0x10) {
            if (sw_bit(sw_ref, first))
                return E_CHAIN;         /* reached already: a loop, or shared */
            sw_mark(first);
            if (top + 1 >= SWEEP_DEPTH)
                return E_CHAIN;
            st[++top] = (struct frame){ first, sw_cluster_lba(first), sw.spc, 0, 1 };
        } else {
            sw_mark(first);
        }
    }
    return 0;
}

int upd_sweep(uint8_t *mem, uint32_t room, uint32_t *freed, uint32_t *mirrored)
{
    uint32_t bytes;
    int r, kind;

    *freed = *mirrored = 0;
    sw_fat_ok = sw_dir_ok = 0;
    if (!mem || ((uintptr_t)mem & 3) || room < 3 * 512)
        return E_NOMEM;
    sw_fsec = mem;
    sw_dsec = mem + 512;
    sw_csec = mem + 1024;
    if ((r = sw_volume()))
        return r;
    bytes = sw_map_bytes();
    if (room < 3 * 512 + 2 * bytes)
        return E_NOMEM;
    sw_ref = mem + 1536;
    sw_multi = sw_ref + bytes;
    memset(sw_ref, 0, 2 * bytes);

    if ((r = sw_mirror(mirrored)))
        return r;
    /* every cluster another one points at */
    for (uint32_t c = 2; c < sw.clusters + 2; c++) {
        uint32_t nx;

        if ((r = sw_fat_entry(c, &nx, &kind)))
            return r;
        if (kind == SW_WRONG)
            return E_CHAIN;
        if (kind == SW_NEXT)
            sw_mark(nx);
    }
    if ((r = sw_walk_tree()))
        return r;
    /* each chain nothing reaches, given back if it runs into nothing else */
    for (uint32_t c = 2; c < sw.clusters + 2; c++) {
        uint32_t nx, x = c, n = 0;
        int safe = 1;

        if ((r = sw_fat_entry(c, &nx, &kind)))
            return r;
        if (kind == SW_FREE || kind == SW_BAD || sw_bit(sw_ref, c))
            continue;
        for (;;) {
            if ((r = sw_fat_entry(x, &nx, &kind)))
                return r;
            n++;
            if (kind == SW_END || kind == SW_FREE)
                break;
            if (kind != SW_NEXT || sw_bit(sw_multi, nx) || n > sw.clusters) {
                safe = 0;               /* runs into another chain, or loops */
                break;
            }
            x = nx;
        }
        if (!safe)
            continue;
        fat_stream_cancel(&(struct fat_stream){ c, 0, 0 });
        sw_fat_ok = 0;
        if ((r = sw_fat_entry(c, &nx, &kind)))
            return r;
        if (kind != SW_FREE)
            return E_CARD;              /* not written: the card failing */
        *freed += n;
    }
    return 0;
}
