/* JS8.BIN: the app (apps/kit/app_kit.h, docs/APPS.md) around JS8: our own
 * receiver and message layer (shackbox-modes' sbx_js8_*, ported from
 * JS8Core, MIT), its page (app/js8_ui.c) and its sender (app/js8_tx.c, on
 * gen_tx with its own TXG_SRC_JS8, locked by GEN_TX_BENCH_JS8 0).
 * ShackBox starts it from MENU 2 > DIGITAL > JS8 (or APPS); EXIT brings
 * ShackBox back. It is an app because its receiver needs 0.2 to 1.6 MB
 * (Slow with the slot's audio kept), more than APP.BIN can spare.
 *
 * Tasks: the kit's (gui, remote, dsp, power) and JS8's own (js8_task,
 * VFP: the library is hard-float), which converts the receive audio
 * (16 kHz, the kit's audio_sample into a ring) to 12 kHz and runs the
 * receiver's slots on the GPS's UTC (js8_rx.c), decoding at each slot's
 * end. The receiver's memory is the app's free RAM (app_kit_spans), lent
 * once, with the JSC dictionary beside it (js8_dict.h: read from the card
 * by the remote task, card_poll, never while a transmission waits or is on).
 * The GPS: as HamClock, from ShackBox's UTC in the hand-over until
 * the receiver has its own time; slots wait for the GPS's time. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "dials.h"
#include "fat.h"
#include "ft8_slot.h"
#include "gen_tx.h"
#include "gps.h"
#include "js8_dict.h"
#include "js8_inbox.h"
#include "js8_rx.h"
#include "js8_tx.h"
#include "js8_ui.h"
#include "keys.h"
#include "kit_radio.h"
#include "kit_station.h"
#include "kit_tx.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "shackbox_audio.h"
#include "shackbox_js8.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "js8app"

#define RING_N  (16000 * 16)            /* 16 s of the 16 kHz feed: a slot's decode must take less */
#define POLL_MS 10
#define STACK   8192                    /* words, 32 KB: the library's receiver runs here (~15 KB, stack_depth.py) */

static int16_t ring[RING_N];
static volatile uint32_t ring_w;
static TaskHandle_t task;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

int32_t js8_utc_ms(void)
{
    int hh, mm, ss;
    uint32_t at;

    if (!gps.on || !gps.time_ok)
        return -1;
    do {                                /* the GPS task writes them: a steady copy */
        at = gps.rmc_ms;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    return ft8_utc_ms(hh, mm, ss, at, now_ms());
}

/* the radio task: each receive sample */
static void rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    ring_w++;
}

/* the 12 kHz conversion's output (sbx_audio_feed, in js8_task) */
static void push12k(const int16_t *x, int n)
{
    js8_rx_push(x, n);
}

/* the app's free RAM: the biggest span to the receiver, the JSC dictionary
 * in the others and that one's end (Slow, the biggest need, left whole) */
static void lend(void)
{
    struct app_kit_span sp[4];
    struct js8_dict_mem m[4];
    uint32_t len;
    int n = app_kit_spans(sp, 4), best = -1;

    for (int i = 0; i < n; i++) {
        m[i] = (struct js8_dict_mem){ sp[i].at, sp[i].len };
        if (best < 0 || sp[i].len > sp[best].len)
            best = i;
    }
    if (best >= 0) {
        len = js8_dict_lend(m, n, best, sbx_js8_size(SBX_JS8_SLOW, 100, 3100, 1));
        js8_rx_lend(sp[best].at, len);
        LOGI("receiver memory: %lu bytes (%s)", (unsigned long)len, sp[best].what);
    } else {
        LOGW("no memory for the receiver");
    }
}

static void js8_task(void *arg)
{
    TickType_t last;
    uint32_t r;
    int on = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    lend();
    while (!app_kit_radio_up())         /* the radio first: the settings read, the feed */
        vTaskDelay(pdMS_TO_TICKS(100));
    sbx_audio_set_rate(16000);          /* the feed's (RING_N): no conversion without it */
    if (sbx_audio_add(12000, push12k) < 0)
        LOGW("no 12 kHz conversion: JS8 hears nothing");
    kit_rx_audio(KIT_RX_MAIN, rx_sample);
    r = ring_w;
    last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(POLL_MS));
        js8_tx_check();                 /* a message just accepted: can it be sent (before it keys) */
        if (js8_rx_wanted()) {
            js8_rx_step(ring, RING_N, ring_w, &r, js8_utc_ms());
            on = 1;
        } else {
            if (on)
                js8_rx_let_go();
            on = 0;
            r = ring_w;
        }
    }
}

/* the message's tones once keyed (kit_tx.h; TX-locked, gen_tx.h GEN_TX_BENCH_JS8) */
static void start(void)
{
    if (js8_inbox_init())               /* RAM only; relay off; the file read in card_poll */
        LOGW("JS8 inbox: no room");
    if (kit_tx_start())
        LOGE("no room for the transmit signal's task");
    gps_init();
    if (!task)
        xTaskCreate(js8_task, "js8", STACK, 0, 1, &task);
}

/* The store-and-forward inbox's card file (JS8INBOX.BIN, sd_paths.h SDF_JS8INBOX) and
 * the feed of completed messages, all in the remote task (card_poll), so
 * the inbox is touched by one task only. Our call is SET > My Station's. */
#define INBOX_DATE 0x5B87               /* no clock here (as kmem_file.c) */
static uint8_t inbox_buf[5120];         /* >= 32 notes (save_len ~4.3 kB, rounded to a sector) */
static uint32_t inbox_fed_w;            /* lines fed so far (js8_rx_total) */
static int inbox_loaded;

static void inbox_mycall(char *out, int cap)
{
    struct settings s;
    int k;

    settings_get(&s);
    k = (int)sizeof s.ft8_call;
    if (k > cap - 1)
        k = cap - 1;
    memcpy(out, s.ft8_call, (unsigned)k);
    out[k] = 0;
}

static void inbox_card(void)
{
    uint32_t dir, cluster, size, w, start;
    char call[16];

    if (!js8_inbox_ok() || sdp_file_dir(SDF_JS8INBOX, &dir))
        return;
    if (!inbox_loaded) {                /* read the file once */
        if (fat_find_in(dir, JS8_INBOX_FILE, 0, &cluster, &size) == 0
            && size <= sizeof inbox_buf
            && fat_load(cluster, size, inbox_buf, sizeof inbox_buf) == 0)
            js8_inbox_load(inbox_buf, size);
        inbox_loaded = 1;
        inbox_fed_w = js8_rx_total();   /* skip what was heard before we loaded */
    }
    /* feed the completed messages heard since last time (dedup in the
     * library; QUERY/RELAY act once because each line is fed once) */
    inbox_mycall(call, sizeof call);
    w = js8_rx_total();
    start = w > JS8_LINES ? w - JS8_LINES : 0;
    if (inbox_fed_w < start)
        inbox_fed_w = start;            /* older lines rolled out of the ring */
    while (inbox_fed_w < w) {
        struct js8_line l;
        int off = (int)(w - 1 - inbox_fed_w);
        if (call[0] && js8_rx_line(off, &l) == 0 && l.complete)
            js8_inbox_feed(call, l.text, l.slot_s);
        inbox_fed_w++;
    }
    /* write the file when the store changed, never while a transmission
     * is near (the dictionary read is paused then too) */
    if (js8_inbox_dirty() && !js8_tx_near()) {
        uint32_t n = js8_inbox_save(inbox_buf, sizeof inbox_buf);
        if (n && fat_done(fat_write(dir, JS8_INBOX_FILE, inbox_buf, n, INBOX_DATE, 0)) == 0)
            js8_inbox_saved();
        else
            LOGW(JS8_INBOX_FILE ": not written");
    }
}

static void card_ready(void)
{
    struct settings s;

    settings_get(&s);
    gps_set_on(!s.gps_off);             /* on or off as ShackBox keeps it (SET > GPS) */
}

/* the remote task, the card's owner */
static void card_poll(void)
{
    js8_dict_poll(js8_tx_near());
    inbox_card();                       /* the inbox file and the feed, one task */
    js8_box_serve();                    /* the page's INBOX: what it asked, what it shows */
}

static void on_exit(void)
{
    js8_tx_stop();                      /* nothing on the air, then back */
    app_kit_exit();
}

static void gui_build(lv_obj_t *scr)
{
    js8_ui_build(scr, 0, on_exit);
}

static void gui_tick(void)
{
    js8_ui_update();
}

static int on_input(const struct input_event *e)
{
    if (e->type == INPUT_KEY && e->id == KEY_EXIT) {
        if (e->value)
            on_exit();                  /* as EXIT on the screen: a message being sent stopped */
        return 1;
    }
    if (e->type == INPUT_DIAL && e->id == DIAL_MULTI) {
        js8_ui_dial(e->value);          /* MULTI: the TX offset, 10 Hz a step */
        return 1;
    }
    return 0;
}

static void leaving(void)
{
    js8_ui_closed();                    /* a message being sent stopped */
    kit_rx_audio(KIT_RX_MAIN, 0);
}

static int cmd_js8(int argc, char **argv)
{
    struct js8_rx_status s;
    struct js8_line l;

    (void)argv;
    if (argc >= 1)
        return CMD_USAGE;
    js8_rx_status(&s);
    say("JS8: %s, %d..%d Hz, %d pass(es); %lu slots, %d frames last; UTC %s; TX %s\n",
        s.on ? "receiving" : "off", s.lo_hz, s.hi_hz, s.keep ? 3 : 1, (unsigned long)s.slots, s.last_n,
        s.no_time ? "not known (GPS)" : "GPS", js8_tx_locked() ? "locked (bench check first)" : "unlocked");
    for (int i = JS8_LINES - 1; i >= 0; i--)
        if (js8_rx_line(i, &l) == 0)
            say("  %02lu:%02lu:%02lu %s%d dB %u Hz %s\n", (unsigned long)(l.slot_s / 3600 % 24),
                (unsigned long)(l.slot_s / 60 % 60), (unsigned long)(l.slot_s % 60),
                l.snr_db < 0 ? "" : "+", l.snr_db, l.hz, l.text);
    return CMD_OK;
}

/* JS8 inbox and relay on the console (the remote task, as card_poll, so
 * the inbox is one task's): list the notes, turn relaying on or off, clear.
 * Never keys: a delivery or relay goes out through the screen's SEND. */
static int cmd_inbox(int argc, char **argv)
{
    struct sbx_js8_note nt;
    char line[160];
    int n;

    if (argc >= 1 && same_text(argv[0], "relay")) {
        if (argc >= 2 && same_text(argv[1], "on"))
            js8_inbox_set_relay(1);
        else if (argc >= 2 && same_text(argv[1], "off"))
            js8_inbox_set_relay(0);
        else
            return CMD_USAGE;
    } else if (argc >= 1 && same_text(argv[0], "clear")) {
        js8_inbox_clear_all();
    } else if (argc >= 1) {
        return CMD_USAGE;
    }
    n = js8_inbox_count();
    say("JS8 inbox: %d note(s), relay %s; %d to send\n", n, js8_inbox_relay() ? "ON" : "off",
        js8_inbox_pending_count());
    for (int i = 0; i < n; i++)
        if (js8_inbox_note(i, &nt) == 0)
            say("  %d. for %s from %s%s: %s\n", i, nt.to, nt.from,
                (nt.flags & 1) ? " (sent)" : "", nt.body);
    if (js8_inbox_pending(line, sizeof line) > 0)
        say("  next to send: %s\n", line);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "js8", "", 0, "JS8: the receiver's state and the frames heard", cmd_js8 },
    { "inbox", "[relay on|off | clear]", 0,
      "JS8 store-and-forward: the notes, the relay switch (off by default), what is queued to send",
      cmd_inbox },
    { "gen_tx", "[unlock|lock js8]", 0,
      "the transmit locks; unlock js8 for the bench (USB only, not saved, NOT bench-tested) (gen_tx.c)",
      gen_tx_cmd },
};

static void info(void)
{
    struct js8_rx_status s;
    char dict[40];

    js8_rx_status(&s);
    js8_dict_text(dict, sizeof dict);
    say("JS8: %s; %lu slots; audio lost %lu samples; %s\n", s.on ? "receiving" : "off", (unsigned long)s.slots,
        (unsigned long)s.lost, dict);
}

const struct app_def app_def = {
    .name = "JS8",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .radio_poll = kit_tx_poll,
    .card_ready = card_ready,
    .card_poll = card_poll,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .input = on_input,
    .leaving = leaving,
    .info = info,
    .station = &kit_station,            /* a call tapped: its station's page */
};
