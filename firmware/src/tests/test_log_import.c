/* test_log_import: the LOG app's import dedup (apps/log/log_import.c) with
 * keys from the real library (sbx_logj_import_key). A re-import of the same
 * record adds nothing; a contact within 30 minutes is a duplicate; one past
 * 30 minutes, or a different call, is new; a record with no time is always
 * kept. Needs the library (LOG_HOST_LIB). */
#include <stdio.h>
#include "host.h"

#ifdef LOG_IMPORT_NO_LIB
int main(void)
{
    return check_done("test_log_import");
}
#else

#include <string.h>
#include "log_import.h"
#include "shackbox_logj.h"

/* a record built by the library, then its import key */
static int key_of(const char *call, uint32_t date, uint32_t time,
                  uint32_t *h, int *band, int *cls, int64_t *stamp)
{
    struct sbx_logj_entry e;
    uint8_t rec[512], line[512];
    int n;

    memset(&e, 0, sizeof e);
    e.call = call;
    e.date = date;
    e.time = time;
    e.freq_hz = 14074000;           /* 20 m */
    e.mode = "FT8";
    e.id = 0;
    e.tsrc = date ? 'G' : 'M';
    n = sbx_logj_write(&e, rec, sizeof rec);
    if (n <= 0)
        return -1;
    return sbx_logj_import_key(rec, (uint32_t)n, line, sizeof line, h, band, cls, stamp);
}

/* key + dedup in one go */
static int seen(struct imp_slot *t, uint32_t n, const char *call, uint32_t date, uint32_t time)
{
    uint32_t h = 0;
    int band = 0, cls = 0, kr;
    int64_t stamp = 0;

    kr = key_of(call, date, time, &h, &band, &cls, &stamp);
    if (kr <= 0)                    /* 0 = no call (shouldn't happen here) */
        return -1;
    return imp_seen(t, n, h, band, cls, stamp, kr == 2);
}

int main(void)
{
    struct imp_slot table[64];

    imp_reset(table, 64);

    /* A new contact is kept, then the same record is a duplicate */
    CHECK_EQ(seen(table, 64, "K1ABC", 20261220, 181500), 0);  /* new */
    CHECK_EQ(seen(table, 64, "K1ABC", 20261220, 181500), 1);  /* same file twice */

    /* within 30 minutes (29 min later): a duplicate */
    CHECK_EQ(seen(table, 64, "K1ABC", 20261220, 184400), 1);

    /* past 30 minutes (31 min later): a new contact */
    CHECK_EQ(seen(table, 64, "K1ABC", 20261220, 184600), 0);

    /* a different call: new */
    CHECK_EQ(seen(table, 64, "W2XYZ", 20261220, 181500), 0);

    /* the day before at the same clock time: not within 30 minutes, so new */
    CHECK_EQ(seen(table, 64, "K1ABC", 20261219, 181500), 0);

    /* a record with no usable time is always kept, twice */
    {
        uint32_t h = 0;
        int band = 0, cls = 0, kr;
        int64_t stamp = 0;

        kr = key_of("N5NO", 0, 0, &h, &band, &cls, &stamp);   /* no date/time */
        CHECK_EQ(kr, 1);            /* a contact, but no usable time */
        CHECK_EQ(imp_seen(table, 64, h, band, cls, stamp, 0), 0);
        CHECK_EQ(imp_seen(table, 64, h, band, cls, stamp, 0), 0);  /* still kept */
    }

    /* a record with no call at all returns 0 from the key FFI (skip it) */
    {
        struct sbx_logj_entry e;
        uint8_t rec[512], line[512];
        uint32_t h = 0;
        int band = 0, cls = 0, n;
        int64_t stamp = 0;

        memset(&e, 0, sizeof e);
        e.date = 20261220;
        e.time = 120000;
        e.mode = "FT8";
        e.id = 9;                   /* a numbered record with no call: a deletion-like */
        e.tsrc = 'M';
        n = sbx_logj_write(&e, rec, sizeof rec);
        CHECK(n > 0);
        CHECK_EQ(sbx_logj_import_key(rec, (uint32_t)n, line, sizeof line, &h, &band, &cls, &stamp), 0);
    }

    /* a full table: new keys past the capacity are kept but not checked
     * (IMP_FULL), so counts can be high, never low (duplicates may slip in) */
    {
        struct imp_slot tiny[2];
        uint32_t h;
        int band, cls;
        int64_t stamp;

        imp_reset(tiny, 2);
        band = 8;
        cls = 3;
        stamp = 100000;
        h = 1001;
        CHECK_EQ(imp_seen(tiny, 2, h, band, cls, stamp, 1), IMP_NEW);   /* slot 1 */
        CHECK_EQ(imp_seen(tiny, 2, h + 1, band, cls, stamp, 1), IMP_NEW);  /* slot 2: full */
        CHECK_EQ(imp_seen(tiny, 2, h + 2, band, cls, stamp, 1), IMP_FULL);  /* no room */
        CHECK_EQ(imp_seen(tiny, 2, h, band, cls, stamp, 1), IMP_DUP);   /* still finds a dup */
        /* a zero-slot table checks nothing */
        CHECK_EQ(imp_seen(tiny, 0, h, band, cls, stamp, 1), IMP_FULL);
    }

    return check_done("test_log_import");
}
#endif
