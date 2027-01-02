/* "scan": how fast the scans are, and what their times may be set to
 * (scan_look.h's constants), measured on the radio. Receive only, and it
 * changes no setting: the squelch as it is ("fm sql N" sets it).
 *
 *   scan                    what the scans did since the start
 *   scan rate [S]           a scan running: channels a second over S seconds (10)
 *   scan time BUSY EMPTY [N]
 *                           from a channel with a signal to one without and
 *                           back, N times (20), in the mode the radio is in
 *                           (FM, AM): when the readings say what each is
 *
 * docs/SCANNER.md, "How fast it scans", says which constant each sets. */
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "band_cmd.h"
#include "gen_tx.h"
#include "lib.h"
#include "memory.h"
#include "radio.h"
#include "remote.h"
#include "scan_cmd.h"
#include "scan_look.h"
#include "scan_time.h"
#include "scan_ui.h"
#include "scope_rx.h"
#include "watchdog.h"

#define LOOK_MS 400                     /* each tune looked at so long */
#define SHOWN 12                        /* the last tune's first readings, shown */

static struct radio_look shown[2][SHOWN];
static uint8_t shown_open[2][SHOWN];

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static int transmitting(void)
{
    return radio_tx.on || gen_tx_now() != 0;
}

static int no_key(const char *name)
{
    (void)name;
    return -1;
}

/* a tune to @hz, its readings into @t; -1 if it transmits */
static int one(struct scan_time *t, uint32_t hz, int mode, int busy)
{
    uint32_t from = now_ms(), seen = 0;
    int there = 0;
    struct radio_look r;
    struct scan_sql q;

    if (radio_look_get(&r))
        seen = r.n;
    memset(shown[busy], 0, sizeof shown[busy]);
    scan_time_tune(t);
    radio_request(hz, mode);
    while (now_ms() - from < LOOK_MS) {
        vTaskDelay(1);
        watchdog_feed();
        if (transmitting())
            return -1;
        if (!there && radio.hz == hz) {
            there = 1;
            scan_time_hz(t, (int)(now_ms() - from));
        }
        if (!radio_look_get(&r) || r.n == seen)
            continue;
        seen = r.n;
        if (r.hz != hz || r.mode != mode)
            continue;
        if (r.there_ms >= 0 && t->n < SHOWN) {
            shown[busy][t->n] = r;
            shown_open[busy][t->n] = radio.squelch_open != 0;
        }
        scan_ui_sql(&q, &r);
        scan_time_read(t, (int)(now_ms() - from), &r,
                       busy ? scan_look_says(&r, &q) != SCAN_LOOK_EMPTY : scan_look_says(&r, &q) == SCAN_LOOK_EMPTY,
                       radio.squelch_open != 0);
    }
    scan_time_end(t);
    return 0;
}

static void say_time(const struct scan_time *t, uint32_t hz, int busy)
{
    say("%s %lu Hz: %d tunes, %d taken, %d without two readings, %d readings with the LO not locked\n",
        busy ? "BUSY" : "EMPTY", (unsigned long)hz, t->tunes, t->taken, t->lost, t->unlocked);
    say("  most, ms from the tune asked: radio.hz %d, frequency with the sub-CPU %d, reading 1 %d, reading 2 %d\n",
        t->hz_ms, t->sent_ms, t->first_ms, t->second_ms);
    if (busy)
        say("  the squelch open for it at reading %d at the latest\n", t->open_n);
    if (t->wrong_ms < 0)
        say("  every reading right from the first on\n");
    else
        say("  the last reading that did not say %s: %d ms after the frequency went\n", busy ? "a signal" : "empty",
            t->wrong_ms);
    say("  the last tune's readings (ms there: noise, S field, squelch):");
    for (int i = 0; i < SHOWN && shown[busy][i].n; i++)
        say(" %d:%d,%03x,%s", shown[busy][i].there_ms, shown[busy][i].quiet, (unsigned)shown[busy][i].smeter & 0x3FFu,
            shown_open[busy][i] ? "open" : "shut");
    say("\n");
}

static int scan_time(int argc, char **argv)
{
    struct band_cmd_radio r = { no_key, radio_can_tune, transmitting() };
    struct scan_time t[2];
    uint32_t hz[2], was_hz = radio.hz;
    int ok = 1, n = argc == 3 ? (int)parse_number(argv[2], 10, &ok) : 20, mode = radio.mode, stopped = 0, a, b;

    if (argc < 2 || argc > 3 || !ok || n < 1 || n > 100)
        return CMD_USAGE;
    for (int i = 0; i < 2; i++) {
        int res = band_cmd(argv[i], &r, &hz[1 - i]);    /* [1] busy, [0] empty */

        if (res != BANDC_HZ) {
            say("%s: %s\n", argv[i], band_cmd_text(res));
            return CMD_OK;
        }
    }
    if (!radio.rx || (mode != RADIO_FM && mode != RADIO_AM) || hz[0] == hz[1]) {
        say("scan time: two different frequencies, in FM or AM\n");
        return CMD_OK;
    }
    if (scan_look_sql_open(mode, radio.sql, radio_sql_reading(mode))) {
        say("the squelch is open whatever comes in: \"fm sql 64\" first%s\n",
            mode == RADIO_AM && radio.carrier < 0 ? " (this DSP program, in AM: \"fm sql 150\")" : "");
        return CMD_OK;
    }
    if (scan_ui_running()) {
        say("a scan is running: stop it first\n");
        return CMD_OK;
    }
    memset(t, 0, sizeof t);
    scan_ui_eager = 1;
    for (int i = 0; i < 2 * n && !stopped; i++)
        stopped = one(&t[~i & 1], hz[~i & 1], mode, ~i & 1) < 0;
    scan_ui_eager = 0;
    if (stopped) {
        say("stopped: transmitting\n");
        return CMD_OK;
    }
    radio_request(was_hz, mode);
    say_time(&t[1], hz[1], 1);
    say_time(&t[0], hz[0], 0);
    a = scan_time_set(&t[1]);
    b = scan_time_set(&t[0]);
    if (t[1].jump || t[0].jump)
        say("another band: SCAN_JUMP_MS = %d less %s (now %d)\n", a > b ? a : b,
            mode == RADIO_FM ? "SCAN_FM_MS" : "SCAN_AM_MS", SCAN_JUMP_MS);
    else
        say("%s may be %d for the signal, %d for the empty one: take the larger (now %d)\n",
            mode == RADIO_FM ? "SCAN_FM_MS" : "SCAN_AM_MS", a, b, mode == RADIO_FM ? SCAN_FM_MS : SCAN_AM_MS);
    return CMD_OK;
}

static int scan_rate(int argc, char **argv)
{
    int ok = 1, s = argc ? (int)parse_number(argv[0], 10, &ok) : 10;
    struct scan_look_count a = scan_look_count, b;
    struct radio_look l = { 0 };
    uint32_t from = now_ms(), n, late, rate10;

    if (argc > 1 || !ok || s < 1 || s > 60)
        return CMD_USAGE;
    if (!scan_ui_running()) {
        say("no scan is running\n");
        return CMD_OK;
    }
    radio_look_get(&l);
    n = l.n;
    late = scope_stats.late;
    scan_look_count.gui_most = 0;
    while (now_ms() - from < (uint32_t)s * 1000u) {
        watchdog_feed();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    b = scan_look_count;
    radio_look_get(&l);
    rate10 = (b.tuned - a.tuned) * 10u / (uint32_t)s;
    say("%d s: %lu channels, %lu.%lu a second; %lu left early, %lu at the full time, %lu with a signal\n", s,
        (unsigned long)(b.tuned - a.tuned), (unsigned long)(rate10 / 10), (unsigned long)(rate10 % 10),
        (unsigned long)(b.early - a.early), (unsigned long)(b.full - a.full), (unsigned long)(b.heard - a.heard));
    say("a second: %lu readings, %lu looks at them\n", (unsigned long)((l.n - n) / (uint32_t)s),
        (unsigned long)((b.polls - a.polls) / (uint32_t)s));
    say("the screen: %lu %% of the time, %lu ms at a time at most; the DSP's stream read over 85 ms late %lu times\n",
        (unsigned long)((b.gui_ms - a.gui_ms) / (10u * (uint32_t)s)), (unsigned long)b.gui_most,
        (unsigned long)(scope_stats.late - late));
    return CMD_OK;
}

int cmd_scan(int argc, char **argv)
{
    if (argc && same_text(argv[0], "time"))
        return scan_time(argc - 1, argv + 1);
    if (argc && same_text(argv[0], "rate"))
        return scan_rate(argc - 1, argv + 1);
    if (argc)
        return CMD_USAGE;
    say("channels tuned %lu: %lu left early, %lu at the full time, %lu with a signal; a scan is %s\n",
        (unsigned long)scan_look_count.tuned, (unsigned long)scan_look_count.early,
        (unsigned long)scan_look_count.full, (unsigned long)scan_look_count.heard,
        scan_ui_running() ? "running" : "not running");
    say("SCAN_FM_MS %d, SCAN_AM_MS %d, SCAN_JUMP_MS %d, SCAN_EMPTY_N %d\n", SCAN_FM_MS, SCAN_AM_MS, SCAN_JUMP_MS,
        SCAN_EMPTY_N);
    return CMD_OK;
}
