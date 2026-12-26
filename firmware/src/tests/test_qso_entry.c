/* The pure logic of the one-touch entry card (app/qso_entry_logic.c): the
 * radio mode -> ADIF mode and submode map (the DV kind in the submode), the
 * PATH -> PROP_MODE map, the report defaults, a draft turned into the record
 * qso_save writes, and the duplicate check. No LVGL, no radio, no card.
 * Calls made up (K1ABC, W1AW). */
#include <stdio.h>
#include <string.h>
#include "rtos.h"
#include "../app/qso_entry_logic.c"

static void test_mode_map(void)
{
    const char *m, *s;

    qso_mode_adif(RADIO_USB, &m, &s);  CHECK_STR(m, "SSB");  CHECK_STR(s, "USB");
    qso_mode_adif(RADIO_LSB, &m, &s);  CHECK_STR(m, "SSB");  CHECK_STR(s, "LSB");
    qso_mode_adif(RADIO_CW, &m, &s);   CHECK_STR(m, "CW");   CHECK_STR(s, "");
    qso_mode_adif(RADIO_CWR, &m, &s);  CHECK_STR(m, "CW");   CHECK_STR(s, "");
    qso_mode_adif(RADIO_RTTY, &m, &s); CHECK_STR(m, "RTTY"); CHECK_STR(s, "");
    qso_mode_adif(RADIO_AM, &m, &s);   CHECK_STR(m, "AM");   CHECK_STR(s, "");
    qso_mode_adif(RADIO_FM, &m, &s);   CHECK_STR(m, "FM");   CHECK_STR(s, "");
    qso_mode_adif(RADIO_WFM, &m, &s);  CHECK_STR(m, "FM");   CHECK_STR(s, "");
    /* the DV kind is always in the submode */
    qso_mode_adif(RADIO_DV, &m, &s);   CHECK_STR(m, "DSTAR"); CHECK_STR(s, "DSTAR");
    qso_mode_adif(RADIO_DMR, &m, &s);  CHECK_STR(m, "DMR");   CHECK_STR(s, "DMR");
    qso_mode_adif(RADIO_YSF, &m, &s);  CHECK_STR(m, "C4FM");  CHECK_STR(s, "C4FM");
    qso_mode_adif(RADIO_M17, &m, &s);  CHECK_STR(m, "M17");   CHECK_STR(s, "M17");
    qso_mode_adif(RADIO_P25, &m, &s);  CHECK_STR(m, "DIGITALVOICE"); CHECK_STR(s, "P25");
    qso_mode_adif(RADIO_NXDN48, &m, &s); CHECK_STR(m, "DIGITALVOICE"); CHECK_STR(s, "NXDN");
    qso_mode_adif(RADIO_NXDN96, &m, &s); CHECK_STR(m, "DIGITALVOICE"); CHECK_STR(s, "NXDN");
    qso_mode_adif(RADIO_FDV, &m, &s);  CHECK_STR(m, "DIGITALVOICE"); CHECK_STR(s, "FREEDV");
}

static void test_path_prop(void)
{
    CHECK(qso_path_prop(QSO_PATH_DIRECT) == 0);
    CHECK_STR(qso_path_prop(QSO_PATH_RPT), "RPT");
    CHECK_STR(qso_path_prop(QSO_PATH_INET), "INTERNET");
    CHECK_STR(qso_path_prop(QSO_PATH_SAT), "SAT");
}

static void test_defaults(void)
{
    struct qso_draft d;

    memset(&d, 0, sizeof d);
    d.mode = RADIO_USB;
    qso_draft_defaults(&d);
    CHECK_STR(d.rst_sent, "59");
    CHECK_STR(d.rst_rcvd, "59");

    memset(&d, 0, sizeof d);
    d.mode = RADIO_CW;
    qso_draft_defaults(&d);
    CHECK_STR(d.rst_sent, "599");
    CHECK_STR(d.rst_rcvd, "599");

    /* a report a page set is left as it is */
    memset(&d, 0, sizeof d);
    d.mode = RADIO_USB;
    memcpy(d.rst_sent, "-08", 4);
    qso_draft_defaults(&d);
    CHECK_STR(d.rst_sent, "-08");
    CHECK_STR(d.rst_rcvd, "59");
}

static void test_to_entry(void)
{
    struct qso_draft d;
    struct sbx_logj_entry e;

    memset(&d, 0, sizeof d);
    memcpy(d.call, "K1ABC", 6);
    memcpy(d.grid, "FN42", 5);
    d.mode = RADIO_USB;
    d.hz = 14250000;
    memcpy(d.rst_sent, "59", 3);
    memcpy(d.rst_rcvd, "57", 3);
    d.path = QSO_PATH_DIRECT;

    qso_draft_to_entry(&d, 20261102, 180522, 'G', "W1AW", &e);
    CHECK_STR(e.call, "K1ABC");
    CHECK_STR(e.grid, "FN42");
    CHECK_STR(e.mode, "SSB");
    CHECK_STR(e.submode, "USB");
    CHECK_STR(e.rst_sent, "59");
    CHECK_STR(e.rst_rcvd, "57");
    CHECK_STR(e.station_callsign, "W1AW");
    CHECK_EQ(e.date, 20261102);
    CHECK_EQ(e.time, 180522);
    CHECK_EQ(e.freq_hz, 14250000u);
    CHECK_EQ(e.tsrc, 'G');
    CHECK(e.prop_mode == 0);           /* Direct: no PROP_MODE */
    CHECK(e.sat_name == 0);
    CHECK(e.name == 0);                /* empty draft fields stay NULL */
    CHECK(e.comment == 0);

    /* a DV contact via the Internet (a reflector): submode the kind,
     * PROP_MODE INTERNET, no SAT_NAME */
    memset(&d, 0, sizeof d);
    memcpy(d.call, "W1AW", 5);
    d.mode = RADIO_DMR;
    d.path = QSO_PATH_INET;
    memcpy(d.sat_name, "AO-91", 6);    /* set but ignored off QSO_PATH_SAT */
    qso_draft_to_entry(&d, 20261102, 181000, 'N', 0, &e);
    CHECK_STR(e.mode, "DMR");
    CHECK_STR(e.submode, "DMR");
    CHECK_STR(e.prop_mode, "INTERNET");
    CHECK(e.sat_name == 0);
    CHECK(e.station_callsign == 0);
    CHECK_EQ(e.tsrc, 'N');

    /* a satellite contact: PROP_MODE SAT and the name kept */
    memset(&d, 0, sizeof d);
    memcpy(d.call, "K1ABC", 6);
    d.mode = RADIO_FM;
    d.path = QSO_PATH_SAT;
    memcpy(d.sat_name, "AO-91", 6);
    qso_draft_to_entry(&d, 20261102, 182000, 'H', 0, &e);
    CHECK_STR(e.prop_mode, "SAT");
    CHECK_STR(e.sat_name, "AO-91");
    CHECK_EQ(e.tsrc, 'H');
}

/* adif_mode: a data mode (FT8) the radio has no RADIO_* for overrides the
 * radio mode's ADIF mode on the card and in the record; empty falls back */
static void test_adif_mode(void)
{
    struct qso_draft d;
    struct sbx_logj_entry e;
    const char *m, *s;

    memset(&d, 0, sizeof d);
    d.mode = RADIO_USB;
    qso_draft_mode(&d, &m, &s);         /* empty: the radio mode */
    CHECK_STR(m, "SSB");
    CHECK_STR(s, "USB");

    memcpy(d.adif_mode, "FT8", 4);      /* set: used in place of the radio mode */
    qso_draft_mode(&d, &m, &s);
    CHECK_STR(m, "FT8");
    CHECK_STR(s, "");

    memcpy(d.call, "K1ABC", 6);
    memcpy(d.rst_sent, "-06", 4);
    memcpy(d.rst_rcvd, "+02", 4);
    memcpy(d.grid, "FN31", 5);
    qso_draft_to_entry(&d, 20261102, 182500, 'G', 0, &e);
    CHECK_STR(e.mode, "FT8");           /* not SSB/USB */
    CHECK(e.submode == 0);
    CHECK_STR(e.rst_sent, "-06");
    CHECK_STR(e.rst_rcvd, "+02");
    CHECK_STR(e.grid, "FN31");

    memcpy(d.adif_mode, "MFSK", 5);     /* a submode carried too */
    memcpy(d.adif_submode, "FT4", 4);
    qso_draft_mode(&d, &m, &s);
    CHECK_STR(m, "MFSK");
    CHECK_STR(s, "FT4");
}

static void test_path_from_flags(void)
{
    CHECK_EQ(qso_path_from_flags(0, 0, 0), QSO_PATH_DIRECT);
    CHECK_EQ(qso_path_from_flags(1, 0, 0), QSO_PATH_RPT);
    CHECK_EQ(qso_path_from_flags(0, 1, 0), QSO_PATH_INET);
    CHECK_EQ(qso_path_from_flags(0, 0, 1), QSO_PATH_SAT);
    /* priority: SAT over Internet over Repeater */
    CHECK_EQ(qso_path_from_flags(1, 1, 1), QSO_PATH_SAT);
    CHECK_EQ(qso_path_from_flags(1, 1, 0), QSO_PATH_INET);
}

static void test_band_class(void)
{
    /* a few band edges and a gap */
    CHECK(qso_band_id(14074000) == qso_band_id(14250000));   /* both 20 m */
    CHECK(qso_band_id(7100000) != qso_band_id(14074000));    /* 40 m vs 20 m */
    CHECK_EQ(qso_band_id(146520000) == qso_band_id(145000000), 1); /* 2 m */
    CHECK_EQ(qso_band_id(100000000), 255);                   /* a gap */
    CHECK_EQ(qso_band_id(5000000), 255);                     /* between 80 and 60 m */

    CHECK_EQ(qso_class_of("CW", 0), 0);
    CHECK_EQ(qso_class_of("SSB", "USB"), 1);
    CHECK_EQ(qso_class_of("FM", 0), 1);
    CHECK_EQ(qso_class_of("DMR", "DMR"), 1);
    CHECK_EQ(qso_class_of("DIGITALVOICE", "P25"), 1);
    CHECK_EQ(qso_class_of("SSTV", 0), 2);
    CHECK_EQ(qso_class_of("RTTY", 0), 3);
    CHECK_EQ(qso_class_of("FT8", 0), 3);
    CHECK_EQ(qso_class_of(0, 0), 3);
}

static void test_dupe(void)
{
    struct qso_recent_key rec[2];

    rec[0].call = "K1ABC"; rec[0].band = 3; rec[0].cls = 1; rec[0].day = 20261102;
    rec[1].call = "W1AW";  rec[1].band = 5; rec[1].cls = 0; rec[1].day = 20261102;

    /* exact match (letter case ignored) */
    CHECK_EQ(qso_is_dupe("k1abc", 3, 1, 20261102, rec, 2), 1);
    /* same call, other band: not a dupe */
    CHECK_EQ(qso_is_dupe("K1ABC", 5, 1, 20261102, rec, 2), 0);
    /* same call and band, other mode class: not a dupe */
    CHECK_EQ(qso_is_dupe("K1ABC", 3, 0, 20261102, rec, 2), 0);
    /* same call, band, class, other day: not a dupe */
    CHECK_EQ(qso_is_dupe("K1ABC", 3, 1, 20261103, rec, 2), 0);
    /* a call never worked */
    CHECK_EQ(qso_is_dupe("N0CALL", 3, 1, 20261102, rec, 2), 0);
    /* an empty call is never a dupe */
    CHECK_EQ(qso_is_dupe("", 3, 1, 20261102, rec, 2), 0);
}

int main(void)
{
    test_mode_map();
    test_path_prop();
    test_defaults();
    test_to_entry();
    test_adif_mode();
    test_path_from_flags();
    test_band_class();
    test_dupe();
    return check_done("test_qso_entry");
}
