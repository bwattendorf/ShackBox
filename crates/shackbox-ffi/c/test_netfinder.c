/* Host check of the net finder C interface the way the ShackBox firmware
 * would call it: lend the memory, import a made-up "published Google
 * Sheet" CSV in small pieces, read the skipped rows, ask what is on and
 * next, poll the reminder events, edit, export and import the export
 * again. Every net here is made up.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_netfinder.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL netfinder line %d: %s\n", __LINE__, #c); return 1; } } while (0)

/* 2026-12-21 (a Monday) 00:00 UTC */
#define MON_2026_12_21 1797811200LL
#define H 3600LL

static const char sheet[] =
    "Name,Frequency,Mode,Offset,Tone,Days,Time,Duration,TimeZone,NetControl,Notes,Follow,Remind\r\n"
    "Example RV Travelers Net,14.2665,SSB,,,Daily,18:00,60,UTC,N0CALL,Made-up,Y,10\r\n"
    "\"Sample County ARES, Weekly\",146.94,FM,-0.6,100.0,Mon,20:00,45,America/New_York,,\"say \"\"hi\"\"\",N,\r\n"
    "Broken Row,abc,FM,,,Mon,20:00,,,,,,\r\n"
    "Pretend DMR Net,446.075,DMR,,,2nd & 4th Tue,8:00 PM,60,LOCAL,,,Y,15\r\n"
    ",,,,,,,,,,,,\r\n";

static int same(const struct sbx_net *a, const struct sbx_net *b)
{
    return a->freq_hz == b->freq_hz && a->mode == b->mode && a->offset_hz == b->offset_hz
        && a->tone_dhz == b->tone_dhz && a->repeat == b->repeat && a->days == b->days
        && a->weekday == b->weekday && a->start_min == b->start_min && a->dur_min == b->dur_min
        && a->tz_kind == b->tz_kind && a->tz_value == b->tz_value && a->follow == b->follow
        && a->remind_min == b->remind_min && strcmp(a->name, b->name) == 0
        && strcmp(a->net_control, b->net_control) == 0 && strcmp(a->notes, b->notes) == 0;
}

int main(void)
{
    uint32_t need = sbx_net_work_size();
    CHECK(need > 1000 && need < 20000);
    uint8_t *mem = malloc(need + 3);
    void *w = mem + 3; /* any alignment */
    CHECK(sbx_net_work_init(NULL, need) == -1);
    CHECK(sbx_net_work_init(w, need - 1) == -2);
    CHECK(sbx_net_count(w) == -1); /* never made */
    CHECK(sbx_net_work_init(w, need) == 0);
    CHECK(sbx_net_count(w) == 0);
    /* The radio is in New York's zone (US rule). */
    CHECK(sbx_net_set_radio_zone(w, -300, 1) == 0);
    CHECK(sbx_net_set_radio_zone(w, -300, 9) == -1);

    sbx_net_import_begin(w);
    size_t len = strlen(sheet);
    for (size_t at = 0; at < len; at += 7) {
        uint32_t n = (uint32_t)(len - at < 7 ? len - at : 7);
        CHECK(sbx_net_import_feed(w, (const uint8_t *)sheet + at, n) == 0);
    }
    CHECK(sbx_net_import_end(w) == 3);
    uint32_t added, folded, errors, line;
    int32_t why;
    sbx_net_import_stats(w, &added, &folded, &errors);
    CHECK(added == 3 && folded == 0 && errors == 1);
    CHECK(sbx_net_import_error(w, 0, &line, &why) == 0);
    CHECK(line == 4 && why == SBX_NET_E_FREQUENCY);
    CHECK(sbx_net_import_error(w, 1, &line, &why) == -1);
    CHECK(sbx_net_count(w) == 3);

    struct sbx_net n;
    CHECK(sbx_net_get(w, 1, &n) == 0);
    CHECK(strcmp(n.name, "Sample County ARES, Weekly") == 0);
    CHECK(strcmp(n.notes, "say \"hi\"") == 0);
    CHECK(n.freq_hz == 146940000u && n.offset_hz == -600000 && n.tone_dhz == 1000);
    CHECK(n.repeat == SBX_NET_REPEAT_WEEKLY && n.days == 2 && n.start_min == 1200 && n.dur_min == 45);
    CHECK(n.tz_kind == SBX_NET_TZ_NAMED && n.tz_value == sbx_net_zone_find("ET"));
    CHECK(sbx_net_get(w, 2, &n) == 0);
    CHECK(n.mode == SBX_NET_MODE_DMR && n.repeat == SBX_NET_REPEAT_MONTHLY && n.days == 0xA && n.weekday == 2);
    CHECK(n.tz_kind == SBX_NET_TZ_RADIO);
    CHECK(sbx_net_get(w, 3, &n) == -1);

    /* The Monday 20:00 New York net is Tuesday 01:00 UTC in December. */
    int64_t s;
    CHECK(sbx_net_next_start(w, 1, MON_2026_12_21, &s) == 0);
    CHECK(s == MON_2026_12_21 + 25 * H);
    int32_t idx[8];
    int64_t st[8];
    CHECK(sbx_net_on_now(w, MON_2026_12_21 + 25 * H + 1800, idx, st, 8) == 1);
    CHECK(idx[0] == 1 && st[0] == MON_2026_12_21 + 25 * H);
    /* Next three meetings from Monday 00:00: RV 18:00, ARES Tue 01:00,
     * RV Tue 18:00. */
    CHECK(sbx_net_upcoming(w, MON_2026_12_21, 0, idx, st, 3) == 3);
    CHECK(idx[0] == 0 && st[0] == MON_2026_12_21 + 18 * H);
    CHECK(idx[1] == 1 && st[1] == MON_2026_12_21 + 25 * H);
    CHECK(idx[2] == 0 && st[2] == MON_2026_12_21 + 42 * H);
    /* Followed only: the RV net and the DMR net (4th Tue = 22 Dec 20:00
     * New York = 23 Dec 01:00 UTC). */
    CHECK(sbx_net_upcoming(w, MON_2026_12_21 + 19 * H, 1, idx, st, 2) == 2);
    CHECK(idx[0] == 0 && st[0] == MON_2026_12_21 + 42 * H);
    CHECK(idx[1] == 2 && st[1] == MON_2026_12_21 + 49 * H);

    /* Poll once a minute from 17:40 to 18:05: reminder at 17:50, start at
     * 18:00, nothing else. */
    struct sbx_net_event ev[4];
    int reminders = 0, starts = 0;
    int64_t prev = MON_2026_12_21 + 17 * H + 40 * 60;
    for (int m = 41; m <= 65; m++) {
        int64_t now = MON_2026_12_21 + 17 * H + m * 60;
        int k = sbx_net_events(w, prev, now, ev, 4);
        for (int i = 0; i < k; i++) {
            CHECK(ev[i].net == 0);
            if (ev[i].kind == SBX_NET_EVENT_REMIND) {
                CHECK(ev[i].at == MON_2026_12_21 + 17 * H + 50 * 60 && now == ev[i].at);
                reminders++;
            } else {
                CHECK(ev[i].at == MON_2026_12_21 + 18 * H && now == ev[i].at);
                starts++;
            }
        }
        prev = now;
    }
    CHECK(reminders == 1 && starts == 1);
    int64_t at;
    CHECK(sbx_net_next_event(w, MON_2026_12_21, &at) == 0 && at == MON_2026_12_21 + 17 * H + 50 * 60);

    /* Edit: a new net typed on the radio; a bad one refused. */
    struct sbx_net add;
    memset(&add, 0, sizeof add);
    strcpy(add.name, "Imaginary Simplex Net");
    add.freq_hz = 146520000u;
    add.mode = SBX_NET_MODE_FM;
    add.repeat = SBX_NET_REPEAT_WEEKLY;
    add.days = 1 << 3; /* Wednesday */
    add.start_min = 19 * 60 + 30;
    add.dur_min = 30;
    add.tz_kind = SBX_NET_TZ_FIXED;
    add.tz_value = -420;
    CHECK(sbx_net_put(w, 3, &add) == 3);
    add.dur_min = 0;
    CHECK(sbx_net_put(w, 4, &add) == -1);
    add.dur_min = 30;
    CHECK(sbx_net_put(w, 9, &add) == -3);
    CHECK(sbx_net_count(w) == 4);

    /* Export everything, import it into a second list, compare. */
    static char csv[4 * SBX_NET_ROW_MAX + 200];
    int pos = sbx_net_export_header(csv, sizeof csv);
    CHECK(pos > 0);
    char small[10];
    CHECK(sbx_net_export_header(small, sizeof small) == -1 && small[0] == 0);
    for (int i = 0; i < 4; i++) {
        int r = sbx_net_export_row(w, (uint32_t)i, csv + pos, (uint32_t)(sizeof csv - (size_t)pos));
        CHECK(r > 0 && r < SBX_NET_ROW_MAX);
        pos += r;
    }
    CHECK(strstr(csv, "Imaginary Simplex Net,146.520,FM,,,Wed,19:30,30,UTC-07:00,,,N,0\r\n") != NULL);
    uint8_t *mem2 = malloc(need);
    CHECK(sbx_net_work_init(mem2, need) == 0);
    sbx_net_import_begin(mem2);
    CHECK(sbx_net_import_feed(mem2, (const uint8_t *)csv, (uint32_t)pos) == 0);
    CHECK(sbx_net_import_end(mem2) == 4);
    for (uint32_t i = 0; i < 4; i++) {
        struct sbx_net a, b;
        CHECK(sbx_net_get(w, i, &a) == 0 && sbx_net_get(mem2, i, &b) == 0);
        CHECK(same(&a, &b));
    }

    /* Importing the same file again folds every row. */
    sbx_net_import_begin(mem2);
    CHECK(sbx_net_import_feed(mem2, (const uint8_t *)csv, (uint32_t)pos) == 0);
    CHECK(sbx_net_import_end(mem2) == 4);
    sbx_net_import_stats(mem2, &added, &folded, &errors);
    CHECK(added == 0 && folded == 4 && errors == 0 && sbx_net_count(mem2) == 4);

    /* Zones. */
    char zn[32];
    int id = sbx_net_zone_find("pt");
    CHECK(id > 0 && id <= sbx_net_zone_count());
    CHECK(sbx_net_zone_name(id, zn, sizeof zn) > 0 && strcmp(zn, "America/Los_Angeles") == 0);
    CHECK(sbx_net_zone_find("Mars/Base") == 0 && sbx_net_zone_name(0, zn, sizeof zn) == -1);

    CHECK(sbx_net_remove(w, 0) == 0 && sbx_net_count(w) == 3);
    sbx_net_clear(w);
    CHECK(sbx_net_count(w) == 0);
    sbx_net_work_done(w);
    sbx_net_work_done(mem2);
    CHECK(sbx_net_count(w) == -1 && sbx_net_get(w, 0, &n) == -1);
    free(mem);
    free(mem2);
    printf("netfinder: ok\n");
    return 0;
}
