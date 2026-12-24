/* The SD card's start-up check (card_check.c): is the card as big as it
 * says? A fake-capacity card (counterfeit flash) claims more than it
 * holds and wraps the addresses past its real flash onto the start, so
 * a sector read from far up the card gives back a low one. This check
 * only READS: sector 0 (the MBR or the boot sector), the FAT32 boot
 * sector and FSInfo (read through shackbox-modes' cardcheck,
 * sbx_cardck_fat32), then one sector at each rung of cardcheck's power-of-
 * two ladder (cardcheck's: 1 MiB, 2, 4 ... and the last sector) up to the end the volume claims, each
 * compared with sector 0 and, to be sure, a second pair (the boot
 * sector's, or sector 1's). A rung that reads back the start is where
 * the card wraps: the card is fake, and that is about its real size. A
 * read that fails inside the size claimed is said too. Nothing is
 * written, nothing formatted, no file made: a fake card is only named
 * (the log's W line, a note on the screen), never changed. About 60
 * sector reads, a few ms.
 *
 * Its limits: a fake whose real size is not a power of two that a rung
 * lands on, or one that gives back zeros or 0xFF past its flash instead
 * of wrapping, passes (a full fill would find those; this quick check
 * does not write); a card not FAT32 (a small FAT16 one) is not checked.
 *
 * Pure: the card through @rd, no heap, no static state. */
#ifndef CARD_CHECK_H
#define CARD_CHECK_H

#include <stdint.h>
#include "shackbox_cardcheck.h"

enum card_check_verdict {
    CC_NOT_CHECKED,                     /* no card read, or not an MBR/FAT32 card: nothing said */
    CC_GOOD,                            /* every rung read back its own sector */
    CC_FAKE,                            /* a rung read back the card's start: it wraps */
    CC_UNREADABLE,                      /* a sector inside the size claimed could not be read */
};

#define CC_MIN_LBA 2048u                /* the lowest rung looked at: 1 MiB (no card is smaller) */

/* the sectors' room, the caller's (the remote task's heap) */
struct card_check_work {
    uint8_t s0[512], boot[512], buf[512];
};

struct card_check_result {
    int verdict;                        /* enum card_check_verdict */
    int fat_error;                      /* CC_NOT_CHECKED: sbx_cardck_fat32's -E, or 0 */
    uint32_t part;                      /* the volume's first sector (0: no MBR) */
    uint32_t end;                       /* the sector after the volume's last: the size claimed */
    uint32_t wrap;                      /* CC_FAKE: the rung that wrapped (about the real size);
                                         * CC_UNREADABLE: the sector that failed */
    int reads;                          /* sectors read */
    int rungs;                          /* rungs looked at */
};

/* a sector (512 bytes) into @buf: 0, or an E_ code */
typedef int (*card_check_read)(uint32_t lba, void *buf, void *ctx);

/* The check, into @r; its verdict */
int card_check_run(card_check_read rd, void *ctx, struct card_check_work *w, struct card_check_result *r);

/* MB (2^20 bytes) of @sectors */
uint32_t card_check_mb(uint32_t sectors);

#endif
