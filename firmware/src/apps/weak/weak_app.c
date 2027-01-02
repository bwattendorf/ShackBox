/* JT9.BIN: the app (apps/kit/app_kit.h) around the slotted weak-signal
 * receiver (weak_run.h): JT9. MSK144 and FST4W (ShackBox's own codes,
 * which decode no real on-air signal) are compiled out unless
 * WEAK_OWN_CODES is 1; then the MODE key steps through them as FT8's page
 * chooses its mode.
 *
 * The receive audio is the kit's feed (rx_feed.h); the slots are cut by
 * UTC (rx_clock.h: the app's own GPS, else the network's or the PC's, else
 * ShackBox's at the start), decoded near each slot's end on the app's own
 * task. BAND goes to the usual JT9 dials (jt9_msg.h), 630 m's first; else
 * the dial is the operator's. Started from MENU > DIGITAL > JT9 or APPS;
 * EXIT comes back.
 *
 * Transmit (jt9_tx.h) is LOCKED by GEN_TX_BENCH_JT9 0 until its bench
 * check, and the page says so. One message a press of TX: the one the TX
 * line shows, made by jt9_msg.c from the station tapped and what it sent
 * last, or the operator's own text. Nothing is sent by itself. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "dials.h"
#include "gen_tx.h"
#include "gps.h"
#include "handover.h"
#include "jt9_msg.h"
#include "jt9_tx.h"
#include "keys.h"
#include "kit_qso.h"
#include "kit_radio.h"
#include "kit_station.h"
#include "kit_tx.h"
#include "lib.h"
#include "log.h"
#include "ontime.h"
#include "remote.h"
#include "rx_clock.h"
#include "rx_feed.h"
#include "rx_ui.h"
#include "settings.h"
#include "theme.h"
#include "timeset.h"
#include "weak_run.h"

#undef LOG_TAG
#define LOG_TAG "jt9app"

#define POLL_MS    50
#define WEAK_STACK 40960                /* words: 160 KB (the decoders' working arrays; "weak" says what was never used) */
#define SHOWN      8                    /* decodes on the screen */

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* ------------------------------------------------------------ shared */

static struct rx_clock clk;             /* the task's */
static struct {
    struct weak_status st;
    struct weak_line line[SHOWN];
    int n_lines;
    uint64_t utc_ms;
    int clock_src;
    unsigned pc_min;                    /* RX_T_PC: how old the PC's time is, or the network's (@by_net) */
    int by_net;
    uint32_t lost;
    uint32_t seq;                       /* slots decoded: new lines when it moves */
} view;                                 /* the task's copy, under a critical section */
static struct {
    int mode, clear;                    /* asked: mode -1 none */
} ask = { -1, 0 };
static volatile int run_state;          /* 0 starting, 1 running, -1 refused */
static volatile int mode_refused;       /* JT9's area held elsewhere: said on the screen */
static TaskHandle_t task;

/* ------------------------------------------------------------- the task */

static void weak_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    while (app_kit_radio_up() == 0)
        vTaskDelay(pdMS_TO_TICKS(100));
    if (rx_feed_start(weak_run_audio)) {
        run_state = -1;
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    kit_rx_audio(KIT_RX_MAIN, rx_feed_sample);
    run_state = 1;
    mode_refused = weak_run_set_mode(WEAK_JT9) != 0;    /* JT9's area claimed */
    for (unsigned tries = 0;; tries++) {
        uint64_t utc;
        int src, mode, clear;
        unsigned pc_min = 0;
        static int by_net;              /* stays: whose time it is that got too old */

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        jt9_tx_check();                 /* a message just accepted: can it be sent (before it keys) */
        taskENTER_CRITICAL();
        mode = ask.mode;
        clear = ask.clear;
        ask.mode = -1;
        ask.clear = 0;
        taskEXIT_CRITICAL();
        if (mode < 0 && mode_refused && tries % 20 == 0) {
            struct weak_status now;

            weak_run_status(&now);
            mode = now.mode;            /* the area held elsewhere: asked again each second */
        }
        if (mode >= 0)
            mode_refused = weak_run_set_mode(mode) != 0;
        if (clear)
            weak_run_clear();
        src = rx_clock_ms(&clk, &gps, now_ms(), &utc);
        if (src != RX_T_GPS) {          /* indoors: the network's or the PC's, while it is good for a slot (ontime.h) */
            struct ontime pc;

            ontime_get(&pc);
            if (pc.src == ONTIME_PC || pc.src == ONTIME_NET) {
                by_net = pc.src == ONTIME_NET;
                src = rx_clock_pc(&clk, pc.unix_ms, now_ms(), &utc);
                pc_min = pc.age_s / 60u;
            }
        }
        if (jt9_tx_on_air())
            weak_run_abort();           /* our own minute: nothing heard in it */
        weak_run_step(utc, rx_feed_written());  /* the slot's audio in; at its end, decoded */
        {
            struct weak_status st;
            struct weak_line l[SHOWN];
            int n;

            weak_run_status(&st);
            n = weak_run_lines(l, SHOWN);
            taskENTER_CRITICAL();
            view.st = st;
            memcpy(view.line, l, sizeof l);
            view.n_lines = n;
            view.utc_ms = utc;
            view.clock_src = src;
            view.pc_min = pc_min;
            view.by_net = by_net;
            view.lost = rx_feed_lost();
            view.seq = st.slots;
            taskEXIT_CRITICAL();
        }
    }
}

/* ------------------------------------------------------------ the screen */

enum { K_BAND, K_CLEAR, K_MSG, K_TEXT, K_TX, K_STOP, K_LOG, K_EXIT,
#if WEAK_OWN_CODES
       K_MODE,
#endif
       K_N };
static const char *const key_names[K_N] = { "BAND", "CLEAR", "MSG", "TEXT", "TX", "STOP", "LOG", "EXIT",
#if WEAK_OWN_CODES
                                            "MODE",
#endif
};

#define OFFSET_HZ 1500                  /* the TX signal's sync tone at the start */
#define STEP_HZ   10                    /* a step of MULTI */

static struct {
    lv_obj_t *state, *dial, *clock, *slot, *tx, *note, *head, *rows[SHOWN], *keys[K_N];
    lv_obj_t *panel, *ta;               /* TEXT's keyboard, over the page */
} u;

/* the contact: the gui task's */
static struct jt9_qso qso;
static char own[JT9_OWN_N];             /* TEXT's: 13 characters */
static char note_s[96];                 /* what the last key did or why not; "" the usual note */
static int offset = OFFSET_HZ;
static uint32_t seen;                   /* view.seq looked at */

static void note(const char *what, const char *why)
{
    lv_snprintf(note_s, sizeof note_s, "%s%s", what, why);
}

/* our call and grid: the settings', the grid the GPS's when it has a fix */
static void me(char call[16], char grid[8])
{
    struct settings s;
    char g[8];
    unsigned n = sizeof s.ft8_call < 16 ? (unsigned)sizeof s.ft8_call : 16u;

    settings_get(&s);
    memcpy(call, s.ft8_call, n);
    call[n - 1] = 0;
    gps_grid(g);
    memcpy(grid, g[0] ? g : s.ft8_grid, 4);
    grid[4] = 0;
}

static int message(char out[JT9_TEXT])
{
    char call[16], grid[8];

    me(call, grid);
    return jt9_make(out, &qso, call, grid, own);
}

static void close_text(void)
{
    if (u.panel)
        lv_obj_delete_async(u.panel);
    u.panel = u.ta = 0;
}

static void on_text(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY && u.ta) {
        lv_snprintf(own, sizeof own, "%s", lv_textarea_get_text(u.ta));
        for (int i = 0; own[i]; i++)
            if (own[i] >= 'a' && own[i] <= 'z')
                own[i] = (char)(own[i] - 32);
        for (size_t n = strlen(own); n && own[n - 1] == ' '; n--)
            own[n - 1] = 0;             /* JT9 drops them: refused else, as text it changes */
        qso.step = own[0] ? JT9_OWN : JT9_CQ;
        note_s[0] = 0;
    }
    close_text();
}

/* TEXT: 13 characters of JT9's alphabet. OK keeps them in the TX line; the
 * TX key sends them */
static void open_text(lv_obj_t *root)
{
    lv_obj_t *kb, *l;

    close_text();
    u.panel = lv_obj_create(root);
    lv_obj_set_size(u.panel, RX_UI_W, RX_UI_H);
    lv_obj_set_pos(u.panel, 0, 0);
    lv_obj_set_style_pad_all(u.panel, 0, 0);
    lv_obj_set_style_bg_color(u.panel, lv_color_hex(0x10141C), 0);
    l = rx_ui_label(u.panel, &lv_font_montserrat_14, RX_UI_DIM, 10, 4, RX_UI_W - 20);
    lv_label_set_text(l, "JT9 text: 13 of 0-9 A-Z + - . / ? and space. OK keeps it, TX sends it");
    u.ta = lv_textarea_create(u.panel);
    lv_textarea_set_one_line(u.ta, true);
    lv_textarea_set_max_length(u.ta, JT9_OWN_N - 1);
    lv_textarea_set_text(u.ta, own);
    lv_obj_set_size(u.ta, RX_UI_W - 20, 36);
    lv_obj_set_pos(u.ta, 10, 24);
    kb = lv_keyboard_create(u.panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
    lv_obj_set_size(kb, RX_UI_W, RX_UI_H - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, u.ta);
    lv_obj_add_event_cb(kb, on_text, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_text, LV_EVENT_CANCEL, 0);
}

static void press_tx(void)
{
    struct kit_rx rx;
    char t[JT9_TEXT];
    int why;

    kit_rx_get(KIT_RX_MAIN, &rx);
    /* an empty message refused there, after Transmit OFF and the lock */
    message(t);
    why = jt9_tx_send(t, offset, qso.step == JT9_CQ || !qso.call[0] ? -1 : qso.parity, rx.hz, rx.mode);
    if (why != TXG_OK)
        note("JT9 TX: ", jt9_tx_why_text(why));
    else
        note_s[0] = 0;
}

static int can_usb(uint32_t hz)
{
    return kit_rx_can(KIT_RX_MAIN, hz, KIT_USB);
}

static void press_band(void)
{
    struct kit_rx rx;

    kit_rx_get(KIT_RX_MAIN, &rx);
    if (kit_rx_tune(KIT_RX_MAIN, jt9_dial_next(rx.hz, can_usb), KIT_USB))
        note("BAND: ", "the radio did not take it");
    else
        note_s[0] = 0;
}

static void leave(void)
{
    jt9_tx_stop();                      /* nothing on the air, then back */
    app_kit_exit();
}

static void jt9_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e), sending = jt9_tx_busy();

    switch (k) {
    case K_BAND:
        if (!sending)
            press_band();
        break;
    case K_CLEAR:
        taskENTER_CRITICAL();
        ask.clear = 1;
        taskEXIT_CRITICAL();
        if (!sending)
            memset(&qso, 0, sizeof qso);
        note_s[0] = 0;
        break;
    case K_MSG:
        if (!sending)
            jt9_next(&qso, own[0] != 0);
        note_s[0] = 0;
        break;
    case K_TEXT:
        if (!sending)                   /* never over STOP */
            open_text(lv_obj_get_parent(u.state));
        break;
    case K_TX:
        press_tx();
        break;
    case K_STOP:
        jt9_tx_stop();
        break;
    case K_LOG: {
        char rst[8] = "";

        if (qso.call[0] && qso.snr)
            lv_snprintf(rst, sizeof rst, "-%02d", -qso.snr);
        kit_qso_log(qso.call, "JT9", "", rst, qso.got);
        break;
    }
    case K_EXIT:
        leave();
        break;
#if WEAK_OWN_CODES
    case K_MODE:
        taskENTER_CRITICAL();
        ask.mode = weak_run_next_mode(ask.mode >= 0 ? ask.mode : view.st.mode);
        taskEXIT_CRITICAL();
        break;
#endif
    default:
        break;
    }
}

static const char *mode_note(int mode)
{
#if !WEAK_OWN_CODES
    (void)mode;
    return "Heard: sync tones 1000 to 2757 Hz. Tap a message to answer, hold: station";
#else
    return mode == WEAK_JT9 ? "JT9: the real JT9 (K1JT), sync tone searched 1000 to 2757 Hz audio."
         : mode == WEAK_FST4W ? "FST4W-120: ShackBox's own code, NOT WSJT-X compatible: only ShackBox's own "
                                "encoding decodes. 1390 to 1610 Hz audio. Receive only."
         : "MSK144: ShackBox's own code, NOT WSJT-X compatible: only ShackBox's own encoding decodes. "
           "Pings in 15 s slots, 1400 to 1600 Hz. Receive only.";
#endif
}

/* a message held: the page of the station that sent it */
static int pick_row(intptr_t i, struct stn_open *o)
{
    struct weak_line l;
    struct kit_rx rx;
    uint64_t utc;
    int have;

    taskENTER_CRITICAL();
    l = view.line[i];
    have = i < view.n_lines;
    utc = view.utc_ms;
    taskEXIT_CRITICAL();
    if (!have || stn_in_text(l.text, o->q.call))
        return 0;
    kit_rx_get(KIT_RX_MAIN, &rx);
    o->h.have = o->h.has_snr = 1;
    o->h.snr = l.snr_db;
    o->h.hz = rx.hz + (uint32_t)(l.freq_dhz / 10);     /* USB: the audio above the dial */
    if (utc && l.slot_utc && utc / 1000u >= l.slot_utc)
        o->h.ago_s = (uint32_t)(utc / 1000u) - l.slot_utc;
    lv_snprintf(o->h.mode, sizeof o->h.mode, "%s", weak_run_name(l.mode));
    lv_snprintf(o->h.text, sizeof o->h.text, "%s", l.text);
    return 1;
}

/* a message tapped: its station is the one to answer */
static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e), have;
    struct weak_line l;
    char call[16], grid[8];

    taskENTER_CRITICAL();
    l = view.line[i];
    have = i < view.n_lines;
    taskEXIT_CRITICAL();
    if (!have || l.mode != WEAK_JT9 || jt9_tx_busy())
        return;
    me(call, grid);
    if (jt9_heard(&qso, l.text, l.snr_db, l.slot_utc, call, 1))
        note_s[0] = 0;
}

static void gui_build(lv_obj_t *scr)
{
    lv_obj_t *t = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_FG, 8, 4, 0);

    lv_label_set_text(t, "JT9");
    u.state = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_GREEN, 56, 4, 0);
    u.dial = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_CYAN, 138, 9, 120);
    u.clock = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 262, 9, 212);
    u.slot = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_FG, 8, 30, 464);
    u.tx = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_CYAN, 8, 48, 464);
    u.note = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_AMBER, 8, 66, 464);
    u.head = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 8, 84, 464);
    lv_label_set_text(u.head, "UTC      dB   DT    Hz    message");
    for (int i = 0; i < SHOWN; i++) {
        u.rows[i] = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_FG, 8, 102 + 15 * i, 464);
        stn_touch(u.rows[i], STN_HOLD, pick_row, i);
        lv_obj_add_event_cb(u.rows[i], on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    rx_ui_keys(scr, key_names, K_N, jt9_key, u.keys);
    lv_obj_set_style_bg_color(u.keys[K_STOP], lv_color_hex(0xB02020), 0);
    kit_qso_set_busy(jt9_tx_busy);      /* never over STOP while a message waits or is sent */
}

static void hms(char *o, size_t n, uint32_t unix_s)
{
    uint32_t d = unix_s % 86400u;

    lv_snprintf(o, n, "%02lu%02lu%02lu", (unsigned long)(d / 3600u), (unsigned long)(d / 60u % 60u),
                (unsigned long)(d % 60u));
}

/* the dial and the mode; the page hears JT9 in USB alone */
static void draw_dial(int mode)
{
    struct kit_rx rx;
    char t[40];

    kit_rx_get(KIT_RX_MAIN, &rx);
    lv_snprintf(t, sizeof t, "%lu.%04lu %s%s%s", (unsigned long)(rx.hz / 1000000u),
                (unsigned long)(rx.hz % 1000000u / 100u), kit_mode_name(rx.mode), mode == WEAK_JT9 ? "" : " ",
                mode == WEAK_JT9 ? "" : weak_run_name(mode));
    lv_label_set_text(u.dial, t);
    lv_obj_set_style_text_color(u.dial, lv_color_hex(rx.mode == KIT_USB ? RX_UI_CYAN : RX_UI_AMBER), 0);
}

/* the TX line (what TX would send, or is sending) and the note under it */
static void draw_tx(int mode)
{
    char m[JT9_TEXT], t[96];
    int have = message(m) == 0, why, wait = jt9_tx_wait_s(), over = jt9_tx_ended(&why);
    struct kit_rx rx;

    if (jt9_tx_on_air())
        lv_snprintf(t, sizeof t, "SENDING %d Hz: %s   (STOP ends it)", offset, jt9_tx_text());
    else if (wait >= 0)
        lv_snprintf(t, sizeof t, "TX in %d s, %d Hz: %s   (STOP ends it)", wait, offset, jt9_tx_text());
    else
        lv_snprintf(t, sizeof t, "TX %d Hz: %s", offset, have ? m : "set your call and grid (SET > My Station)");
    lv_label_set_text(u.tx, t);
    if (over)
        note(over > 0 ? "JT9: " : "JT9 TX: ", over > 0 ? "sent" : why == TXG_OK ? "stopped" : jt9_tx_why_text(why));
    kit_rx_get(KIT_RX_MAIN, &rx);
    if (note_s[0])
        lv_label_set_text(u.note, note_s);
    else if (rx.mode != KIT_USB)
        lv_label_set_text(u.note, "JT9 is heard in USB: BAND goes to a JT9 dial");
    else if (jt9_tx_locked())
        lv_label_set_text(u.note, "JT9 TX: locked (bench check first): receive only");
    else
        lv_label_set_text(u.note, mode_note(mode));
}

static void gui_tick(void)
{
    struct weak_status st;
    struct weak_line l[SHOWN];
    int n, src, state = run_state;
    uint64_t utc;
    uint32_t seq;
    unsigned pc_min;
    int net;
    char t[128], a[12], from_pc[20], call[16], grid[8], from[JT9_CALL], rest[8];

    {
        struct kit_rx rx;

        kit_rx_get(KIT_RX_MAIN, &rx);
        jt9_tx_poll(rx.hz, rx.mode);    /* the message at its minute; over after it */
    }
    taskENTER_CRITICAL();
    st = view.st;
    memcpy(l, view.line, sizeof l);
    n = view.n_lines;
    utc = view.utc_ms;
    src = view.clock_src;
    pc_min = view.pc_min;
    net = view.by_net;
    seq = view.seq;
    taskEXIT_CRITICAL();
    me(call, grid);
    if (seq != seen) {                  /* a slot decoded: was one of them for us */
        seen = seq;
        for (int i = n - 1; i >= 0 && !jt9_tx_busy(); i--)
            if (l[i].mode == WEAK_JT9 && l[i].slot_utc == l[0].slot_utc)
                jt9_heard(&qso, l[i].text, l[i].snr_db, l[i].slot_utc, call, 0);
    }
    lv_label_set_text(u.state, state < 0 ? "ERROR" : jt9_tx_on_air() ? "TX" : state ? "RX" : "...");
    lv_obj_set_style_text_color(u.state, lv_color_hex(state > 0 && !jt9_tx_on_air() ? RX_UI_GREEN : RX_UI_AMBER), 0);
    draw_dial(st.mode);
    if (utc) {
        hms(a, sizeof a, (uint32_t)(utc / 1000u));
        lv_snprintf(from_pc, sizeof from_pc, "%s %u min", net ? "NET" : "PC", pc_min);
        lv_snprintf(t, sizeof t, "%s UTC  %s", a,
                    src == RX_T_GPS ? "GPS" : src == RX_T_PC ? from_pc : src == RX_T_HELD ? "GPS lost: held"
                    : src == RX_T_PC_OLD ? (net ? "network time too old" : "PC time too old") : "ShackBox's (no GPS yet)");
    } else {
        lv_snprintf(t, sizeof t, "no UTC: GPS, NTP or PC time");
    }
    lv_label_set_text(u.clock, t);
    lv_obj_set_style_text_color(u.clock, lv_color_hex(src == RX_T_GPS || src == RX_T_PC ? RX_UI_DIM : RX_UI_AMBER), 0);
    if (state < 0) {
        lv_snprintf(t, sizeof t, "not started: no 12 kHz receive audio");
    } else if (mode_refused) {
        lv_snprintf(t, sizeof t, "JT9 refused: another receiver holds the work area");
    } else if (!utc) {
        lv_snprintf(t, sizeof t, "waiting for UTC (the slots are cut by the clock)");
    } else {
        uint32_t into, per = weak_run_period_s(st.mode);

        weak_run_slot_of(st.mode, utc, &into);
        if (st.in_slot)
            lv_snprintf(t, sizeof t, "slot %lu s of %lu; %lu slots decoded, %d in the last; %lu messages",
                        (unsigned long)(into / 1000u), (unsigned long)per, (unsigned long)st.slots, st.last_n < 0 ? 0 : st.last_n,
                        (unsigned long)st.decodes);
        else
            lv_snprintf(t, sizeof t, "next slot in %lu s; %lu slots decoded, %d in the last; %lu messages",
                        (unsigned long)(per - into / 1000u), (unsigned long)st.slots, st.last_n < 0 ? 0 : st.last_n,
                        (unsigned long)st.decodes);
    }
    lv_label_set_text(u.slot, t);
    draw_tx(st.mode);
    for (int i = 0; i < SHOWN; i++) {
        if (i >= n) {
            lv_label_set_text(u.rows[i], i == 0 ? "(nothing decoded yet)" : "");
            lv_obj_set_style_text_color(u.rows[i], lv_color_hex(RX_UI_DIM), 0);
            continue;
        }
        hms(a, sizeof a, l[i].slot_utc);
        lv_snprintf(t, sizeof t, "%s  %+3d  %+2d.%d  %4ld  %s%s", a, l[i].snr_db, l[i].dt_ds / 10,
                    (l[i].dt_ds < 0 ? -l[i].dt_ds : l[i].dt_ds) % 10, (long)(l[i].freq_dhz / 10), l[i].text,
                    l[i].mode != st.mode ? (l[i].mode == WEAK_JT9 ? "  (JT9)" : l[i].mode == WEAK_FST4W ? "  (FST4W)" : "  (MSK144)") : "");
        lv_label_set_text(u.rows[i], t);
        /* the station picked in the TX line's colour */
        lv_obj_set_style_text_color(u.rows[i], lv_color_hex(!jt9_from(l[i].text, from, rest) && qso.call[0] &&
                                                            !strcmp(from, qso.call) ? RX_UI_CYAN : RX_UI_FG), 0);
    }
}

/* ----------------------------------------------------------- the console */

static int cmd_weak(int argc, char **argv)
{
    struct weak_status st;
    struct weak_line l[SHOWN];
    int n, src;
    uint64_t utc;
    uint32_t lost;

    if (argc >= 2 && same_text(argv[0], "mode")) {
        int m = same_text(argv[1], "msk144") ? WEAK_MSK144 : same_text(argv[1], "jt9") ? WEAK_JT9
              : same_text(argv[1], "fst4w") ? WEAK_FST4W : -1;

        if (m < 0)
            return CMD_USAGE;
        if (m != WEAK_JT9 && !WEAK_OWN_CODES) {
            say("weak: %s is not in this build (JT9 only: ShackBox's own %s decodes no real signal)\n",
                weak_run_name(m), weak_run_name(m));
            return CMD_OK;
        }
        taskENTER_CRITICAL();
        ask.mode = m;
        taskEXIT_CRITICAL();
        say("weak: %s from the next whole slot\n", weak_run_name(m));
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "clear")) {
        taskENTER_CRITICAL();
        ask.clear = 1;
        taskEXIT_CRITICAL();
        say("weak: the decodes cleared\n");
        return CMD_OK;
    }
    if (argc >= 1)
        return CMD_USAGE;
    taskENTER_CRITICAL();
    st = view.st;
    memcpy(l, view.line, sizeof l);
    n = view.n_lines;
    utc = view.utc_ms;
    src = view.clock_src;
    lost = view.lost;
    taskEXIT_CRITICAL();
    say("weak: %s, %s; UTC %s; %lu slots decoded, %lu messages; %lu audio samples lost; TX %s\n",
        weak_run_name(st.mode), run_state < 0 ? "not started" : st.in_slot ? "taking a slot" : "waiting for a slot",
        !utc ? "not known" : src == RX_T_GPS ? "GPS" : src == RX_T_PC ? "the PC's" : src == RX_T_PC_OLD ? "the PC's, old"
        : src == RX_T_HELD ? "GPS held" : "ShackBox's",
        (unsigned long)st.slots, (unsigned long)st.decodes, (unsigned long)lost,
        jt9_tx_locked() ? "locked (bench check first)" : "unlocked");
    for (int i = 0; i < n; i++) {
        char a[12];

        hms(a, sizeof a, l[i].slot_utc);
        say("  %s %s %s%d dB %c%d.%d s %ld.%ld Hz %s\n", a, weak_run_name(l[i].mode),
            l[i].snr_db < 0 ? "" : "+", l[i].snr_db, l[i].dt_ds < 0 ? '-' : '+',
            (l[i].dt_ds < 0 ? -l[i].dt_ds : l[i].dt_ds) / 10, (l[i].dt_ds < 0 ? -l[i].dt_ds : l[i].dt_ds) % 10, (long)(l[i].freq_dhz / 10), (long)(l[i].freq_dhz % 10),
            l[i].text);
    }
    if (task)
        say("  the decoders' task: %lu bytes of its stack never used\n",
            (unsigned long)(uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t)));
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "weak", WEAK_OWN_CODES ? "[mode msk144|jt9|fst4w | clear]" : "[clear]", 0,
      "JT9: the decodes, the clock, the transmit lock", cmd_weak },
    { "gen_tx", "[unlock|lock jt9]", 0,
      "the transmit locks; unlock jt9 for the bench (USB only, not saved, NOT bench-tested) (gen_tx.c)",
      gen_tx_cmd },
};

/* --------------------------------------------------------------- the app */

/* before the scheduler: ShackBox's UTC from the hand-over, the GPS task */
static void start(void)
{
    struct handover h;

    rx_clock_start(&clk, handover_peek(HANDOVER, &h) ? h.utc : 0, 0);
    gps_init();
    if (kit_tx_start())                 /* the samples' task once keyed (kit_tx.h); locked: gen_tx.h GEN_TX_BENCH_JT9 */
        LOGE("no room for the transmit signal's task");
    if (!task)
        xTaskCreate(weak_task, "weak", WEAK_STACK, 0, 1, &task);
}

static void card_ready(void)
{
    struct settings s;

    settings_get(&s);
    gps_set_on(!s.gps_off);             /* as ShackBox keeps it (SET > GPS) */
}

static int on_input(const struct input_event *e)
{
    if (e->type == INPUT_KEY && e->id == KEY_EXIT) {
        if (e->value)
            leave();                    /* as EXIT on the screen: a message being sent stopped */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI) {
        if (!jt9_tx_busy()) {           /* MULTI: the TX offset */
            offset += e->value * STEP_HZ;
            offset = offset < JT9_TX_LOW_HZ ? JT9_TX_LOW_HZ
                   : offset > JT9_TX_HIGH_HZ - JT9_TX_WIDTH_HZ ? JT9_TX_HIGH_HZ - JT9_TX_WIDTH_HZ : offset;
        }
        return 1;
    }
    return 0;
}

static void leaving(void)
{
    jt9_tx_stop();                      /* a message being sent stopped */
    kit_rx_audio(KIT_RX_MAIN, 0);
}

static void info(void)
{
    say("JT9: %s; TX %s\n", run_state < 0 ? "not started" : "running",
        jt9_tx_locked() ? "locked (bench check first)" : "unlocked");
}

const struct app_def app_def = {
    .name = "JT9",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .radio_poll = kit_tx_poll,
    .card_ready = card_ready,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .input = on_input,
    .leaving = leaving,
    .info = info,
    .station = &kit_station,            /* a message held: its station's page */
};
