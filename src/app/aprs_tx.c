/* APRS beacon: see aprs_tx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "aprs_timer.h"
#include "aprs_tx.h"
#include "gen_tx.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_aprs.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "aprs"

#define NOTE_MS 15000                   /* a note shown this long */

/* The beacon, kept by the gui task before the start and read by the voc
 * task once keyed (gen_tx_start publishes the mode after) */
static struct {
    uint8_t sending;                    /* started, until gen_tx has let go */
    const struct gen_tx_mode *mode;     /* which: the press's or the timer's */
    char call[APRS_TX_CALL];
    int32_t lat_e6, lon_e6;
    char note[56];
    TickType_t note_at;
} b;

int aprs_tx_call(const char *call, char *out)
{
    int n = 0, ssid = APRS_TX_SSID, k;

    if (!call)
        return -1;
    for (; call[n] && call[n] != '-'; n++) {
        char c = call[n];

        if (n >= 6 || !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
            return -1;
        out[n] = c >= 'a' ? (char)(c - 32) : c;
    }
    if (n == 0)
        return -1;
    if (call[n] == '-') {               /* its own SSID: 0..15 */
        const char *s = call + n + 1;

        if (!s[0] || (s[1] && s[2]))
            return -1;
        ssid = 0;
        for (k = 0; s[k]; k++) {
            if (s[k] < '0' || s[k] > '9')
                return -1;
            ssid = ssid * 10 + (s[k] - '0');
        }
        if (ssid > 15 || (k == 2 && s[0] == '0'))
            return -1;
    }
    if (ssid == 0) {
        out[n] = 0;
        return 0;
    }
    out[n++] = '-';
    if (ssid >= 10)
        out[n++] = '1';
    out[n++] = (char)('0' + ssid % 10);
    out[n] = 0;
    return 0;
}

static void note(const char *what)
{
    format(b.note, sizeof b.note, "APRS TX: %s", what);
    b.note_at = xTaskGetTickCount();
    LOGI("%s", b.note);
}

/* the voc task, once keyed: the station set and the frame queued (the
 * library's transmitter, empty unless it took the frame: an empty one
 * ends at once) */
static void start(void)
{
    if (sbx_aprs_set_call(b.call) || sbx_aprs_set_path(APRS_TX_PATH))
        return;
    sbx_aprs_set_deviation(APRS_TX_DEV_HZ);
    sbx_aprs_set_txdelay(APRS_TX_DELAY_FLAGS);
    if (sbx_aprs_send_position(b.lat_e6, b.lon_e6, APRS_TX_TABLE, APRS_TX_CODE, APRS_TX_COMMENT))
        return;
    sbx_aprs_tx_start();
}

static const struct gen_tx_mode aprs_mode = {
    .name    = "APRS",
    .kind    = GEN_TX_APRS,
    .src     = TXG_SRC_BEACON,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_FM,
    .ask_s   = APRS_TX_ASK_S,
    .start   = start,
    .stop    = sbx_aprs_tx_stop,
    .freq    = sbx_aprs_tx_sample,
};

/* the timed beacon: the same frame, its own lock and limits */
static const struct gen_tx_mode timer_mode = {
    .name    = "APRS timer",
    .kind    = GEN_TX_TBEACON,
    .src     = TXG_SRC_TBEACON,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_FM,
    .ask_s   = APRS_TX_ASK_S,
    .start   = start,
    .stop    = sbx_aprs_tx_stop,
    .freq    = sbx_aprs_tx_sample,
};

static struct aprs_timer tm;            /* the gui task's */
static int tm_min = 10;

static uint32_t now_s(void)
{
    return (uint32_t)(xTaskGetTickCount() / pdMS_TO_TICKS(1000));
}

/* the GPS's position, both words from one fix: 0, or -1 none */
static int where(int32_t *lat, int32_t *lon)
{
    const volatile struct gps_state *p = &gps;     /* the GPS task writes it */

    for (int k = 0; k < 3; k++) {
        int32_t la = p->lat_e6, lo = p->lon_e6;

        if (!p->on || !p->fix)
            return -1;
        if (la == p->lat_e6 && lo == p->lon_e6) {
            if ((la == 0 && lo == 0) || la < -90000000 || la > 90000000 || lo < -180000000 || lo > 180000000)
                return -1;
            *lat = la;
            *lon = lo;
            return 0;
        }
    }
    return -1;                          /* moving under us: the next press */
}

int aprs_tx_beacon(void)
{
    struct settings s;
    int why;

    if (!tx_guard_enabled()) {
        note(tx_guard_why_text(TXG_TX_OFF));
        return TXG_TX_OFF;              /* the master switch first */
    }
    aprs_tx_poll();                     /* the last one over (the page may have been closed) */
    if (b.sending || gen_tx_now() || radio_tx.on) {
        note("not now (sending)");      /* arming now would stop another mode's transmission */
        return TXG_LOCKED;
    }
    why = gen_tx_arm(GEN_TX_APRS);
    if (why != TXG_OK) {
        note(why == TXG_LOCKED ? "locked (bench check first)" : tx_guard_why_text(why));
        return why;
    }
    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    if (aprs_tx_call(s.ft8_call, b.call)) {
        gen_tx_disarm(GEN_TX_APRS);
        note("no call (console: ft8 call)");
        return TXG_LOCKED;
    }
    if (where(&b.lat_e6, &b.lon_e6)) {
        gen_tx_disarm(GEN_TX_APRS);
        note("no GPS position");
        return TXG_LOCKED;
    }
    why = gen_tx_start(&aprs_mode, radio.hz, radio.mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_APRS);
        note(why == TXG_NO_MODE ? "FM only" : why == TXG_LOCKED ? "not now (the radio busy)" : tx_guard_why_text(why));
        return why;
    }
    b.sending = 1;
    b.mode = &aprs_mode;
    note("sending");
    return TXG_OK;
}

/* the timer's stop seen: disarmed, said */
static void timer_stopped(void)
{
    gen_tx_disarm(GEN_TX_TBEACON);
    note(aprs_timer_why_text(tm.why));
    tm.state = APRS_TIMER_OFF;
}

/* a beacon the timer says is due: started (1), the radio busy (0), refused (-1) */
static int timer_send(void)
{
    struct settings s;
    int why;

    if (b.sending || gen_tx_now() || radio_tx.on)
        return 0;
    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    if (aprs_tx_call(s.ft8_call, b.call) || where(&b.lat_e6, &b.lon_e6))
        return 0;                       /* no call or no fix just now: late, then stopped */
    why = gen_tx_start(&timer_mode, radio.hz, radio.mode);
    if (why == TXG_LOCKED)
        return 0;                       /* the radio not ready */
    if (why != TXG_OK) {
        LOGI("timer: %s", tx_guard_why_text(why));
        return -1;
    }
    b.sending = 1;
    b.mode = &timer_mode;
    note("timer: sending");
    return 1;
}

static void timer_poll(void)
{
    int st;

    if (tm.state == APRS_TIMER_OFF)
        return;
    st = aprs_timer_poll(&tm, now_s(), radio.hz, radio.mode, tx_guard_enabled(), gen_tx_armed(GEN_TX_TBEACON));
    if (st == APRS_TIMER_SEND)
        aprs_timer_asked(&tm, now_s(), timer_send());
    if (tm.state == APRS_TIMER_STOPPED)
        timer_stopped();
}

int aprs_tx_timer_start(int minutes)
{
    struct settings s;
    int why;

    if (!tx_guard_enabled()) {
        note(tx_guard_why_text(TXG_TX_OFF));
        return TXG_TX_OFF;              /* the master switch first */
    }
    aprs_tx_poll();
    if (b.sending || gen_tx_now() || radio_tx.on) {
        note("not now (sending)");
        return TXG_LOCKED;
    }
    why = gen_tx_arm(GEN_TX_TBEACON);
    if (why != TXG_OK) {
        note(why == TXG_LOCKED ? "timer locked (bench check first)" : tx_guard_why_text(why));
        return why;
    }
    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    if (aprs_tx_call(s.ft8_call, b.call)) {
        gen_tx_disarm(GEN_TX_TBEACON);
        note("no call (console: ft8 call)");
        return TXG_LOCKED;
    }
    if (radio.mode != RADIO_FM) {
        gen_tx_disarm(GEN_TX_TBEACON);
        note("FM only");
        return TXG_NO_MODE;
    }
    tm_min = aprs_timer_minutes(minutes);
    aprs_timer_start(&tm, now_s(), tm_min, radio.hz, radio.mode);
    LOGI("timer: every %d min", tm_min);
    timer_poll();                       /* the first at once */
    return TXG_OK;
}

void aprs_tx_timer_stop(void)
{
    aprs_timer_stop(&tm, APRS_STOP_OPERATOR);
    if (tm.state == APRS_TIMER_STOPPED)
        timer_stopped();
}

int aprs_tx_timer_on(void)
{
    return aprs_timer_running(&tm);
}

int aprs_tx_timer_minutes(void)
{
    return tm_min;
}

void aprs_tx_poll(void)
{
    if (b.sending && gen_tx_now() != b.mode) {
        int r = gen_tx_result();

        b.sending = 0;
        switch (r) {
        case GEN_TX_DONE: note("sent"); break;
        case GEN_TX_REFUSED: note("refused (the log says why)"); break;
        case GEN_TX_CUT: note("cut (SWR, TOT or its time)"); break;
        default: note("stopped"); break;
        }
        if (b.mode == &timer_mode)
            aprs_timer_done(&tm, now_s(), r == GEN_TX_DONE);    /* refused or cut: stopped */
        else
            gen_tx_disarm(GEN_TX_APRS); /* one press, one beacon */
    }
    timer_poll();
}

void aprs_tx_stop(void)
{
    if (b.sending)
        gen_tx_disarm(b.mode == &timer_mode ? GEN_TX_TBEACON : GEN_TX_APRS);    /* gen_tx ends it */
    aprs_tx_timer_stop();               /* the page closed: the timer too */
}

int aprs_tx_on_air(void)
{
    return b.sending;
}

int aprs_tx_status(char *out, int size)
{
    if (b.sending) {
        format(out, size, "APRS TX: %s, sending", b.call);
        return 1;
    }
    if (aprs_timer_running(&tm) && !(b.note[0] && xTaskGetTickCount() - b.note_at < pdMS_TO_TICKS(3000))) {
        int32_t left = (int32_t)(tm.next_s - now_s());

        if (left < 0)
            left = 0;
        format(out, size, "APRS timer: every %d min, next %ld:%02ld, %lu sent", tm.every_s / 60,
               (long)(left / 60), (long)(left % 60), (unsigned long)tm.sent);
        return 1;
    }
    if (b.note[0] && xTaskGetTickCount() - b.note_at < pdMS_TO_TICKS(NOTE_MS)) {
        format(out, size, "%s", b.note);
        return 1;
    }
    return 0;
}
