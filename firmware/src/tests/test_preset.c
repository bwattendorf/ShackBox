/* MENU > DIGITAL > PRESETS' decisions (preset.c) on shackbox-modes' list,
 * its PC build when there is one (else the simulator's stand-in,
 * sim/fake_presets.c, and the checks only the library can pass are left
 * out): PRESETS.TXT cut into lines and numbered; each preset tuned on a
 * stand-in radio that also holds the transmit switch, the power cap, the
 * PTT and RF POWER, which no preset ever changes; a preset outside the
 * receiver or refused by the radio tunes nothing; the filter only if the
 * mode has it; the page each opens; the row and what is shown, not set;
 * the list's memory lent from the heap while the page is open (none
 * without the room, every call then refused), given back whole. */
#include <stdarg.h>
#include "rtos.h"                       /* first: the counted heap the list is lent from */
#include "host.h"
#include "log.h"
#include "shackbox_rptdir.h"
#include "../app/menu_nav.c"
#include "../app/page_mem.c"
#include "../app/preset.c"

static void *w;                         /* the list's memory, lent (preset_open) */
static int log_errors;                  /* LOGE lines (page_mem: no room) */

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    (void)tag, (void)fmt;
    log_errors += level == LOG_ERROR;
}

/* ---- the radio, a stand-in: tuning, and the transmit state no preset may touch */
static struct {
    uint32_t hz;
    int mode, filter, requests, filters;
    int transmit, max_power, ptt, rf_power;     /* never written below */
    int refuse;                                 /* mode_ok says no */
} r;

static int can_tune(uint32_t hz)
{
    return hz >= 30000 && hz < 200000000u ? 1 : hz >= 400000000u && hz <= 470000000u;
}

static int mode_ok(int mode, uint32_t hz)
{
    (void)hz;
    return !r.refuse && mode >= 0 && mode <= SBX_PRESET_MODE_NXDN96;
}

static void request(uint32_t hz, int mode)
{
    r.hz = hz;
    r.mode = mode;
    r.requests++;
}

static int filter_count(int mode)
{
    return mode == SBX_PRESET_MODE_WFM ? 0 : mode == SBX_PRESET_MODE_FM || mode == SBX_PRESET_MODE_AM ? 2 : 3;
}

static void filter(int f)
{
    r.filter = f;
    r.filters++;
}

static const struct preset_radio radio = { can_tune, mode_ok, request, filter_count, filter };

static void fresh(void)
{
    r.hz = 0, r.mode = -1, r.filter = -1, r.requests = r.filters = 0, r.refuse = 0;
    r.transmit = 0, r.max_power = 1, r.ptt = 0, r.rf_power = 5;
}

static void transmit_untouched(void)
{
    CHECK_EQ(r.transmit, 0);
    CHECK_EQ(r.max_power, 1);
    CHECK_EQ(r.ptt, 0);
    CHECK_EQ(r.rf_power, 5);
}

static int load_into(void *work, const char *text)
{
    static char buf[4096];
    int n = format(buf, sizeof buf, "%s", text);

    preset_load(work, buf, n);
    return sbx_preset_count_in(work);
}

static int load(const char *text)
{
    return load_into(w, text);
}

/* the shipped list: each tuned to what it says, its filter, nothing else */
static void test_defaults(void)
{
    struct sbx_preset p;
    int n = sbx_preset_defaults_in(w);

    CHECK(n >= 5);
    for (int i = 0; i < n; i++) {
        fresh();
        CHECK_EQ(sbx_preset_get_in(w, i, &p), 0);
        CHECK_EQ(preset_tune(w, i, &radio), PRESET_TUNED);
        CHECK_EQ(r.requests, 1);
        CHECK_EQ(r.hz, p.freq_hz);
        CHECK_EQ(r.mode, p.mode);
        CHECK_EQ(r.filters, p.filter - 1 < filter_count(p.mode));
        if (r.filters)
            CHECK_EQ(r.filter, p.filter - 1);
        transmit_untouched();
    }
    CHECK_EQ(preset_tune(w, n, &radio), PRESET_NO_SUCH);
    CHECK_EQ(preset_tune(w, -1, &radio), PRESET_NO_SUCH);
}

/* the file a line at a time: comments, blank lines, CR LF, no newline at
 * the end; refused lines numbered as the file counts them */
static void test_file(void)
{
    struct sbx_preset p;
    int lines, errors, line, code;

    CHECK_EQ(load("# my presets\r\n"
                  "40m CW;7030000;CW;2;KEYER;wpm=18\r\n"
                  "\r\n"
                  "Bad mode;7030000;CQ;1;MAIN\r\n"
                  "Keys up;14074000;USB;1;FT8;tx=1\r\n"
                  "Local;146.94;FM;1;MAIN"), 2);
    CHECK_EQ(sbx_preset_get_in(w, 0, &p), 0);
    CHECK_STR(p.name, "40m CW");
    CHECK_EQ(p.cw_wpm, 18);
    CHECK_EQ(sbx_preset_get_in(w, 1, &p), 0);
    CHECK_STR(p.name, "Local");
    CHECK_EQ(p.freq_hz, 146940000);
    sbx_preset_stats_in(w, &lines, &errors);
    CHECK_EQ(errors, 2);
    CHECK_EQ(sbx_preset_report_in(w, 0, &line, &code), 0);
    CHECK_EQ(line, 4);
    CHECK_EQ(code, SBX_PRESET_E_MODE);
    CHECK_EQ(sbx_preset_report_in(w, 1, &line, &code), 0);
    CHECK_EQ(line, 5);
    CHECK_EQ(code, SBX_PRESET_E_UNKNOWN_KEY);
    CHECK_STR(preset_error_text(SBX_PRESET_E_UNKNOWN_KEY), "unknown setting (never tx, power or ptt)");
    /* a newline at the very end is not a line more */
    CHECK_EQ(load("A;7030000;CW;1;MAIN\n"), 1);
    sbx_preset_stats_in(w, &lines, &errors);
    CHECK_EQ(errors, 0);
    /* an empty file: no presets */
    CHECK_EQ(load(""), 0);
}

/* no key in the file reaches transmit: each is refused, the line with it */
static void test_no_transmit_keys(void)
{
    static const char *const keys[] = { "tx=1", "ptt=1", "power=100", "maxpower=100", "txenable=1" };
    int lines, errors;

    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        char line[80];

        format(line, sizeof line, "Keyed;14074000;USB;1;FT8;%s", keys[i]);
        CHECK_EQ(load(line), 0);
        sbx_preset_stats_in(w, &lines, &errors);
        CHECK_EQ(errors, 1);
    }
}

/* refused: outside the receiver (200 .. 400 MHz, over 470 MHz), or by the
 * radio's own rule; nothing is asked of the radio */
static void test_refused(void)
{
    CHECK_EQ(load("Gap;300000000;FM;1;MAIN\nHigh;902000000;FM;1;MAIN\nOK;145500000;FM;3;MAIN"), 3);
    fresh();
    CHECK_EQ(preset_tune(w, 0, &radio), PRESET_OUT_OF_RANGE);
    CHECK_EQ(preset_tune(w, 1, &radio), PRESET_OUT_OF_RANGE);
    CHECK_EQ(r.requests + r.filters, 0);
    r.refuse = 1;
    CHECK_EQ(preset_tune(w, 2, &radio), PRESET_CANNOT_TUNE);
    CHECK_EQ(r.requests + r.filters, 0);
    r.refuse = 0;
    /* FM has two filters: FIL3 tunes, the filter left as it is */
    CHECK_EQ(preset_tune(w, 2, &radio), PRESET_TUNED);
    CHECK_EQ(r.requests, 1);
    CHECK_EQ(r.filters, 0);
    transmit_untouched();
}

/* the page each opens: the mode's own page, DIGITAL's tile page with it;
 * MAIN and DV the radio's screen */
static void test_pages(void)
{
    struct sbx_preset p = { 0 };
    int digi;

    p.page = SBX_PRESET_PAGE_POTA;
    CHECK_EQ(preset_page(&p, &digi), P_POTA);
    CHECK_EQ(digi, menu_nav_digi_page(P_POTA));
    p.page = SBX_PRESET_PAGE_FT4;
    CHECK_EQ(preset_page(&p, &digi), P_FT8);
    CHECK_EQ(digi, 0);
    p.page = SBX_PRESET_PAGE_MAIN;
    CHECK_EQ(preset_page(&p, &digi), P_NONE);
    p.page = SBX_PRESET_PAGE_DV;
    CHECK_EQ(preset_page(&p, &digi), P_NONE);
    p.page = 99;
    CHECK_EQ(preset_page(&p, &digi), P_NONE);
    /* every page code names a page the menu has */
    for (int i = SBX_PRESET_PAGE_FT8; i <= SBX_PRESET_PAGE_CLOCK; i++) {
        enum page to;

        p.page = i;
        to = preset_page(&p, &digi);
        CHECK(to > P_NONE && to < P_N);
        CHECK(menu_nav_name(to)[0] != '?');
    }
}

static void test_texts(void)
{
    struct sbx_preset p;
    char t[120];

    CHECK_EQ(load("POTA 20m CW;14062000;CW;2;POTA;wpm=20;pitch=600\n"), 1);
    CHECK_EQ(sbx_preset_get_in(w, 0, &p), 0);
    preset_row(&p, t, sizeof t);
    CHECK_STR(t, "14.062.00  CW  FIL2  > POTA");
    preset_extras(&p, t, sizeof t);
    CHECK_STR(t, "20 WPM, pitch 600 Hz");
#ifndef PRESET_FAKE_LIB
    CHECK_EQ(load("Club;146.94;FM;1;MAIN;duplex=-600000;tone=100.0\n"), 1);
    CHECK_EQ(sbx_preset_get_in(w, 0, &p), 0);
    preset_extras(&p, t, sizeof t);
    CHECK_STR(t, "shift -600 kHz, tone 100.0 Hz");
#endif
    CHECK_STR(preset_mode_name(SBX_PRESET_MODE_CWR), "CW-R");
    CHECK_STR(preset_mode_name(99), "?");
}

/* the list's memory: taken from the heap when the page opens (empty), the
 * heap without the room gives none and every call is refused (nothing
 * tuned), given back whole when it closes; open and close many times
 * keep nothing */
static void test_lend(void)
{
    size_t before = xPortGetFreeHeapSize();
    uint32_t need = sbx_preset_work_size();
    struct sbx_preset p;
    void *a, *fill;
    int lines = 7, errors = 7;

    a = preset_open();
    CHECK(a != 0);
    CHECK_EQ(xPortGetFreeHeapSize(), before - need);
    CHECK_EQ(sbx_preset_count_in(a), 0);
    CHECK(sbx_preset_defaults_in(a) >= 5);
    fresh();
    CHECK_EQ(preset_tune(a, 0, &radio), PRESET_TUNED);
    preset_close(a);
    CHECK_EQ(xPortGetFreeHeapSize(), before);
    /* given back: refused, nothing asked of the radio */
    fresh();
    CHECK_EQ(sbx_preset_count_in(a), SBX_PRESET_BAD_WORK);
    CHECK_EQ(preset_tune(0, 0, &radio), PRESET_NO_SUCH);
    CHECK_EQ(r.requests + r.filters, 0);
    preset_load(0, "A;7030000;CW;1;MAIN", 19);     /* nothing to load into: nothing done */
    CHECK_EQ(sbx_preset_get_in(0, 0, &p), SBX_PRESET_BAD_WORK);
    sbx_preset_stats_in(0, &lines, &errors);
    CHECK_EQ(lines, 0);
    CHECK_EQ(errors, 0);
    preset_close(0);
    /* the heap without the room: none, said in the log, the heap as it was */
    fill = pvPortMalloc(xPortGetFreeHeapSize() - HEAP_MARGIN - need / 2);
    CHECK(fill != 0);
    log_errors = 0;
    CHECK(preset_open() == 0);
    CHECK_EQ(log_errors, 1);
    CHECK_EQ(host_heap_full, 0);
    vPortFree(fill);
    CHECK_EQ(xPortGetFreeHeapSize(), before);
    /* many rounds: nothing kept */
    for (int i = 0; i < 50; i++) {
        a = preset_open();
        CHECK(a != 0);
        CHECK_EQ(load_into(a, "A;7030000;CW;1;MAIN\n"), 1);
        preset_close(a);
    }
    CHECK_EQ(xPortGetFreeHeapSize(), before);
}

/* the editor's file text: the header, then one line a preset, read back
 * to the same list (the mode settings a preset carries round-trip too) */
static void test_file_text(void)
{
    static char buf[8 * 1024];
    struct sbx_preset a, b;
    void *w2;
    int n, len;

    CHECK(sbx_preset_defaults_in(w) >= 5);
    /* one with every setting a preset may carry */
    CHECK_EQ(sbx_preset_get_in(w, 0, &a), 0);
    a.ft8_offset_hz = 1200, a.cw_wpm = 22, a.cw_pitch_hz = 700;
    strcpy(a.aprs_path, "WIDE1-1,WIDE2-1");
    a.duplex_hz = -600000, a.tone_dhz = 1000, a.dcs = 23;
    CHECK_EQ(sbx_preset_set_in(w, 0, &a), 0);
    n = sbx_preset_count_in(w);
    len = preset_file_text(w, buf, sizeof buf);
    CHECK(len > 0);
    CHECK_EQ(buf[0], '#');               /* the header first */
    CHECK_EQ(buf[len - 1], '\n');
    CHECK_EQ(buf[len], 0);
    w2 = preset_open();
    CHECK(w2 != 0);
    preset_load(w2, buf, len);
    CHECK_EQ(sbx_preset_count_in(w2), n);
    for (int i = 0; i < n; i++) {
        CHECK_EQ(sbx_preset_get_in(w, i, &a), 0);
        CHECK_EQ(sbx_preset_get_in(w2, i, &b), 0);
        CHECK_STR(b.name, a.name);
        CHECK_EQ(b.freq_hz, a.freq_hz);
        CHECK_EQ(b.mode, a.mode);
        CHECK_EQ(b.filter, a.filter);
        CHECK_EQ(b.page, a.page);
        CHECK_EQ(b.ft8_offset_hz, a.ft8_offset_hz);
        CHECK_EQ(b.cw_wpm, a.cw_wpm);
        CHECK_EQ(b.cw_pitch_hz, a.cw_pitch_hz);
        CHECK_STR(b.aprs_path, a.aprs_path);
        CHECK_EQ(b.duplex_hz, a.duplex_hz);
        CHECK_EQ(b.tone_dhz, a.tone_dhz);
        CHECK_EQ(b.dcs, a.dcs);
    }
    preset_close(w2);
    /* too small a buffer: refused, not a half file */
    CHECK_EQ(preset_file_text(w, buf, 10), -1);
}

/* stepping the enumerated fields wraps and clamps */
static void test_steps(void)
{
    CHECK_EQ(preset_mode_step(SBX_PRESET_MODE_LSB, 1), SBX_PRESET_MODE_USB);
    CHECK_EQ(preset_mode_step(SBX_PRESET_MODE_LSB, -1), SBX_PRESET_MODE_NXDN96);
    CHECK_EQ(preset_mode_step(SBX_PRESET_MODE_NXDN96, 1), SBX_PRESET_MODE_LSB);
    CHECK_EQ(preset_mode_step(99, 1), SBX_PRESET_MODE_LSB);
    CHECK_EQ(preset_page_step(SBX_PRESET_PAGE_MAIN, -1), SBX_PRESET_PAGE_DV);
    CHECK_EQ(preset_page_step(SBX_PRESET_PAGE_DV, 1), SBX_PRESET_PAGE_MAIN);
    CHECK_EQ(preset_filter_step(1, -1), 3);
    CHECK_EQ(preset_filter_step(3, 1), 1);
    CHECK_EQ(preset_filter_step(2, 1), 3);
    CHECK_EQ(preset_filter_step(9, 1), 1);
}

/* the shift, tone and path tables the editor steps through */
static void test_tables(void)
{
    char t[32];

    CHECK(preset_shift_count() >= 3);
    CHECK_EQ(preset_shift_hz(0), 0);
    preset_shift_text(0, t, sizeof t);
    CHECK_STR(t, "none");
    preset_shift_text(-600000, t, sizeof t);
    CHECK_STR(t, "-600 kHz");
    preset_shift_text(5000000, t, sizeof t);
    CHECK_STR(t, "+5.000 MHz");
    CHECK_EQ(preset_shift_hz(preset_shift_index(-600000)), -600000);
    CHECK_EQ(preset_shift_index(12345), 0);

    CHECK(preset_tone_count() >= 50);
    CHECK_EQ(preset_tone_dhz(0), 0);
    preset_tone_text(0, t, sizeof t);
    CHECK_STR(t, "none");
    preset_tone_text(1000, t, sizeof t);
    CHECK_STR(t, "100.0 Hz");
    CHECK_EQ(preset_tone_dhz(preset_tone_index(1000)), 1000);
    CHECK_EQ(preset_tone_index(3), 0);   /* not a standard tone */

    CHECK(preset_path_count() >= 2);
    CHECK_STR(preset_path_at(0), "");
    CHECK_EQ(preset_path_index("WIDE1-1,WIDE2-1"), 2);
    CHECK_STR(preset_path_at(2), "WIDE1-1,WIDE2-1");
    CHECK_EQ(preset_path_index("ZZZ"), 0);
}

/* the editor: set appends and replaces, bad values and a used name are
 * refused, remove keeps the order, 32 is the most */
static void test_set_remove(void)
{
    struct sbx_preset p = { 0 }, q;

    sbx_preset_clear_in(w);
    p.freq_hz = 14074000, p.mode = SBX_PRESET_MODE_USB, p.filter = 1, p.page = SBX_PRESET_PAGE_FT8;
    p.ft8_offset_hz = p.cw_wpm = p.cw_pitch_hz = -1;
    strcpy(p.name, "A");
    CHECK_EQ(sbx_preset_set_in(w, 0, &p), 0);          /* append */
    CHECK_EQ(sbx_preset_count_in(w), 1);
    strcpy(p.name, "B");
    CHECK_EQ(sbx_preset_set_in(w, 1, &p), 0);
    CHECK_EQ(sbx_preset_count_in(w), 2);
    /* a used name (another slot) is refused */
    strcpy(p.name, "A");
    CHECK_EQ(sbx_preset_set_in(w, 1, &p), -SBX_PRESET_E_DUPLICATE);
    /* replacing a slot with its own name is fine */
    CHECK_EQ(sbx_preset_get_in(w, 0, &q), 0);
    q.filter = 2;
    CHECK_EQ(sbx_preset_set_in(w, 0, &q), 0);
    CHECK_EQ(sbx_preset_get_in(w, 0, &q), 0);
    CHECK_EQ(q.filter, 2);
    /* bad values */
    strcpy(p.name, "");
    CHECK_EQ(sbx_preset_set_in(w, 0, &p), -SBX_PRESET_E_NAME);
    strcpy(p.name, "Z");
    p.freq_hz = 0;
    CHECK_EQ(sbx_preset_set_in(w, 2, &p), -SBX_PRESET_E_FREQ);
    p.freq_hz = 14074000, p.filter = 4;
    CHECK_EQ(sbx_preset_set_in(w, 2, &p), -SBX_PRESET_E_FILTER);
    /* a mode or page the line format cannot name reads back as a bad value */
    p.filter = 1, p.mode = 99;
    CHECK_EQ(sbx_preset_set_in(w, 2, &p), -SBX_PRESET_E_VALUE);
    p.mode = SBX_PRESET_MODE_USB, p.page = 99;
    CHECK_EQ(sbx_preset_set_in(w, 2, &p), -SBX_PRESET_E_VALUE);
    CHECK_EQ(sbx_preset_count_in(w), 2);               /* nothing added */
    /* remove the middle, order kept */
    strcpy(p.name, "C"), p.page = SBX_PRESET_PAGE_MAIN;
    CHECK_EQ(sbx_preset_set_in(w, 2, &p), 0);
    CHECK_EQ(sbx_preset_remove_in(w, 1), 0);           /* drop B */
    CHECK_EQ(sbx_preset_count_in(w), 2);
    CHECK_EQ(sbx_preset_get_in(w, 0, &q), 0);
    CHECK_STR(q.name, "A");
    CHECK_EQ(sbx_preset_get_in(w, 1, &q), 0);
    CHECK_STR(q.name, "C");
    CHECK_EQ(sbx_preset_remove_in(w, 9), -1);
    /* fill to 32, one more is refused */
    sbx_preset_clear_in(w);
    for (int i = 0; i < SBX_PRESET_MAX; i++) {
        char nm[8];

        format(nm, sizeof nm, "P%d", i);
        strcpy(p.name, nm);
        CHECK_EQ(sbx_preset_set_in(w, i, &p), 0);
    }
    strcpy(p.name, "over");
    CHECK_EQ(sbx_preset_set_in(w, SBX_PRESET_MAX, &p), -SBX_PRESET_E_FULL);
}

/* "nearest repeaters" as presets, from the last repeater-directory search */
static void test_nearest(void)
{
    struct sbx_preset p;
    int found_fm = 0, found_dmr = 0;

    static const char *const csv[] = {
        "Frequency,Offset,Tone,Mode,Call,Name,Lat,Lon",
        "146.940,-0.600,100.0,FM,Q1ABC,Hill,41.0,-71.0",
        "445.000,+5.000,,DMR,Q2DEF,Tower,41.001,-71.0",
    };

    CHECK_EQ(sbx_rptdir_begin(410000000, -710000000, 0, 0, 0, -1, 0), 0);
    for (unsigned i = 0; i < sizeof csv / sizeof csv[0]; i++)
        sbx_rptdir_line(csv[i], (int)strlen(csv[i]));
    CHECK_EQ(sbx_rptdir_count(), 2);
    sbx_preset_clear_in(w);
    CHECK_EQ(sbx_preset_add_nearest_in(w, 5), 2);
    for (int i = 0; i < sbx_preset_count_in(w); i++) {
        CHECK_EQ(sbx_preset_get_in(w, i, &p), 0);
        if (p.mode == SBX_PRESET_MODE_FM && p.freq_hz == 146940000) {
            found_fm = 1;
            CHECK_EQ(p.page, SBX_PRESET_PAGE_MAIN);
            CHECK_EQ(p.duplex_hz, -600000);
            CHECK_EQ(p.tone_dhz, 1000);
            CHECK(p.name[0] == 'Q');
        }
        if (p.mode == SBX_PRESET_MODE_DMR && p.freq_hz == 445000000) {
            found_dmr = 1;
            CHECK_EQ(p.page, SBX_PRESET_PAGE_DV);
            CHECK_EQ(p.duplex_hz, 5000000);
        }
    }
    CHECK(found_fm);
    CHECK(found_dmr);
    /* adding again adds nothing: the names are already in the list */
    CHECK_EQ(sbx_preset_add_nearest_in(w, 5), 0);
    CHECK_EQ(sbx_preset_count_in(w), 2);
}

int main(void)
{
    w = preset_open();
    CHECK(w != 0);
    test_defaults();
    test_file();
    test_no_transmit_keys();
    test_refused();
    test_pages();
    test_texts();
    test_file_text();
    test_steps();
    test_tables();
    test_set_remove();
    test_nearest();
    preset_close(w);
    w = 0;
    test_lend();
    return check_done("preset");
}
