/* Start-up SD-card self-test for ShackBox (shackbox-modes, crates/cardcheck
 * and crates/shackbox-ffi/src/cardcheck_if.rs): catch fake-capacity cards
 * and bad blocks before the firmware trusts the card, and read FAT32
 * geometry and free space.
 *
 * This library does no I/O. The firmware owns the FAT file system and the
 * card: it makes ONE scratch file in free space (so the user's files are
 * never touched outside it), asks sbx_cardck_plan() where to probe, writes
 * sbx_cardck_fill()'s pattern at each offset IN INCREASING ORDER, reads each
 * back and classifies it with sbx_cardck_read(), feeds the results to a
 * struct sbx_cardck, and reads the verdict. Delete the scratch file when
 * done.
 *
 * How a fake is caught: a counterfeit card wraps high addresses onto low
 * ones, so a write past the real flash overwrites an earlier probe; reading
 * that earlier probe then returns the later probe's pattern (ALIASED), which
 * the checker reports as a fake. The probe offsets are a power-of-two ladder
 * (0, 1, 2, 4, ... blocks) plus the last block, so the test writes only tens
 * of kilobytes however large the card claims to be, and catches the
 * power-of-two real sizes that counterfeit flash actually has. The scratch
 * file lies in free space, so the probe reaches only as far as the free
 * space extends: that is the honest limit of a quick, safe start-up check.
 *
 * Integers and pointers only (no float across the interface). PC-tested
 * against simulated cards; not yet run on a radio. */
#ifndef SHACKBOX_CARDCHECK_H
#define SHACKBOX_CARDCHECK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reading codes from sbx_cardck_read (also passed to sbx_cardck_observe). */
#define SBX_CARDCK_MATCH   0  /* read back its own pattern */
#define SBX_CARDCK_ALIASED 1  /* read back a different offset's pattern (fake) */
#define SBX_CARDCK_CORRUPT 2  /* our header but wrong body (worn/torn block) */
#define SBX_CARDCK_FOREIGN 3  /* not our data (dropped write, or other file) */

/* Verdict codes from sbx_cardck_verdict. */
#define SBX_CARDCK_HEALTHY    0
#define SBX_CARDCK_FAKE       1
#define SBX_CARDCK_BAD        2
#define SBX_CARDCK_INCOMPLETE 3

/* FAT32 error codes (sbx_cardck_fat32 returns them negated). */
#define SBX_CARDCK_FAT_E_SHORT        1  /* buffer under 512 bytes */
#define SBX_CARDCK_FAT_E_SIGNATURE    2  /* no 0x55AA */
#define SBX_CARDCK_FAT_E_BPS          3  /* bytes per sector not 512/1024/2048/4096 */
#define SBX_CARDCK_FAT_E_SPC          4  /* sectors per cluster bad */
#define SBX_CARDCK_FAT_E_FATS         5  /* FAT count not 1 or 2 */
#define SBX_CARDCK_FAT_E_RESERVED     6  /* no reserved sectors */
#define SBX_CARDCK_FAT_E_NOT_FAT32    7  /* FAT12/16 field non-zero */
#define SBX_CARDCK_FAT_E_TOTALS       8  /* zero totals or data region off the end */
#define SBX_CARDCK_FAT_E_FEW_CLUSTERS 9  /* under 65525 data clusters */

#define SBX_CARDCK_MAX_PROBES 64
#define SBX_CARDCK_WORDS      6   /* size of the opaque sbx_cardck, in 64-bit words */

/* The probe plan. Caller-owned; filled by sbx_cardck_plan(). */
struct sbx_cardck_plan {
    uint64_t block;                         /* block size in bytes */
    int32_t  count;                         /* number of probes */
    int32_t  _pad;
    uint64_t offsets[SBX_CARDCK_MAX_PROBES];/* probe offsets, sorted, count used */
};

/* The checker state. Opaque, caller-owned, 8-byte aligned; init before use. */
struct sbx_cardck {
    uint64_t _opaque[SBX_CARDCK_WORDS];
};

/* A verdict and its details. */
struct sbx_cardck_result {
    int32_t  verdict;              /* one of SBX_CARDCK_HEALTHY/FAKE/BAD/INCOMPLETE */
    uint32_t bad_count;           /* bad blocks (SBX_CARDCK_BAD) */
    uint64_t estimated_real_bytes;/* real size estimate (SBX_CARDCK_FAKE); the true
                                     size divides it, usually equals it */
    uint64_t verified_bytes;      /* distinct storage confirmed good */
    uint64_t first_bad_offset;    /* first bad block's offset (SBX_CARDCK_BAD) */
};

/* FAT32 geometry and free space. */
struct sbx_cardck_fat {
    uint64_t capacity_bytes;      /* total_sectors * bytes_per_sector (claimed) */
    uint64_t cluster_bytes;
    uint64_t total_clusters;      /* data clusters */
    uint64_t data_start_sector;
    uint64_t free_bytes;          /* valid only if has_free */
    uint32_t bytes_per_sector;
    uint32_t sectors_per_cluster;
    uint32_t reserved_sectors;
    uint32_t num_fats;
    uint32_t fat_sectors;         /* per FAT */
    uint32_t total_sectors;
    uint32_t root_cluster;
    uint32_t fsinfo_sector;
    int32_t  has_free;            /* 1 if free_bytes is known */
    int32_t  _pad;
};

/* Pattern: fill a probe block, and classify a block read back. */
int sbx_cardck_fill(uint64_t offset, uint32_t run_seed, uint8_t *buf, int len); /* 0, or -1 */
int sbx_cardck_read(uint64_t offset, uint32_t run_seed, const uint8_t *buf, int len,
                    uint64_t *stored_offset); /* SBX_CARDCK_*, or -1 */

/* Plan. */
int      sbx_cardck_plan(uint64_t scratch_bytes, int block, int max_blocks,
                         struct sbx_cardck_plan *out);            /* 0, or -1 */
int      sbx_cardck_plan_offset(const struct sbx_cardck_plan *p, int i, uint64_t *out); /* 0, or -1 */
int      sbx_cardck_plan_count(const struct sbx_cardck_plan *p);  /* count, or -1 */
uint64_t sbx_cardck_plan_write_bytes(const struct sbx_cardck_plan *p); /* count*block */

/* Checker. */
int sbx_cardck_init(struct sbx_cardck *c, int expected, uint64_t block); /* 0, or -1 */
int sbx_cardck_observe(struct sbx_cardck *c, uint64_t offset, int reading,
                       uint64_t stored_offset); /* 0, or -1 */
int sbx_cardck_verdict(const struct sbx_cardck *c, struct sbx_cardck_result *out); /* SBX_CARDCK_*, or -1 */

/* FAT32. boot512 required; fsinfo512 may be NULL (then has_free = 0). */
int sbx_cardck_fat32(const uint8_t *boot512, const uint8_t *fsinfo512,
                     struct sbx_cardck_fat *out); /* 0, or -SBX_CARDCK_FAT_E_* */
int sbx_cardck_fits_device(const struct sbx_cardck_fat *f,
                           uint64_t device_total_sectors); /* 1, 0, or -1 */

#ifdef __cplusplus
}
#endif

#endif
