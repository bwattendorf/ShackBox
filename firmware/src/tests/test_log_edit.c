/* test_log_edit: LOG.BIN's edit core (apps/log/log_edit.c). A correction is
 * the whole record again at the next revision, with every field kept but the
 * ones changed; a deletion is a record with APP_SHACKBOX_DEL. Nothing is
 * rewritten in place. Runs against the real logbook library (sbx_logj_*),
 * which parses and writes the records; needs LOG_HOST_LIB. */
#include <stdio.h>
#include "host.h"

#ifdef LOG_EDIT_NO_LIB
int main(void)
{
    /* the library is not linked in this build: nothing to check here */
    return check_done("test_log_edit");
}
#else

#include <string.h>
#include "log_edit.h"
#include "shackbox_logj.h"

/* a parsed record, copied out of the parser's transient buffer */
struct cap {
    int have;
    uint32_t id, rev, date, time, freq;
    int deleted;
    char call[16], grid[12], name[24], comment[48], my_park[16];
};

static void grab(const struct sbx_logj_entry *e, void *user)
{
    struct cap *c = user;

    c->have = 1;
    c->id = e->id;
    c->rev = e->rev;
    c->date = e->date;
    c->time = e->time;
    c->freq = e->freq_hz;
    c->deleted = e->deleted;
    snprintf(c->call, sizeof c->call, "%s", e->call ? e->call : "");
    snprintf(c->grid, sizeof c->grid, "%s", e->grid ? e->grid : "");
    snprintf(c->name, sizeof c->name, "%s", e->name ? e->name : "");
    snprintf(c->comment, sizeof c->comment, "%s", e->comment ? e->comment : "");
    snprintf(c->my_park, sizeof c->my_park, "%s", e->my_park ? e->my_park : "");
}

/* read one record back, requiring our CK (so a bad check is caught) */
static struct cap readback(const uint8_t *rec, int n)
{
    struct cap c;
    uint8_t line[512];

    memset(&c, 0, sizeof c);
    sbx_logj_read(rec, (uint32_t)n, line, sizeof line, 1, grab, &c, 0);
    return c;
}

int main(void)
{
    uint8_t base[512], out[512];
    struct sbx_logj_entry e;
    struct log_edit d;
    struct cap c;
    int bn, n;

    /* a base contact, id 5 rev 0, written by the library (it carries a CK) */
    memset(&e, 0, sizeof e);
    e.call = "K1ABC";
    e.date = 20261220;
    e.time = 181522;
    e.freq_hz = 14074000;
    e.mode = "FT8";
    e.grid = "FN42";
    e.name = "AL";
    e.comment = "HELLO";
    e.my_park = "US-0001";
    e.id = 5;
    e.rev = 0;
    e.tsrc = 'G';
    bn = sbx_logj_write(&e, base, sizeof base);
    CHECK(bn > 0);

    /* load it */
    CHECK(log_edit_load(base, (uint32_t)bn, &d) == 1);
    CHECK_EQ(d.id, 5u);
    CHECK_EQ(d.rev, 0u);
    CHECK_STR(d.call, "K1ABC");
    CHECK_STR(d.grid, "FN42");
    CHECK_STR(d.my_park, "US-0001");    /* a "my" field preserved for round-trip */

    /* correct the call, the grid and the date */
    log_edit_set(&d, LE_CALL, "K1XYZ");
    log_edit_set(&d, LE_GRID, "FN31");
    log_edit_set(&d, LE_DATE, "20261231");

    n = log_edit_record(&d, out, sizeof out);
    CHECK(n > 0);

    /* read the correction back: same id, next revision, changes applied,
     * everything else kept, and a valid CK (readback requires it) */
    c = readback(out, n);
    CHECK(c.have);
    CHECK_EQ(c.id, 5u);
    CHECK_EQ(c.rev, 1u);                /* rev + 1 */
    CHECK(!c.deleted);
    CHECK_STR(c.call, "K1XYZ");
    CHECK_STR(c.grid, "FN31");
    CHECK_EQ(c.date, 20261231u);
    CHECK_STR(c.name, "AL");            /* not touched */
    CHECK_STR(c.comment, "HELLO");      /* not touched */
    CHECK_STR(c.my_park, "US-0001");    /* preserved */

    /* a deletion record: id 5, rev 2, APP_SHACKBOX_DEL, no fields but the id */
    n = log_edit_delete_record(5, 1, out, sizeof out);
    CHECK(n > 0);
    c = readback(out, n);
    CHECK(c.have);
    CHECK_EQ(c.id, 5u);
    CHECK_EQ(c.rev, 2u);                /* rev + 1 */
    CHECK(c.deleted);

    /* a field's label description exists for every editable field */
    for (int f = 0; f < LE_N; f++)
        CHECK(log_edit_fdesc((enum log_edit_field)f) != 0);

    return check_done("test_log_edit");
}
#endif
