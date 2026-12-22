/* DMR/P25 contact picker over the on-card IDS.BIN database (shackbox-modes,
 * crates/ids and crates/shackbox-ffi/src/ids_if.rs).
 *
 * IDS.BIN is OpenDMR's "ODID" format (\IC-705\IDS.BIN, built on the PC from
 * RadioID's user list): for a DMR or P25 ID, the callsign, operator name and
 * place. The firmware already looks one ID up (firmware/src/app/ids.c); these
 * calls search the same file the other way, as a picker does:
 *   - by ID decimal prefix (fast: it uses the file's block index),
 *   - by callsign prefix,
 *   - by operator name (substring).
 * Results come back sorted by ID ascending, a page of 8 at a time.
 *
 * The firmware gives size and read callbacks over the file (FAT), the same
 * shape sbx_mapfile_* use. Each call opens the file, searches and fills the
 * caller's page; there is no handle to keep. The only working memory is one
 * reader on the stack (about 0.6 kB) plus the page. A bad or cut file is a
 * negative code, never a crash. Integers and pointers only; one task; the
 * callbacks must not call back into this interface. */
#ifndef SHACKBOX_IDS_H
#define SHACKBOX_IDS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct sbx_ids_src {
    uint32_t (*size)(void *ctx);                                            /* file size in bytes */
    uint32_t (*read)(void *ctx, uint32_t offset, uint8_t *buf, uint32_t n); /* bytes read */
    void *ctx;
};

/* One contact. The text fields are NUL-terminated (sizes as the firmware's
 * struct ids_info). */
struct sbx_ids_info {
    uint32_t id;
    char callsign[16];
    char name[48];
    char city[40];
    char state[32];
    char country[32];
};

#define SBX_IDS_PAGE 8

struct sbx_ids_page {
    struct sbx_ids_info items[SBX_IDS_PAGE];
    uint32_t count;   /* results filled, 0..SBX_IDS_PAGE */
    uint32_t more;    /* 1 if at least one more match follows this page */
    uint32_t skipped; /* matches skipped to reach this page */
};

/* What to search for. */
enum {
    SBX_IDS_BY_ID = 0,   /* IDs whose decimal text starts with the query */
    SBX_IDS_BY_CALL = 1, /* callsigns that start with the query (case-insensitive) */
    SBX_IDS_BY_NAME = 2  /* operators whose name contains the query (case-insensitive) */
};

/* Open and validate the file (header checks as in the firmware's ids.c).
 * 0 if it is a usable IDS.BIN, else negative: -1 too short, -2 not ODID,
 * -3 unknown version, -4 bad header, -7 bad arguments. */
int sbx_ids_open(const struct sbx_ids_src *src);

/* Search and fill `out` with page `page` (0-based) of matches, sorted by ID
 * ascending, at most SBX_IDS_PAGE per page. `kind` is one of SBX_IDS_BY_*.
 * `text`/`text_len` is the query (need not be NUL-terminated); an empty,
 * over-long or non-UTF-8 query matches nothing. Returns the number of results
 * placed on the page (0..SBX_IDS_PAGE), or negative: an open error as above,
 * or -7 bad arguments. */
int sbx_ids_search(const struct sbx_ids_src *src, int kind, const char *text, uint32_t text_len,
                   uint32_t page, struct sbx_ids_page *out);

#ifdef __cplusplus
}
#endif

#endif
