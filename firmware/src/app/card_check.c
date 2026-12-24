/* The SD card's start-up check: see card_check.h */
#include "lib.h"
#include "card_check.h"

static uint32_t le16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | le16(p + 2) << 16;
}

static int signed_55aa(const uint8_t *b)
{
    return b[510] == 0x55 && b[511] == 0xAA;
}

static int same512(const uint8_t *a, const uint8_t *b)
{
    return !memcmp(a, b, 512);
}

uint32_t card_check_mb(uint32_t sectors)
{
    return sectors / 2048u;
}

static int get(card_check_read rd, void *ctx, struct card_check_result *r, uint32_t lba, uint8_t *buf)
{
    r->reads++;
    return rd(lba, buf, ctx);
}

/* sector 0 an MBR whose first entry with a start is a partition: its start
 * (and *@size its sectors); 0 if not */
static uint32_t mbr_part(const uint8_t *s0, uint32_t *size)
{
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = s0 + 446 + 16 * i;

        if (e[4] && le32(e + 8)) {
            *size = le32(e + 12);
            return le32(e + 8);
        }
    }
    return 0;
}

/* the rung after @off: twice it, the last sector once that is past the
 * end, then @end (no more) */
static uint64_t next_rung(uint64_t off, uint32_t end)
{
    if (off + 1 >= end)
        return end;
    return off * 2 < end ? off * 2 : end - 1u;
}

int card_check_run(card_check_read rd, void *ctx, struct card_check_work *w, struct card_check_result *r)
{
    struct sbx_cardck_fat fat;
    uint32_t psize = 0, confirm;
    int e;

    memset(r, 0, sizeof *r);
    r->verdict = CC_NOT_CHECKED;
    if (get(rd, ctx, r, 0, w->s0) || !signed_55aa(w->s0))
        return r->verdict;
    /* the volume: sector 0 itself (no MBR), else the MBR's partition */
    memcpy(w->boot, w->s0, 512);
    if (sbx_cardck_fat32(w->boot, 0, &fat)) {
        r->part = mbr_part(w->s0, &psize);
        if (!r->part || get(rd, ctx, r, r->part, w->boot))
            return r->verdict;
    }
    /* FSInfo for the free count (only for the record); a failed read: none */
    {
        uint32_t fsi = le16(w->boot + 48);
        const uint8_t *info = fsi && fsi < 64 && !get(rd, ctx, r, r->part + fsi, w->buf) ? w->buf : 0;

        if ((e = sbx_cardck_fat32(w->boot, info, &fat)) != 0) {
            r->fat_error = e;
            return r->verdict;          /* FAT16, exFAT, damaged: not checked */
        }
    }
    r->end = r->part + fat.total_sectors;
    if (r->end < r->part)               /* wraps 32 bits: past 2 TB, not an SD card's FAT32 */
        return r->verdict;
    /* the second pair: the boot sector, at the same distance up from the
     * rung as it is from the start; no MBR (the boot sector is sector 0):
     * sector 1, FSInfo, into boot[] (the boot sector is read by now) */
    confirm = r->part ? r->part : 1;
    if (!r->part && get(rd, ctx, r, 1, w->boot))
        return r->verdict;
    r->verdict = CC_GOOD;
    /* the rungs: 1 MiB, 2, 4 ... MiB (sectors 2^11, 2^12 ...), then the
     * last sector (cardcheck's ladder: a fake's real size is a power of two) */
    for (uint64_t off = CC_MIN_LBA; off < r->end; off = next_rung(off, r->end)) {
        uint32_t lba = (uint32_t)off, at;

        r->rungs++;
        if (get(rd, ctx, r, lba, w->buf)) {
            r->verdict = CC_UNREADABLE;
            r->wrap = lba;
            return r->verdict;
        }
        if (!same512(w->buf, w->s0))
            continue;
        /* the start again: a wrap if the pair is the start's too (a copy
         * of sector 0 in a file, a disk image, has no boot sector just
         * there); a pair past the end: sector 0 alone decides */
        at = lba + confirm;
        if (at < r->end && at > lba) {
            if (get(rd, ctx, r, at, w->buf)) {
                r->verdict = CC_UNREADABLE;
                r->wrap = at;
                return r->verdict;
            }
            if (!same512(w->buf, w->boot))
                continue;
        }
        r->verdict = CC_FAKE;
        r->wrap = lba;
        return r->verdict;
    }
    return r->verdict;
}
