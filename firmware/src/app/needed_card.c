/* See needed_card.h. The card owner's side of the needed flags. */
#include "needed_card.h"

#include <stdint.h>
#include <string.h>

#include "needed.h"
#include "qso_resolve.h"

#if NEEDED_BUILD

#include "qso_log.h"     /* qso_log_status: the newest contact id */
#include "qso_time.h"    /* qso_time_now: the UTC for a decode's date */
#include "sd_paths.h"    /* SDP_BOOK, BOOK_LOG_FILE, BOOK_NEEDED_FILE, BOOK_AWARDS_FILE */
#include "settings.h"    /* settings_get: the "Needed marks" switch */
#include "fat.h"         /* sdp_find is in sd_paths.h; fat_load / fat_write here */
#define LOG_TAG "needed"
#include "log.h"         /* LOGI / LOGW */

extern void *pvPortMalloc(unsigned long n);
extern void vPortFree(void *p);

/* The most of LOG.ADI we read into the heap for one rebuild. A realistic
 * beta log is far smaller; a log larger than the heap can lend is left "not
 * indexed" with a logged reason (the streaming rebuild is the TODO). */
#ifndef NC_LOG_CAP
#define NC_LOG_CAP (256u * 1024u)
#endif
#ifndef NC_IDS_MAX
#define NC_IDS_MAX 8192u /* id-table slots at most (16 B each -> 128 kB) */
#endif

static int g_recheck = 1; /* check once at start */
static uint32_t g_awards_pending;
static int g_awards_dirty;

void needed_card_recheck(void) { g_recheck = 1; }

void needed_card_set_awards(uint32_t mask)
{
    g_awards_pending = mask;
    g_awards_dirty = 1;
    g_recheck = 1;
}

/* --- the pure fold (host-tested) --- */

static void fold_one(const uint8_t *rec, uint32_t n, void *user)
{
    (void)user;
    needed_index_add_adif((const char *)rec, (int)n);
}

int needed_card_fold(const uint8_t *log, uint32_t len, uint32_t log_id,
                     void *slots, uint32_t nslots)
{
    int overflow;
    needed_index_begin(log_id);
    overflow = qso_rslv_feed(log, len, (struct qso_rslot *)slots, nslots, fold_one, 0);
    needed_index_done();
    return overflow;
}

/* --- the card glue --- */

/* the newest contact id the logbook holds now (0 none) */
static uint32_t newest_id(void)
{
    struct qso_log_status s;
    qso_log_status(&s);
    return s.next_id ? s.next_id - 1u : 0u;
}

/* try to load BOOK\NEEDED.BIN and accept it only for @log_id; 1 if the
 * store is now good, 0 otherwise */
static int try_load(uint32_t log_id)
{
    uint32_t dir, cl, size;
    uint8_t *buf;
    int ok;
    if (sdp_find(SDP_BOOK, BOOK_NEEDED_FILE, &dir, &cl, &size) || !size ||
        size > needed_store_max_bytes())
        return 0;
    buf = pvPortMalloc(size);
    if (!buf)
        return 0;
    ok = (fat_load(cl, size, buf, size) == 0) && needed_store_load(buf, size, log_id) == 1;
    vPortFree(buf);
    return ok;
}

/* rebuild from BOOK\LOG.ADI and save BOOK\NEEDED.BIN; 1 if the store is
 * now good, 0 if it could not be built (left not indexed) */
static int rebuild(uint32_t log_id)
{
    uint32_t dir, cl, size, nslots, tbytes, sbytes, bufsz;
    uint8_t *buf;
    struct qso_rslot *slots;
    int save;

    if (sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size))
        return 0; /* no logbook yet: nothing to index (stays not indexed) */
    if (size == 0) {
        /* an empty log: an empty store that is still "good through" log 0 */
        needed_index_begin(log_id);
        needed_index_done();
        return needed_is_indexed();
    }
    if (size > NC_LOG_CAP) {
        LOGW("needed: log %lu B > %lu cap; not indexed (needs streaming rebuild)",
             (unsigned long)size, (unsigned long)NC_LOG_CAP);
        return 0;
    }
    /* one id-table slot per ~48 bytes of log, kept under ~70 % full */
    nslots = size / 48u + 64u;
    if (nslots > NC_IDS_MAX)
        nslots = NC_IDS_MAX;
    tbytes = nslots * (uint32_t)sizeof(struct qso_rslot);
    /* one buffer serves the log read and then the saved store (far smaller) */
    sbytes = needed_store_max_bytes();
    bufsz = size > sbytes ? size : sbytes;
    buf = pvPortMalloc(bufsz);
    slots = pvPortMalloc(tbytes);
    if (!buf || !slots) {
        if (buf)
            vPortFree(buf);
        if (slots)
            vPortFree(slots);
        LOGW("needed: no heap to index the log (%lu + %lu B); not indexed",
             (unsigned long)size, (unsigned long)tbytes);
        return 0;
    }
    if (fat_load(cl, size, buf, size) != 0) {
        vPortFree(buf);
        vPortFree(slots);
        return 0;
    }
    if (needed_card_fold(buf, size, log_id, slots, nslots))
        LOGW("needed: many contacts; the index may over-count (id table full)");
    /* save NEEDED.BIN (reuse the buffer: it was sized to hold the store) */
    save = needed_store_save(buf, bufsz);
    if (save > 0) {
        if (sdp_write_dir(SDP_BOOK, 0, 0, &dir) == 0)
            fat_write(dir, BOOK_NEEDED_FILE, buf, (uint32_t)save, 0, 0);
        else
            LOGW("needed: indexed, but BOOK folder not writable; not saved");
    }
    vPortFree(buf);
    vPortFree(slots);
    return needed_is_indexed();
}

/* the on-mask from BOOK\AWARDS.TXT (the "Awards I flag" page); all awards
 * when the file is missing or empty, so the marks work before the page is
 * ever opened */
static uint32_t awards_mask(void)
{
    uint32_t dir, cl, size, mask = 0xFFFFFFFFu;
    uint8_t *buf;
    if (sdp_find(SDP_BOOK, BOOK_AWARDS_FILE, &dir, &cl, &size) || !size || size > 4096u)
        return mask;
    buf = pvPortMalloc(size);
    if (!buf)
        return mask;
    if (fat_load(cl, size, buf, size) == 0)
        mask = needed_awards_load(buf, size);
    vPortFree(buf);
    return mask ? mask : 0xFFFFFFFFu;
}

uint32_t needed_card_awards(void)
{
    if (needed_is_on())
        return needed_awards_mask();
    return awards_mask();
}

/* write BOOK\AWARDS.TXT for @mask (one award name a line, readable) */
static void write_awards(uint32_t mask)
{
    uint32_t dir;
    char buf[1024];
    int n = needed_awards_save(mask, buf, sizeof buf);
    if (n <= 0)
        return;
    if (sdp_write_dir(SDP_BOOK, 0, 0, &dir) == 0)
        fat_write(dir, BOOK_AWARDS_FILE, (const uint8_t *)buf, (uint32_t)n, 0, 0);
    else
        LOGW("needed: BOOK folder not writable; awards not saved");
}

void needed_card_poll(void)
{
    struct settings st;
    uint32_t date, time, log_id;
    int want;

    if (!g_recheck)
        return;
    if (g_awards_dirty) {               /* the page picked a new set of awards */
        write_awards(g_awards_pending);
        if (needed_is_on())
            needed_set_awards(g_awards_pending);
        g_awards_dirty = 0;
    }
    settings_get(&st);
    want = st.needed_marks == NEEDED_SAVED_ON;
    if (want && !needed_is_on()) {              /* turn the engine on: lend the heap */
        if (!needed_set_on(1, awards_mask())) {
            LOGW("needed: no heap to turn the flags on; off");
            g_recheck = 0;
            return;
        }
        LOGI("needed: flags ON");
    } else if (!want && needed_is_on()) {       /* turn it off: give the heap back */
        needed_set_on(0, 0);
        LOGI("needed: flags OFF");
        g_recheck = 0;
        return;
    }
    if (!needed_is_on()) {
        g_recheck = 0;
        return;
    }
    if (qso_time_now(&date, &time, 0))          /* a valid clock: so a decode carries a date */
        needed_set_now(date, time);
    g_recheck = 0;
    if (needed_is_indexed())
        return;
    log_id = newest_id();
    if (try_load(log_id)) {
        LOGI("needed: store loaded, good through contact %lu", (unsigned long)log_id);
        return;
    }
    if (rebuild(log_id))
        LOGI("needed: store rebuilt through contact %lu", (unsigned long)log_id);
    /* else: left "not indexed"; the reason was logged */
}

#else /* !NEEDED_BUILD */

void needed_card_poll(void) {}
void needed_card_recheck(void) {}
void needed_card_set_awards(uint32_t mask) { (void)mask; }
uint32_t needed_card_awards(void) { return 0; }
int needed_card_fold(const uint8_t *log, uint32_t len, uint32_t log_id,
                     void *slots, uint32_t nslots)
{
    (void)log; (void)len; (void)log_id; (void)slots; (void)nslots;
    return 0;
}

#endif /* NEEDED_BUILD */
