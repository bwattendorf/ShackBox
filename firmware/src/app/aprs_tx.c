/* APRS beacon: see aprs_tx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "aprs_timer.h"
#include "aprs_tx.h"
#include "dig_cfg2.h"
#include "gen_tx.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_aprs.h"
#include "shackbox_smartbeacon.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "aprs"

#define NOTE_MS 15000                   /* a note shown this long */
#define NOTE_TEXT 0xFFFFu               /* b.note: the timer's words in b.text, not a screen word */

/* The beacon, kept by the gui task before the start and read by the voc
 * task once keyed (gen_tx_start publishes the mode after) */
static struct {
    uint8_t sending;                    /* started, until gen_tx has let go */
    const struct gen_tx_mode *mode;     /* which: the press's or the timer's */
    char call[APRS_TX_CALL];
    char path[16], table, code;         /* the station's beacon as "aprs set" left it (dig_cfg2.h) */
    char comment[DIG_CFG2_COMMENT_MAX + 1];
    int32_t lat_e6, lon_e6;
    uint16_t note;                      /* the last thing that happened: a screen word (ui/lang.h), 0 none */
    int8_t why;                         /* ... and the reason, for STR_APRS_TX_WHY */
    char text[56];                      /* ... or the timer's words (English), note NOTE_TEXT */
    TickType_t note_at;
} b;

_Static_assert(DIG_CFG2_APRS_SSID == APRS_TX_SSID, "dig_cfg2's SSID default is the beacon's");

int aprs_tx_call(const char *call, char *out)
{
    return aprs_tx_call_ssid(call, APRS_TX_SSID, out);
}

int aprs_tx_call_ssid(const char *call, int def_ssid, char *out)
{
    int n = 0, ssid = def_ssid >= 0 && def_ssid <= 15 ? def_ssid : APRS_TX_SSID, k;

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

/* the status line's next words: @id, with @why for STR_APRS_TX_WHY; the
   log has them in English */
static void note(unsigned id, int why)
{
    b.note = (uint16_t)id;
    b.why = (int8_t)why;
    b.note_at = xTaskGetTickCount();
    if (id == STR_APRS_TX_WHY)
        LOGI("APRS TX: %s", gen_tx_why_text(why));
    else
        LOGI("%s", lang_en(id));
}

/* the timed beacon's own words (English only, as tx-bbs made them; not
   yet in the screen words) */
static void note_text(const char *what)
{
    format(b.text, sizeof b.text, "APRS TX: %s", what);
    b.note = NOTE_TEXT;
    b.why = 0;
    b.note_at = xTaskGetTickCount();
    LOGI("%s", b.text);
}

/* a refusal's words: the beacon's own for the usual ones, else "APRS TX:"
   and the reason (tx_guard's, English) */
static void refused(int why)
{
    switch (why) {
    case TXG_TX_OFF: note(STR_APRS_TX_OFF, why); break;
    case TXG_LOCKED: note(STR_APRS_TX_LOCKED, why); break;
    case TXG_NO_MODE: note(STR_APRS_TX_FM_ONLY, why); break;
    case TXG_NO_OPERATOR: note(STR_APRS_TX_NO_OPERATOR, why); break;
    case GEN_TX_BUSY: note(STR_APRS_TX_BUSY, why); break;
    case GEN_TX_NOT_READY: note(STR_APRS_TX_NOT_READY, why); break;
    default: note(STR_APRS_TX_WHY, why); break;
    }
}

/* the call and what the beacon says, from @s (the FT8 call, "aprs set"'s
 * SSID, path, symbol and comment, dig_cfg2.h): 0, or -1 no call. Only
 * the frame's words: whether a beacon goes out is tx_guard's alone */
static int station_from(struct settings *s)
{
    struct dig_cfg2 c;
    const char *sym;

    s->ft8_call[sizeof s->ft8_call - 1] = 0;
    dig_cfg2_read(s, &c);
    if (aprs_tx_call_ssid(s->ft8_call, c.aprs.ssid, b.call))
        return -1;
    format(b.path, sizeof b.path, "%s", dig_cfg2_aprs_path(c.aprs.path_i));
    sym = dig_cfg2_aprs_symbol(c.aprs.sym_i);
    b.table = sym[0];
    b.code = sym[1];
    format(b.comment, sizeof b.comment, "%s", c.aprs.comment);
    return 0;
}

/* the voc task, once keyed: the station set and the frame queued (the
 * library's transmitter, empty unless it took the frame: an empty one
 * ends at once) */
static void start(void)
{
    if (sbx_aprs_set_call(b.call) || sbx_aprs_set_path(b.path))
        return;
    sbx_aprs_set_deviation(APRS_TX_DEV_HZ);
    sbx_aprs_set_txdelay(APRS_TX_DELAY_FLAGS);
    if (sbx_aprs_send_position(b.lat_e6, b.lon_e6, b.table, b.code, b.comment))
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

/* SmartBeaconing (#13): the same position frame and the same arming slot
 * as the timed beacon (GEN_TX_TBEACON: one automatic beacon at a time, the
 * same bench lock), but its own source TXG_SRC_BEACON (the beacon's limits:
 * a 60 s gap, 30 an hour) so it may beacon faster when moving fast. When
 * a beacon is due comes from the library's SmartBeaconing, fed the GPS
 * speed and heading. */
static const struct gen_tx_mode smart_mode = {
    .name    = "APRS smart",
    .kind    = GEN_TX_TBEACON,
    .src     = TXG_SRC_BEACON,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_FM,
    .ask_s   = APRS_TX_ASK_S,
    .start   = start,
    .stop    = sbx_aprs_tx_stop,
    .freq    = sbx_aprs_tx_sample,
};

static struct aprs_timer tm;            /* the gui task's */
static int tm_min = 10;
/* SmartBeaconing's library decision (f32) runs only in the aprs task (it
 * has the VFP), not the gui task: aprs_smart_vfp() reads the GPS and the
 * library (sbx_sb_*) and sets @smart_due, which the gui task's timer_poll
 * reads as a plain int. Three one-way flags between the two tasks. */
static volatile int smart_active;       /* gui: SmartBeaconing is running */
static volatile int smart_reset;        /* gui -> vfp: forget the last beacon (the next at once) */
static volatile int smart_due;          /* vfp -> gui: a beacon is due, until the gui sends it */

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
        refused(TXG_TX_OFF);
        return TXG_TX_OFF;              /* the master switch first */
    }
    aprs_tx_poll();                     /* the last one over (the page may have been closed) */
    if (b.sending || gen_tx_now() || radio_tx.on) {
        refused(GEN_TX_BUSY);           /* arming now would stop another mode's transmission */
        return GEN_TX_BUSY;
    }
    why = gen_tx_arm(GEN_TX_APRS);
    if (why != TXG_OK) {
        refused(why);
        return why;
    }
    settings_get(&s);
    if (station_from(&s)) {
        gen_tx_disarm(GEN_TX_APRS);
        note(STR_APRS_TX_NO_CALL, 0);
        return TXG_LOCKED;
    }
    if (where(&b.lat_e6, &b.lon_e6)) {
        gen_tx_disarm(GEN_TX_APRS);
        note(STR_APRS_TX_NO_GPS, 0);
        return TXG_LOCKED;
    }
    why = gen_tx_start(&aprs_mode, radio.hz, radio.mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_APRS);
        refused(why);
        return why;
    }
    b.sending = 1;
    b.mode = &aprs_mode;
    note(STR_APRS_TX_SENDING, 0);
    return TXG_OK;
}

/* the timer's (or smart's) stop seen: disarmed, said */
static void timer_stopped(void)
{
    char w[48];

    gen_tx_disarm(GEN_TX_TBEACON);      /* one arming slot for timed and smart */
    smart_active = 0;                   /* the aprs task's vfp decision stops too */
    smart_due = 0;
    format(w, sizeof w, "%s%s", tm.smart ? "smart: " : "", aprs_timer_why_text(tm.why));
    note_text(w);
    tm.state = APRS_TIMER_OFF;
}

/* a beacon the timer says is due: started (1), the radio busy (0), refused
 * (-1). In smart mode the frame and arming are the same, only the source
 * differs (smart_mode, TXG_SRC_BEACON). */
static int timer_send(void)
{
    const struct gen_tx_mode *m = tm.smart ? &smart_mode : &timer_mode;
    struct settings s;
    int why;

    /* listen before transmit (M1): a beacon (timed or SmartBeacon) does not
     * key over a busy channel. radio.squelch_open is the live FM channel-busy
     * reading; a busy channel is treated like the radio being busy (0 = keep
     * it), so the due beacon is deferred and goes out once the channel clears,
     * never dropped. The check is here in the app's request path, ahead of
     * gen_tx_start / tx_guard. */
    if (b.sending || gen_tx_now() || radio_tx.on || radio.squelch_open)
        return 0;
    settings_get(&s);
    if (station_from(&s) || where(&b.lat_e6, &b.lon_e6))
        return 0;                       /* no call or no fix just now: late, then stopped */
    why = gen_tx_start(m, radio.hz, radio.mode);
    if (why == TXG_LOCKED || why == GEN_TX_NOT_READY || why == GEN_TX_BUSY)
        return 0;                       /* the radio not ready or busy (gen_tx's own reasons since tx3b) */
    if (why != TXG_OK) {
        LOGI("%s: %s", m->name, gen_tx_why_text(why));
        return -1;
    }
    b.sending = 1;
    b.mode = m;
    note_text(tm.smart ? "smart: sending" : "timer: sending");
    return 1;
}

/* SmartBeaconing's library decision. ONLY the aprs task (which has the
 * VFP) calls this, through aprs_rx.c's aprs_task, because the library is
 * hard-float: it reads the GPS speed and heading, asks the library whether
 * a beacon is due (sbx_sb_update, f32), and sets @smart_due for the gui
 * task. @smart_reset forgets the last beacon so the next fix beacons at
 * once. At most once a second (the library counts in seconds). */
void aprs_smart_vfp(void)
{
    static uint32_t last_s;
    const volatile struct gps_state *p = &gps;
    int32_t la, lo;
    uint32_t speed, s = now_s();
    int course;

    if (!smart_active)
        return;
    if (smart_reset) {
        sbx_sb_reset();
        smart_reset = 0;
    }
    if (s == last_s)                    /* once a second is enough */
        return;
    last_s = s;
    if (!p->on || !p->fix)
        return;                         /* no fix: don't beacon; keep any pending */
    la = p->lat_e6;
    lo = p->lon_e6;
    speed = p->speed_cms;               /* a glitching fix only delays a beacon, never a bad one */
    course = p->course_cdeg;
    if ((la == 0 && lo == 0) || la < -90000000 || la > 90000000 || lo < -180000000 || lo > 180000000)
        return;
    /* cm/s -> tenths of km/h (x0.36); course 0.01 deg -> deg (0 when none) */
    if (sbx_sb_update(s, (int)((speed * 36u) / 100u), course >= 0 ? course / 100 : 0))
        smart_due = 1;
}

static void timer_poll(void)
{
    int st;

    if (tm.state == APRS_TIMER_OFF)
        return;
    if (tm.smart) {
        int sent;

        st = aprs_timer_poll_smart(&tm, now_s(), radio.hz, radio.mode, tx_guard_enabled(),
                                   gen_tx_armed(GEN_TX_TBEACON), smart_due);
        if (st == APRS_TIMER_SEND) {
            sent = timer_send();
            if (sent)                   /* 1 sent, -1 refused: the opportunity is used; 0 busy, keep it */
                smart_due = 0;
            aprs_timer_asked(&tm, now_s(), sent);
        }
    } else {
        st = aprs_timer_poll(&tm, now_s(), radio.hz, radio.mode, tx_guard_enabled(),
                             gen_tx_armed(GEN_TX_TBEACON));
        if (st == APRS_TIMER_SEND)
            aprs_timer_asked(&tm, now_s(), timer_send());
    }
    if (tm.state == APRS_TIMER_STOPPED)
        timer_stopped();
}

/* the common arm for the timed and the smart beacon: Transmit ON, free,
 * the one automatic-beacon slot armed (a touch), a call and FM. Any beacon
 * already running is stopped first (switching mode). TXG_OK armed, else
 * why not (nothing left armed). */
static int beacon_arm(void)
{
    struct settings s;
    int why;

    if (!tx_guard_enabled()) {
        refused(TXG_TX_OFF);
        return TXG_TX_OFF;              /* the master switch first */
    }
    if (aprs_timer_running(&tm)) {      /* switching timed <-> smart: stop the old one */
        aprs_timer_stop(&tm, APRS_STOP_OPERATOR);
        if (tm.state == APRS_TIMER_STOPPED)
            timer_stopped();
    }
    aprs_tx_poll();
    if (b.sending || gen_tx_now() || radio_tx.on) {
        refused(GEN_TX_BUSY);
        return TXG_LOCKED;
    }
    why = gen_tx_arm(GEN_TX_TBEACON);
    if (why != TXG_OK) {
        if (why == TXG_LOCKED)
            note_text("beacon locked (bench check first)");
        else
            refused(why);
        return why;
    }
    settings_get(&s);
    if (station_from(&s)) {
        gen_tx_disarm(GEN_TX_TBEACON);
        note(STR_APRS_TX_NO_CALL, 0);
        return TXG_LOCKED;
    }
    if (radio.mode != RADIO_FM) {
        gen_tx_disarm(GEN_TX_TBEACON);
        refused(TXG_NO_MODE);
        return TXG_NO_MODE;
    }
    return TXG_OK;
}

int aprs_tx_timer_start(int minutes)
{
    int why = beacon_arm();

    if (why != TXG_OK)
        return why;
    tm_min = aprs_timer_minutes(minutes);
    aprs_timer_start(&tm, now_s(), tm_min, radio.hz, radio.mode);
    LOGI("timer: every %d min", tm_min);
    timer_poll();                       /* the first at once */
    return TXG_OK;
}

int aprs_tx_smart_start(void)
{
    int why = beacon_arm();

    if (why != TXG_OK)
        return why;
    smart_due = 0;
    smart_reset = 1;                    /* the aprs task resets the library: the next fix beacons at once */
    smart_active = 1;
    aprs_timer_start_smart(&tm, now_s(), radio.hz, radio.mode);
    LOGI("smart: started");
    timer_poll();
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
    return aprs_timer_running(&tm) && !tm.smart;
}

int aprs_tx_smart_on(void)
{
    return aprs_timer_running(&tm) && tm.smart;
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
        case GEN_TX_DONE: note(STR_APRS_TX_SENT, 0); break;
        case GEN_TX_REFUSED: note(STR_APRS_TX_REFUSED, 0); break;
        case GEN_TX_CUT: note(STR_APRS_TX_CUT, 0); break;
        default: note(STR_APRS_TX_STOPPED, 0); break;
        }
        if (b.mode == &timer_mode || b.mode == &smart_mode)
            aprs_timer_done(&tm, now_s(), r == GEN_TX_DONE);    /* refused or cut: stopped */
        else
            gen_tx_disarm(GEN_TX_APRS); /* one press, one beacon */
    }
    timer_poll();
}

void aprs_tx_stop(void)
{
    if (b.sending)
        gen_tx_disarm(b.mode == &timer_mode || b.mode == &smart_mode ? GEN_TX_TBEACON : GEN_TX_APRS);
    aprs_tx_timer_stop();               /* the page closed: the timed beacon too (smart shares the slot) */
}

int aprs_tx_on_air(void)
{
    return b.sending;
}

int aprs_tx_status(char *out, int size)
{
    if (b.sending) {
        format(out, size, tr(STR_APRS_TX_SENDING_AS), b.call);
        return 1;
    }
    if (aprs_timer_running(&tm) && !(b.note && xTaskGetTickCount() - b.note_at < pdMS_TO_TICKS(3000))) {
        if (tm.smart) {
            format(out, size, "APRS smart beacon: on, %lu sent", (unsigned long)tm.sent);
        } else {
            int32_t left = (int32_t)(tm.next_s - now_s());

            if (left < 0)
                left = 0;
            format(out, size, "APRS timer: every %d min, next %ld:%02ld, %lu sent", tm.every_s / 60,
                   (long)(left / 60), (long)(left % 60), (unsigned long)tm.sent);
        }
        return 1;
    }
    if (b.note && xTaskGetTickCount() - b.note_at < pdMS_TO_TICKS(NOTE_MS)) {
        if (b.note == STR_APRS_TX_WHY)
            format(out, size, tr(STR_APRS_TX_WHY), gen_tx_why_tr(b.why));
        else if (b.note == NOTE_TEXT)
            format(out, size, "%s", b.text);
        else
            format(out, size, "%s", tr_id(b.note));
        return 1;
    }
    return 0;
}
