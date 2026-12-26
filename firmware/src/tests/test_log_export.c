/* test_log_export: the LOG app's export (crates/logbook export through the
 * sbx_logj_export_* FFI). For each format (full ADIF, POTA, WWFF, SOTA, TQSL)
 * it writes a header and a record and reads the record back, and it checks the
 * date range leaves a contact out. Needs the library (LOG_HOST_LIB). */
#include <stdio.h>
#include "host.h"

#ifdef LOG_EXPORT_NO_LIB
int main(void)
{
    return check_done("test_log_export");
}
#else

#include <string.h>
#include "shackbox_logj.h"

/* a record built by the library (it carries a CK), then exported */
static int mkrec(uint8_t *out, int cap, const char *call, uint32_t date, const char *park,
                 const char *sota, const char *wwff)
{
    struct sbx_logj_entry e;

    memset(&e, 0, sizeof e);
    e.call = call;
    e.date = date;
    e.time = 181500;
    e.freq_hz = 14074000;
    e.mode = "FT8";
    e.grid = "FN42";
    e.station_callsign = "W1AW";
    e.their_park = park;
    e.my_park = "US-0001";
    e.their_sota = sota;
    e.their_wwff = wwff;
    e.id = 7;
    e.rev = 0;
    e.tsrc = 'G';
    return sbx_logj_write(&e, out, (uint32_t)cap);
}

/* read one exported record back; return 1 and fill call/has_* if found */
struct seen { int have; char call[16]; int has_pota, has_sota, has_wwff, has_mypota; };

static void grab(const struct sbx_logj_entry *e, void *user)
{
    struct seen *s = user;

    s->have = 1;
    snprintf(s->call, sizeof s->call, "%s", e->call ? e->call : "");
    s->has_pota = e->their_park && e->their_park[0];
    s->has_mypota = e->my_park && e->my_park[0];
    s->has_sota = e->their_sota && e->their_sota[0];
    s->has_wwff = e->their_wwff && e->their_wwff[0];
}

static struct seen read_back(const uint8_t *buf, int n)
{
    struct seen s;
    uint8_t line[512];

    memset(&s, 0, sizeof s);
    sbx_logj_read(buf, (uint32_t)n, line, sizeof line, 0, grab, &s, 0);  /* import parse */
    return s;
}

/* is @needle somewhere in @buf[0..n]? */
static int contains(const uint8_t *buf, int n, const char *needle)
{
    int m = (int)strlen(needle);

    for (int i = 0; i + m <= n; i++)
        if (!memcmp(buf + i, needle, (size_t)m))
            return 1;
    return 0;
}

int main(void)
{
    uint8_t rec[512], out[1024], line[512];
    int rn, hn, n;
    struct seen s;

    /* a POTA/SOTA/WWFF contact in range */
    rn = mkrec(rec, sizeof rec, "K1ABC", 20261220, "US-1234", "W1/AM-001", "KFF-0001");
    CHECK(rn > 0);

    /* every format: a header, then the record, then read it back */
    for (int fmt = SBX_LOGJ_EXPORT_FULL; fmt <= SBX_LOGJ_EXPORT_TQSL; fmt++) {
        hn = sbx_logj_export_header(fmt, out, sizeof out);
        CHECK(hn > 0);
        n = sbx_logj_export_record(rec, (uint32_t)rn, fmt, "", 0, 0, line, sizeof line,
                                   out + hn, (uint32_t)(sizeof out - hn));
        CHECK(n > 0);                   /* the contact belongs in every file */
        s = read_back(out, hn + n);
        CHECK(s.have);
        CHECK_STR(s.call, "K1ABC");
    }

    /* the POTA file carries a park reference (as the SIG scheme POTA uses) */
    hn = sbx_logj_export_header(SBX_LOGJ_EXPORT_POTA, out, sizeof out);
    n = sbx_logj_export_record(rec, (uint32_t)rn, SBX_LOGJ_EXPORT_POTA, "", 0, 0,
                               line, sizeof line, out + hn, (uint32_t)(sizeof out - hn));
    CHECK(n > 0);
    CHECK(contains(out + hn, n, "US-1234") || contains(out + hn, n, "US-0001"));

    /* the SOTA file carries the summit reference */
    hn = sbx_logj_export_header(SBX_LOGJ_EXPORT_SOTA, out, sizeof out);
    n = sbx_logj_export_record(rec, (uint32_t)rn, SBX_LOGJ_EXPORT_SOTA, "", 0, 0,
                               line, sizeof line, out + hn, (uint32_t)(sizeof out - hn));
    CHECK(n > 0);
    CHECK(contains(out + hn, n, "W1/AM-001"));

    /* the WWFF file carries the WWFF reference */
    hn = sbx_logj_export_header(SBX_LOGJ_EXPORT_WWFF, out, sizeof out);
    n = sbx_logj_export_record(rec, (uint32_t)rn, SBX_LOGJ_EXPORT_WWFF, "", 0, 0,
                               line, sizeof line, out + hn, (uint32_t)(sizeof out - hn));
    CHECK(n > 0);
    CHECK(contains(out + hn, n, "KFF-0001"));

    /* the date range leaves a contact out: before "from" and after "to" */
    n = sbx_logj_export_record(rec, (uint32_t)rn, SBX_LOGJ_EXPORT_FULL, "",
                               20261221, 0, line, sizeof line, out, sizeof out);
    CHECK_EQ(n, 0);                     /* 20261220 is before from=20261221 */
    n = sbx_logj_export_record(rec, (uint32_t)rn, SBX_LOGJ_EXPORT_FULL, "",
                               0, 20261219, line, sizeof line, out, sizeof out);
    CHECK_EQ(n, 0);                     /* 20261220 is after to=20261219 */
    n = sbx_logj_export_record(rec, (uint32_t)rn, SBX_LOGJ_EXPORT_FULL, "",
                               20261201, 20261231, line, sizeof line, out, sizeof out);
    CHECK(n > 0);                       /* in [20261201, 20261231] */

    /* an unknown format is refused */
    CHECK_EQ(sbx_logj_export_header(99, out, sizeof out), -1);

    return check_done("test_log_export");
}
#endif
