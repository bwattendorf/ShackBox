/* LOG.BIN's search filter (apps/log/log_search.c): each filter the order
 * lists — call, date range, band, mode, park, summit, not-confirmed,
 * not-sent. Made-up calls only. Needs the library (SBX_MODES_HOST_LIB) for
 * band and mode class. */
#include <string.h>

#include "host.h"
#include "log_search.h"

#ifdef LOG_SEARCH_NO_LIB
int main(void)
{
    printf("test_log_search: not run: no shackbox-modes PC build (SBX_MODES_HOST_LIB)\n");
    return check_done("test_log_search");
}
#else

static struct sbx_logj_entry mk(const char *call, uint32_t date, uint32_t freq,
                                const char *mode, uint8_t conf, const char *park,
                                const char *sota)
{
    struct sbx_logj_entry e;
    memset(&e, 0, sizeof e);
    e.call = call;
    e.date = date;
    e.freq_hz = freq;
    e.mode = mode;
    e.submode = "";
    e.conf = conf;
    e.their_park = park;
    e.their_sota = sota;
    return e;
}

int main(void)
{
    struct sbx_logj_entry e1 = mk("K1AAA", 20261220, 14074000, "FT8", 0, "", "");
    struct sbx_logj_entry e2 = mk("K2BBB", 20261101, 7074000, "CW", 2, "US-1234", "");
    struct sbx_logj_entry e3 = mk("K3CCC", 20261215, 14074000, "SSB", 0, "", "W1/AM-001");
    struct log_filter f;

    /* match everything */
    log_filter_all(&f);
    CHECK(!log_filter_active(&f));
    CHECK(log_match(&e1, &f, 0) && log_match(&e2, &f, 1) && log_match(&e3, &f, 0));

    /* by call, a substring, case-insensitive */
    log_filter_all(&f);
    strcpy(f.call, "K2");
    CHECK(log_filter_active(&f));
    CHECK(!log_match(&e1, &f, 0) && log_match(&e2, &f, 0) && !log_match(&e3, &f, 0));
    log_filter_all(&f);
    strcpy(f.call, "bbb");              /* lower case must still match K2BBB */
    CHECK(log_match(&e2, &f, 0) && !log_match(&e1, &f, 0));

    /* a date range */
    log_filter_all(&f);
    f.from = 20261210;
    CHECK(log_match(&e1, &f, 0) && !log_match(&e2, &f, 0) && log_match(&e3, &f, 0));
    log_filter_all(&f);
    f.to = 20261210;
    CHECK(!log_match(&e1, &f, 0) && log_match(&e2, &f, 0) && !log_match(&e3, &f, 0));
    log_filter_all(&f);
    f.from = 20261214;
    f.to = 20261216;
    CHECK(!log_match(&e1, &f, 0) && !log_match(&e2, &f, 0) && log_match(&e3, &f, 0));

    /* by band (the filter uses the library's own band id) */
    log_filter_all(&f);
    f.band = sbx_logj_band_id(7074000);
    CHECK(!log_match(&e1, &f, 0) && log_match(&e2, &f, 0) && !log_match(&e3, &f, 0));

    /* by mode class */
    log_filter_all(&f);
    f.mode_class = sbx_logj_mode_class("CW", "");
    CHECK(log_match(&e2, &f, 0) && !log_match(&e1, &f, 0) && !log_match(&e3, &f, 0));
    log_filter_all(&f);
    f.mode_class = sbx_logj_mode_class("SSB", "");
    CHECK(log_match(&e3, &f, 0) && !log_match(&e2, &f, 0));

    /* by park and by summit */
    log_filter_all(&f);
    strcpy(f.park, "US-1234");
    CHECK(log_match(&e2, &f, 0) && !log_match(&e1, &f, 0) && !log_match(&e3, &f, 0));
    log_filter_all(&f);
    strcpy(f.summit, "W1/AM");
    CHECK(log_match(&e3, &f, 0) && !log_match(&e2, &f, 0));

    /* not confirmed (the record's own conf flags) */
    log_filter_all(&f);
    f.unconfirmed = 1;
    CHECK(log_match(&e1, &f, 0) && log_match(&e3, &f, 0) && !log_match(&e2, &f, 0));

    /* not sent (the caller's LOG.STA lookup) */
    log_filter_all(&f);
    f.unsent = 1;
    CHECK(log_match(&e1, &f, 0) && !log_match(&e1, &f, 1));

    /* filters combine (and) */
    log_filter_all(&f);
    f.mode_class = sbx_logj_mode_class("FT8", "");
    f.from = 20261218;
    CHECK(log_match(&e1, &f, 0) && !log_match(&e3, &f, 0));  /* e3 is SSB and older */

    return check_done("test_log_search");
}

#endif
