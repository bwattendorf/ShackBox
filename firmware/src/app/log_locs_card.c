/* The logbook's station locations on the card (LOCS.TXT): see log_locs.h.
 * Its lines are never logged: only that it could not be read or written. */
#define LOG_TAG "locs"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "log_locs.h"
#include "sd_paths.h"

#define DATE 0x5D97                     /* no clock for files (as cert_store_card.c) */

static uint8_t buf[LOG_LOCS_FILE_MAX] __attribute__((aligned(4)));      /* the card's one task's */

int log_locs_load(struct log_loc out[LOG_LOCS_MAX])
{
    uint32_t dir, cluster, size;
    int r, n;

    memset(out, 0, LOG_LOCS_MAX * sizeof out[0]);
    if ((r = sdp_new_dir(SDP_BOOK, &dir)) || (r = fat_find_in(dir, BOOK_LOCS_FILE, 0, &cluster, &size)))
        return r == E_NOFILE ? 0 : r;
    if (size > sizeof buf)
        r = E_TOOBIG;
    else if (size)
        r = fat_load(cluster, size, buf, sizeof buf);
    if (r) {
        LOGW(BOOK_LOCS_FILE ": not read (%s)", error_name(r));
        return r;
    }
    n = log_locs_parse(buf, size, out);
    memset(buf, 0, sizeof buf);
    return n;
}

int log_locs_save(const struct log_loc *l, int n)
{
    uint32_t dir;
    int len = log_locs_write(l, n, buf, sizeof buf), r;

    if (len < 0)
        return E_TOOBIG;
    /* fat_write: the new file whole, then its name moved to it */
    if (!(r = sdp_write_dir(SDP_BOOK, DATE, 0, &dir)))
        r = fat_done(fat_write(dir, BOOK_LOCS_FILE, buf, (uint32_t)len, DATE, 0));
    memset(buf, 0, sizeof buf);
    if (r)
        LOGW(BOOK_LOCS_FILE ": not written (%s)", error_name(r));
    return r;
}
