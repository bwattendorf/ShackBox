/* MENU > DIGITAL > PRESETS' decisions (preset.c) on shackbox-modes' list,
 * its PC build when there is one (else the simulator's stand-in,
 * sim/fake_presets.c, and the checks only the library can pass are left
 * out): PRESETS.TXT cut into lines and numbered; each preset tuned on a
 * stand-in radio that also holds the transmit switch, the power cap, the
 * PTT and RF POWER, which no preset ever changes; a preset outside the
 * receiver or refused by the radio tunes nothing; the filter only if the
 * mode has it; the page each opens; the row and what is shown, not set. */
#include "host.h"
#include "../app/menu_nav.c"
#include "../app/preset.c"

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

static int load(const char *text)
{
    static char buf[4096];
    int n = format(buf, sizeof buf, "%s", text);

    preset_load(buf, n);
    return sbx_preset_count();
}

/* the shipped list: each tuned to what it says, its filter, nothing else */
static void test_defaults(void)
{
    struct sbx_preset p;
    int n = sbx_preset_defaults();

    CHECK(n >= 5);
    for (int i = 0; i < n; i++) {
        fresh();
        CHECK_EQ(sbx_preset_get(i, &p), 0);
        CHECK_EQ(preset_tune(i, &radio), PRESET_TUNED);
        CHECK_EQ(r.requests, 1);
        CHECK_EQ(r.hz, p.freq_hz);
        CHECK_EQ(r.mode, p.mode);
        CHECK_EQ(r.filters, p.filter - 1 < filter_count(p.mode));
        if (r.filters)
            CHECK_EQ(r.filter, p.filter - 1);
        transmit_untouched();
    }
    CHECK_EQ(preset_tune(n, &radio), PRESET_NO_SUCH);
    CHECK_EQ(preset_tune(-1, &radio), PRESET_NO_SUCH);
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
    CHECK_EQ(sbx_preset_get(0, &p), 0);
    CHECK_STR(p.name, "40m CW");
    CHECK_EQ(p.cw_wpm, 18);
    CHECK_EQ(sbx_preset_get(1, &p), 0);
    CHECK_STR(p.name, "Local");
    CHECK_EQ(p.freq_hz, 146940000);
    sbx_preset_stats(&lines, &errors);
    CHECK_EQ(errors, 2);
    CHECK_EQ(sbx_preset_report(0, &line, &code), 0);
    CHECK_EQ(line, 4);
    CHECK_EQ(code, SBX_PRESET_E_MODE);
    CHECK_EQ(sbx_preset_report(1, &line, &code), 0);
    CHECK_EQ(line, 5);
    CHECK_EQ(code, SBX_PRESET_E_UNKNOWN_KEY);
    CHECK_STR(preset_error_text(SBX_PRESET_E_UNKNOWN_KEY), "unknown setting (never tx, power or ptt)");
    /* a newline at the very end is not a line more */
    CHECK_EQ(load("A;7030000;CW;1;MAIN\n"), 1);
    sbx_preset_stats(&lines, &errors);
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
        sbx_preset_stats(&lines, &errors);
        CHECK_EQ(errors, 1);
    }
}

/* refused: outside the receiver (200 .. 400 MHz, over 470 MHz), or by the
 * radio's own rule; nothing is asked of the radio */
static void test_refused(void)
{
    CHECK_EQ(load("Gap;300000000;FM;1;MAIN\nHigh;902000000;FM;1;MAIN\nOK;145500000;FM;3;MAIN"), 3);
    fresh();
    CHECK_EQ(preset_tune(0, &radio), PRESET_OUT_OF_RANGE);
    CHECK_EQ(preset_tune(1, &radio), PRESET_OUT_OF_RANGE);
    CHECK_EQ(r.requests + r.filters, 0);
    r.refuse = 1;
    CHECK_EQ(preset_tune(2, &radio), PRESET_CANNOT_TUNE);
    CHECK_EQ(r.requests + r.filters, 0);
    r.refuse = 0;
    /* FM has two filters: FIL3 tunes, the filter left as it is */
    CHECK_EQ(preset_tune(2, &radio), PRESET_TUNED);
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
    CHECK_EQ(sbx_preset_get(0, &p), 0);
    preset_row(&p, t, sizeof t);
    CHECK_STR(t, "14.062.00  CW  FIL2  > POTA");
    preset_extras(&p, t, sizeof t);
    CHECK_STR(t, "20 WPM, pitch 600 Hz");
#ifndef PRESET_FAKE_LIB
    CHECK_EQ(load("Club;146.94;FM;1;MAIN;duplex=-600000;tone=100.0\n"), 1);
    CHECK_EQ(sbx_preset_get(0, &p), 0);
    preset_extras(&p, t, sizeof t);
    CHECK_STR(t, "shift -600 kHz, tone 100.0 Hz");
#endif
    CHECK_STR(preset_mode_name(SBX_PRESET_MODE_CWR), "CW-R");
    CHECK_STR(preset_mode_name(99), "?");
}

int main(void)
{
    test_defaults();
    test_file();
    test_no_transmit_keys();
    test_refused();
    test_pages();
    test_texts();
    return check_done("preset");
}
