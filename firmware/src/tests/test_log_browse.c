/* LOG.BIN's browse core (apps/log/log_browse.c): the one logbook resolved to
 * the winning, non-deleted revision of each contact (app/qso_resolve.c) and a
 * newest-first window of rows. An edited contact shows once at its latest, a
 * deleted one never, and the window pages through the whole count. Made-up
 * calls only. Needs the library (SBX_MODES_HOST_LIB) for the ADIF parse. */
#include <stdio.h>
#include <string.h>

#include "host.h"
#include "log_browse.h"
#include "qso_resolve.h"

#ifdef LOG_BROWSE_NO_LIB
int main(void)
{
    printf("test_log_browse: not run: no shackbox-modes PC build (SBX_MODES_HOST_LIB)\n");
    return check_done("test_log_browse");
}
#else

/* a made-up journal, one ADIF record a line, ended <EOR>:
 *   id1 K1AAA           a plain contact
 *   id2 K2BBB rev0->1   edited: the band changed 20M (14.074) -> 40M (7.074)
 *   id3 K3CCC rev0, then a rev-1 deletion: gone
 *   id4 K4DDD           a plain contact
 *   (unnumbered) U0EEE  an old record with no id: always kept */
static const char LOG[] =
    "<CALL:5>K1AAA<QSO_DATE:8>20261220<TIME_ON:6>120000<FREQ:9>14.074000<MODE:3>FT8"
    "<APP_SHACKBOX_ID:1>1<APP_SHACKBOX_REV:1>0<EOR>\r\n"
    "<CALL:5>K2BBB<QSO_DATE:8>20261220<TIME_ON:6>121000<FREQ:9>14.074000<MODE:3>FT8"
    "<APP_SHACKBOX_ID:1>2<APP_SHACKBOX_REV:1>0<EOR>\r\n"
    "<CALL:5>K2BBB<QSO_DATE:8>20261220<TIME_ON:6>121000<FREQ:8>7.074000<MODE:3>FT8"
    "<APP_SHACKBOX_ID:1>2<APP_SHACKBOX_REV:1>1<EOR>\r\n"
    "<CALL:5>K3CCC<QSO_DATE:8>20261220<TIME_ON:6>122000<FREQ:9>14.074000<MODE:3>FT8"
    "<APP_SHACKBOX_ID:1>3<APP_SHACKBOX_REV:1>0<EOR>\r\n"
    "<APP_SHACKBOX_ID:1>3<APP_SHACKBOX_REV:1>1<APP_SHACKBOX_DEL:1>Y<EOR>\r\n"
    "<CALL:5>K4DDD<QSO_DATE:8>20261220<TIME_ON:6>123000<FREQ:9>14.074000<MODE:3>FT8"
    "<APP_SHACKBOX_ID:1>4<APP_SHACKBOX_REV:1>0<EOR>\r\n"
    "<CALL:5>U0EEE<QSO_DATE:8>20261220<TIME_ON:6>124000<FREQ:9>14.074000<MODE:3>FT8<EOR>\r\n";

/* resolve the whole log and collect the file-order window [lo, hi) */
static struct log_win run(struct log_row *rows, uint32_t want, uint32_t lo, uint32_t hi)
{
    struct qso_rslot slots[32];
    struct log_win w;

    log_win_reset(&w, rows, want, lo, hi);
    qso_rslv_feed((const uint8_t *)LOG, (uint32_t)(sizeof LOG - 1), slots, 32, log_win_emit, &w);
    return w;
}

static int saw(const struct log_win *w, const char *call)
{
    for (uint32_t i = 0; i < w->got; i++)
        if (!strcmp(w->rows[i].call, call))
            return 1;
    return 0;
}

int main(void)
{
    struct log_row rows[8];
    struct log_win w;

    /* the count: four winning, non-deleted contacts (K3CCC is deleted) */
    w = run(rows, 0, 0, 0);
    CHECK_EQ(w.total, 4u);
    CHECK_EQ(w.got, 0u);

    /* the deleted contact is in no window */
    w = run(rows, 8, 0, 8);
    CHECK_EQ(w.got, 4u);
    CHECK(!saw(&w, "K3CCC"));
    CHECK(saw(&w, "K1AAA") && saw(&w, "K2BBB") && saw(&w, "K4DDD") && saw(&w, "U0EEE"));

    /* the edited contact shows once, at its latest revision (40 m, 7.074) */
    {
        int seen = 0;
        for (uint32_t i = 0; i < w.got; i++)
            if (!strcmp(w.rows[i].call, "K2BBB")) {
                seen++;
                CHECK_EQ(w.rows[i].freq_hz, 7074000u);
                CHECK_EQ(w.rows[i].id, 2u);
                CHECK_EQ(w.rows[i].rev, 1u);    /* delete must target the winning rev */
            }
        CHECK_EQ(seen, 1);
    }

    /* the newest page (want 2) is the last window of the count, file order
     * [2, 4) = K4DDD then U0EEE; the page shows them newest first */
    w = run(rows, 2, 2, 4);
    CHECK_EQ(w.got, 2u);
    CHECK_STR(w.rows[0].call, "K4DDD");
    CHECK_STR(w.rows[1].call, "U0EEE");    /* the newest; the page reverses for display */

    /* the older page, file order [0, 2) = K1AAA then K2BBB */
    w = run(rows, 2, 0, 2);
    CHECK_EQ(w.got, 2u);
    CHECK_STR(w.rows[0].call, "K1AAA");
    CHECK_STR(w.rows[1].call, "K2BBB");

    return check_done("test_log_browse");
}

#endif
