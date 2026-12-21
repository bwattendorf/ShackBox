/* Host test of the one-tap preset C interface. */
#include "shackbox_presets.h"
#include "shackbox_rptdir.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
static void *w;                         /* the list's memory, lent */
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int line(const char *s) { return sbx_preset_line_in(w, s, (int)strlen(s)); }
static void rline(const char *s) { sbx_rptdir_line(s, (int)strlen(s)); }

static const uint32_t US[][2] = {
    { 7000000, 7300000 }, { 14000000, 14350000 }, { 144000000, 148000000 }, { 420000000, 450000000 },
};

int main(void) {
    CHECK(sizeof(struct sbx_preset) == 108);
    CHECK(offsetof(struct sbx_preset, name) == 40);
    CHECK(offsetof(struct sbx_preset, aprs_path) == 65);

    /* the list's memory: lent, any alignment; too short or NULL refused */
    uint32_t need = sbx_preset_work_size();
    char *mem = calloc(1, need + 1);
    CHECK(need > 3000 && need < 4096 && mem);
    if (!mem)
        return 1;
    w = mem + 1;
    CHECK(sbx_preset_work_init(NULL, need) == -1);
    CHECK(sbx_preset_work_init(w, need - 1) == -2);
    CHECK(sbx_preset_count_in(w) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_work_init(w, need) == 0 && sbx_preset_count_in(w) == 0);

    /* shipped defaults */
    int n = sbx_preset_defaults_in(w);
    CHECK(n == 5 && sbx_preset_count_in(w) == 5);
    struct sbx_preset p;
    CHECK(sbx_preset_get_in(w, 3, &p) == 0);
    CHECK(!strcmp(p.name, "2m APRS") && p.freq_hz == 144390000 && p.mode == SBX_PRESET_MODE_FM);
    CHECK(p.page == SBX_PRESET_PAGE_APRS && !strcmp(p.aprs_path, "WIDE1-1,WIDE2-1") && p.cw_wpm == -1);
    for (int i = 0; i < n; i++) CHECK(sbx_preset_check_in(w, i, &US[0][0], 4) == 0);

    /* a file with good and bad lines */
    sbx_preset_clear_in(w);
    CHECK(line("# ShackBox presets v1") == 0);
    CHECK(line("Rpt;146.94;FM;1;MAIN;duplex=-600000;tone=100.0\r") == 1);
    CHECK(line("Hot;146520000;FM;1;MAIN;tx=on") == -SBX_PRESET_E_UNKNOWN_KEY);
    CHECK(line("Pwr;146520000;FM;1;MAIN;power=100") == -SBX_PRESET_E_UNKNOWN_KEY);
    CHECK(line("Odd;14074000;USB;7;FT8") == -SBX_PRESET_E_FILTER);
    CHECK(line("Off;14400000;USB;1;FT8") == 1);
    CHECK(sbx_preset_count_in(w) == 2);
    int lines = 0, errors = 0, ln = 0, code = 0;
    sbx_preset_stats_in(w, &lines, &errors);
    CHECK(lines == 6 && errors == 3);
    CHECK(sbx_preset_report_in(w, 0, &ln, &code) == 0 && ln == 3 && code == SBX_PRESET_E_UNKNOWN_KEY);
    CHECK(sbx_preset_report_in(w, 2, &ln, &code) == 0 && ln == 5 && code == SBX_PRESET_E_FILTER);
    CHECK(sbx_preset_report_in(w, 3, &ln, &code) == -1);

    /* band limits: refused, never clamped */
    CHECK(sbx_preset_check_in(w, 0, &US[0][0], 4) == 0);
    CHECK(sbx_preset_check_in(w, 1, &US[0][0], 4) == -SBX_PRESET_R_OUT_OF_BAND);
    CHECK(sbx_preset_check_in(w, 0, NULL, 0) == -SBX_PRESET_R_NO_LIMITS);
    CHECK(sbx_preset_check_in(w, 9, &US[0][0], 4) == SBX_PRESET_BAD_ARG);
    static const uint32_t edge[][2] = { { 146500000, 146940000 } };
    CHECK(sbx_preset_check_in(w, 0, &edge[0][0], 1) == -SBX_PRESET_R_INPUT_OUT);

    /* write it back */
    char buf[256];
    CHECK(sbx_preset_write_in(w, 0, buf, sizeof buf) > 0);
    CHECK(!strcmp(buf, "Rpt;146940000;FM;1;MAIN;duplex=-600000;tone=100.0"));
    CHECK(sbx_preset_write_in(w, 0, buf, 10) == -1);
    CHECK(sbx_preset_header(buf, sizeof buf) > 0 && buf[0] == '#');

    /* the editor */
    CHECK(sbx_preset_get_in(w, 0, &p) == 0);
    p.cw_wpm = 25;
    strcpy(p.name, "Rpt edited");
    CHECK(sbx_preset_set_in(w, 0, &p) == 0);
    p.cw_wpm = 99;
    CHECK(sbx_preset_set_in(w, 0, &p) == -SBX_PRESET_E_VALUE);
    p.cw_wpm = -1;
    strcpy(p.name, "Off");
    CHECK(sbx_preset_set_in(w, 0, &p) == -SBX_PRESET_E_DUPLICATE);
    strcpy(p.name, "New one");
    CHECK(sbx_preset_set_in(w, 2, &p) == 0 && sbx_preset_count_in(w) == 3);
    strcpy(p.name, "Other");
    CHECK(sbx_preset_set_in(w, 9, &p) == -SBX_PRESET_E_FIELDS);
    CHECK(sbx_preset_get_in(w, 0, &p) == 0 && p.cw_wpm == 25 && !strcmp(p.name, "Rpt edited"));
    CHECK(sbx_preset_remove_in(w, 1) == 0 && sbx_preset_count_in(w) == 2);
    CHECK(sbx_preset_remove_in(w, 5) == -1);

    /* nearest repeaters (made-up) */
    sbx_preset_clear_in(w);
    CHECK(sbx_rptdir_begin(420000000, -710000000, 0, 0, 0, -1, 0) == 0);
    rline("Frequency,Offset,Tone,Mode,Call,Name,Lat,Lon");
    rline("147.000,+0.600,,FM,N0CALL,Far,42.50,-71.00");
    rline("146.940,-0.600,100.0,FM,N0CALL,Near,42.01,-71.00");
    CHECK(sbx_preset_add_nearest_in(w, 5) == 2);
    CHECK(sbx_preset_get_in(w, 0, &p) == 0 && !strcmp(p.name, "N0CALL 146.940") && p.duplex_hz == -600000 && p.tone_dhz == 1000);
    CHECK(sbx_preset_add_nearest_in(w, 5) == 0);

    /* done: every call refused, nothing touched */
    sbx_preset_work_done(w);
    sbx_preset_clear_in(w);
    CHECK(sbx_preset_defaults_in(w) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_line_in(w, "Off;14400000;USB;1;FT8", 22) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_count_in(w) == SBX_PRESET_BAD_WORK);
    lines = errors = 7;
    sbx_preset_stats_in(w, &lines, &errors);
    CHECK(lines == 0 && errors == 0);
    CHECK(sbx_preset_report_in(w, 0, &ln, &code) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_get_in(w, 0, &p) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_set_in(w, 0, &p) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_remove_in(w, 0) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_write_in(w, 0, buf, sizeof buf) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_check_in(w, 0, &US[0][0], 4) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_add_nearest_in(w, 5) == SBX_PRESET_BAD_WORK);
    CHECK(sbx_preset_count_in(NULL) == SBX_PRESET_BAD_WORK);
    sbx_preset_work_done(w);            /* twice: harmless */
    /* made again: empty */
    CHECK(sbx_preset_work_init(w, need) == 0 && sbx_preset_count_in(w) == 0);
    sbx_preset_work_done(w);
    free(mem);

    if (fails) { printf("test_presets: %d failed\n", fails); return 1; }
    printf("test_presets: ok (work %u bytes)\n", (unsigned)need);
    return 0;
}
