/* The SCAN page and the scan while it runs: see scan_ui.h */
#include "FreeRTOS.h"
#include "task.h"
#include "memory.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "radio_ui.h"
#include "rx_look.h"
#include "scan.h"
#include "scan_ui.h"
#include "scanner_ui.h"
#include "settings.h"
#include "cp_tune.h"
#include "lib.h"
#include "tone_sql.h"
#include "dsp.h"
#include "dv_look.h"
#include "voc_cmd.h"
#include "theme.h"
#include "lang.h"

static struct scan scan;
static struct dv_look dv;              /* its channel in a digital voice mode */
static lv_obj_t *chip, *chip_text;      /* in the status bar while it runs */
static int chip_held = -1;              /* what the chip says now; -1 nothing yet */

static struct {
    lv_obj_t *hint;                     /* what RESUME does, or that SQL is open */
    int hint_sql;
    lv_obj_t *root, *prog_text, *mem_text, *tone_text, *resume_text;
    void (*exit)(void), (*done)(void);
    uint32_t mem_seq;
    int hold_shown;
    int top;
    int tone;                           /* TONE SCAN: this page started it */
    int scanner;                        /* the page shows SCANNER (scanner_ui.c) */
} p;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* what the radio is on (or about to be), as radio_ui.c's tuned() */
static uint32_t tuned_hz(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

static int tuned_mode(void)
{
    return radio_want_mode >= 0 ? radio_want_mode : radio.mode;
}

static int hold(void)
{
    struct settings s;

    settings_get(&s);
    return s.scan_hold != 0;
}

/* PROGRAM's range: the band key's, else the scope's window */
static int prog_range(uint32_t *lo, uint32_t *hi)
{
    uint32_t hz = tuned_hz();

    if (radio_ui_band_edges(hz, lo, hi))
        return 1;
    if (radio.scope_khz > 0 && radio.scope_centre) {
        uint32_t half = (uint32_t)radio.scope_khz * 500u;

        *lo = radio.scope_centre - half;
        *hi = radio.scope_centre + half;
        return 1;
    }
    return 0;
}

static int mem_count(void)
{
    struct mem_ch c;
    int n = 0;

    for (int i = 0; i < MEM_N; i++)
        n += memory_get(i, &c);
    return n;
}

/* ------------------------------------------------------------ the scan */

static void chip_click(lv_event_t *e)
{
    (void)e;
    scan_ui_stop();
}

static void chip_show(int on)
{
    if (on && !chip) {
        chip = ui_box(lv_layer_top(), (LV_HOR_RES - 96) / 2, 1, 96, 21);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(chip, 4, 0);
        lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(chip, 8);
        lv_obj_add_event_cb(chip, chip_click, LV_EVENT_CLICKED, 0);
        chip_text = ui_text(chip, &ui_font_bold_16, UI_BG0, "");
        lv_obj_center(chip_text);
        chip_held = -1;
    } else if (!on && chip) {
        lv_obj_delete(chip);
        chip = 0;
    }
}

/* SQL open on everything: a scan stays on the first channel (#286) */
static int sql_open(void)
{
    return scan_look_sql_open(tuned_mode(), radio.sql, radio_sql_reading(tuned_mode()));
}

static void start(enum scan_kind kind)
{
    struct scan_cfg c = { 0 };

    scanner_ui_stop();                  /* one scan at a time */
    memset(&dv, 0, sizeof dv);
    c.kind = kind;
    c.resume = !hold();
    c.get = memory_get;
    c.ok = radio_mode_ok;               /* refused channels skipped (radio.h) */
    if (kind == SCAN_PROG) {
        if (!prog_range(&c.lo, &c.hi)) {
            menu_ui_note(tr(STR_SCAN_SCAN_NO_RANGE_HERE));
            return;
        }
        c.mode = tuned_mode();
        radio_ui_ts(c.mode, &c.num, &c.den);
    }
    if (scan_start(&scan, &c, tuned_hz(), now_ms())) {
        menu_ui_note(kind == SCAN_MEM ? tr(STR_SCAN_SCAN_NO_MEMORY_CHANNELS) : tr(STR_SCAN_SCAN_NO_RANGE_HERE));
        return;
    }
    if (sql_open())
        menu_ui_note(tr(STR_SCAN_SQL_OPEN_SCAN_STOPS));
    if (p.done)
        p.done();                       /* the menu closes: the scan shows on the main screen */
}

void scan_ui_sql(struct scan_sql *q, const struct radio_look *r)
{
    q->sql = radio.sql;
    q->tone = radio_tone.mode == TONE_TSQL || radio_tone.mode == TONE_DTCS;
    q->s_over = q->s_near = 0;
    if (q->sql >= 127) {                /* radio.c squelch() */
        int t = (q->sql - 127) * 16383 >> 7;

        q->s_over = radio_smeter_scaled(r->smeter) > t;
        q->s_near = radio_smeter_scaled(r->smeter + SCAN_S_NEAR) > t;
    }
}

void scan_ui_look(struct scan_look *l, uint32_t now)
{
    struct scan_sql q;
    struct radio_look r;

    if (!radio.rx || !radio_look_get(&r))
        return;
    scan_ui_sql(&q, &r);
    scan_look_feed(l, now, &r, &q);
}

int scan_ui_open(struct dv_look *l, uint32_t now, int looking)
{
    int open;

    if (!radio.rx) {                    /* between two tunes, or sending: as it was */
        l->seen = now;
        return RADIO_MODE_DV(radio.mode) ? l->open : radio.squelch_open;
    }
    if (!RADIO_MODE_DV(radio.mode)) {
        l->known = 0;                   /* a digital mode after this one starts its decoder by itself */
        return radio.squelch_open;
    }
    open = dv_look_step(l, now, radio.hz, radio.mode, dv_look_count(radio.mode));
    if (!looking)
        voc_rx_anew(0);                 /* never under a call being received */
    else if (l->anew)
        voc_rx_anew(l->hz);
    return open;
}

volatile int scan_ui_eager;

/* A tune asked is taken by the radio task (below this one: it runs while
 * this waits), then its frequency goes to the sub-CPU from here. So the
 * wait is here, some ms, not a whole screen's drawing later. */
#define TAKEN_MS 15
#define LOOP_MS 5                       /* the gui task's wait in each loop (main.c) */

void scan_ui_turn(void)
{
    static uint32_t left;               /* done here the last time, in a scan */
    static int timed;
    uint32_t ms = now_ms() - left;

    ms = ms > LOOP_MS ? ms - LOOP_MS : 0;
    if (timed && scan_ui_running()) {   /* how long this task held the radio task up: "scan rate" */
        scan_look_count.gui_ms += ms;
        if (ms > scan_look_count.gui_most)
            scan_look_count.gui_most = ms;
    }
    timed = scan_ui_running();
    if (timed)
        scan_ui_poll();
    else if (!scan_ui_eager)
        return;
    for (int i = 0; i < TAKEN_MS && !radio_lo_now() && radio_want_hz && radio_want_hz != radio.hz; i++)
        vTaskDelay(pdMS_TO_TICKS(1));
    left = now_ms();
}

void scan_ui_poll(void)
{
    uint32_t hz;
    int mode, held;

    scanner_ui_poll();
    if (!scan_running(&scan)) {
        chip_show(0);
        return;
    }
    scan_ui_look(&scan.look, now_ms());
    if (scan_poll(&scan, now_ms(), radio.rx ? radio.hz : 0, scan_ui_open(&dv, now_ms(), scan.state != SCAN_HOLDING), &hz, &mode))
        radio_request(hz, mode);
    if (!scan_running(&scan)) {         /* ended on a signal (RESUME OFF) */
        chip_show(0);
        return;
    }
    chip_show(1);
    held = scan.state == SCAN_HOLDING;
    if (held != chip_held) {
        chip_held = held;
        lv_label_set_text(chip_text, held ? tr(STR_SCAN_HOLD) : tr(STR_SCAN_SCAN));
        lv_obj_set_style_bg_color(chip, ui_c(held ? UI_GREEN : UI_AMBER), 0);
    }
}

int scan_ui_running(void)
{
    return scan_running(&scan) || scanner_ui_running();
}

int scan_ui_hopping(void)
{
    return !radio_tx.on && ((scan_running(&scan) && scan.state != SCAN_HOLDING) || scanner_ui_hopping());
}

void scan_ui_stop(void)
{
    scan_stop(&scan);
    chip_show(0);
    scanner_ui_stop();
}

/* ------------------------------------------------------------ the page */

static void on_prog(lv_event_t *e)
{
    (void)e;
    start(SCAN_PROG);
}

static void on_mem(lv_event_t *e)
{
    (void)e;
    start(SCAN_MEM);
}

/* TONE SCAN (tone_sql.h): which CTCSS tone the station heard sends. A
 * touch starts it, a touch ends it, or takes the tone once one is found.
 * Receive only. It ends with the page: nothing else would show it. */
static int tone_can(void)               /* 0, or why not */
{
    return !dsp_from_sd ? STR_SCAN_TONE_DSP : tuned_mode() != RADIO_FM ? STR_SCAN_TONE_FM
         : !tone_scan_ok(&radio_tone) ? STR_SCAN_TONE_DTCS : 0;
}

static int tone_found(void)             /* 0.1 Hz, 0 none */
{
    int f = radio_tone_found;

    return radio_tone_scan && f >= 0 && f < TONE_CTCSS_N ? tone_ctcss_dhz[f] : 0;
}

static void tone_stop(void)
{
    if (p.tone)
        radio_tone_scan = 0;
    p.tone = 0;
}

static void on_tone(lv_event_t *e)
{
    unsigned now = cp_tune_now();       /* before the tone is read (cp_tune.h) */
    struct tone_cfg c = radio_tone;
    int f = radio_tone_found, dhz = tone_found(), r;
    char t[64];

    (void)e;
    if (!radio_tone_scan) {
        if (tone_can())
            return;                     /* its line says why */
        radio_tone_found = -1;
        radio_tone_scan = 1;
        p.tone = 1;
        return;
    }
    p.tone = 1;                         /* the console's too: this page has it now */
    if (dhz) {
        c.ctcss = f;
        r = cp_tune_tone(&c, now);
        if (r) {                        /* not taken: the scan and its tone stay */
            menu_ui_note(r == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
            return;
        }
        lv_snprintf(t, sizeof t, tr(STR_SCAN_TONE_SET), dhz / 10, dhz % 10);
        menu_ui_note(t);
    }
    tone_stop();
}

static void on_resume(lv_event_t *e)
{
    struct settings s;

    (void)e;
    settings_get(&s);
    s.scan_hold = !s.scan_hold;
    settings_set(&s);
}

/* after the click (its key is deleted with the rest of the page) */
static void show_scanner(void *arg)
{
    (void)arg;
    if (!p.root || p.scanner)
        return;
    scan_stop(&scan);                   /* one scan at a time */
    chip_show(0);
    tone_stop();
    lv_obj_clean(p.root);
    p.scanner = 1;
    scanner_ui_build(p.root, p.top, p.exit);
}

static void on_scanner(lv_event_t *e)
{
    (void)e;
    lv_async_call(show_scanner, 0);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (p.exit)
        p.exit();
}

static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(parent, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    return k;
}

#define HALF_W ((LV_HOR_RES - 16 - 6) / 2)     /* two in a row */

/* a wide key: its name on the left, @*text (its detail) under it */
static lv_obj_t *scan_key(int x, int y, int w, const char *name, lv_event_cb_t cb, lv_obj_t **text)
{
    lv_obj_t *k = key(p.root, x, y, w, 58, cb), *l;

    l = ui_text(k, &ui_font_bold_18, UI_FG, name);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 12, 6);
    *text = ui_text(k, &ui_font_semi_14, UI_CYAN, "");
    lv_obj_set_width(*text, w - 20);
    lv_obj_set_height(*text, lv_font_get_line_height(&ui_font_semi_14));
    lv_label_set_long_mode(*text, LV_LABEL_LONG_DOT);
    lv_obj_align(*text, LV_ALIGN_BOTTOM_LEFT, 12, -6);
    return k;
}

void scan_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*done)(void))
{
    lv_obj_t *k, *l;

    p.root = root;
    p.exit = exit;
    p.done = done;
    p.mem_seq = 0;
    p.hold_shown = -1;
    p.hint_sql = 0;
    p.hint = 0;
    p.top = top;
    p.scanner = 0;
    p.tone = 0;
    if (scanner_ui_running()) {          /* it runs: its page */
        p.scanner = 1;
        scanner_ui_build(root, top, exit);
        return;
    }
    scan_key(8, top + 8, LV_HOR_RES - 16, "PROGRAM SCAN", on_prog, &p.prog_text);
    scan_key(8, top + 72, HALF_W, "MEMORY SCAN", on_mem, &p.mem_text);
    scan_key(LV_HOR_RES - 8 - HALF_W, top + 72, HALF_W, "TONE SCAN", on_tone, &p.tone_text);
    l = ui_text(root, &ui_font_bold_16, UI_FG, tr(STR_SCAN_RESUME));
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 16, top + 146);
    k = key(root, 100, top + 138, 70, 34, on_resume);
    p.resume_text = ui_text(k, &ui_font_bold_16, UI_CYAN, "");
    lv_obj_center(p.resume_text);
    l = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_SCAN_ON_ON_AGAIN_2));
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 182, top + 138);
    p.hint = l;
    k = key(root, 8, top + 182, LV_HOR_RES - 34 - UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_scanner);
    l = ui_text(k, &ui_font_bold_18, UI_FG, tr(STR_SCANNER_SCANNER));
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 12, 0);
    l = ui_text(k, &ui_font_semi_12, UI_CYAN, tr(STR_SCANNER_KEY_DETAIL));
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 110, 0);
    k = key(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, top + 182, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H,
            on_return);
    ui_return_icon(k);
}

void scan_ui_update(void)
{
    char t[64];
    uint32_t lo, hi, num, den;
    int h;

    if (!p.root)
        return;
    if (p.scanner) {
        scanner_ui_update();
        return;
    }
    if (prog_range(&lo, &hi)) {
        int mode = tuned_mode();

        radio_ui_ts(mode, &num, &den);
        lv_snprintf(t, sizeof t, "%lu.%03lu - %lu.%03lu MHz, %lu.%02lu kHz %s",
                    (unsigned long)(lo / 1000000), (unsigned long)(lo / 1000 % 1000),
                    (unsigned long)(hi / 1000000), (unsigned long)(hi / 1000 % 1000),
                    (unsigned long)(num / den / 1000), (unsigned long)(num / den % 1000 / 10),
                    memory_mode_name(mode));
    } else {
        lv_snprintf(t, sizeof t, tr(STR_SCAN_NO_RANGE_HERE));
    }
    lv_label_set_text(p.prog_text, t);
    if (p.mem_seq != memory_seq()) {
        int n = mem_count();

        p.mem_seq = memory_seq();
        lv_snprintf(t, sizeof t, n ? tr(STR_SCAN_CHANNEL) : tr(STR_SCAN_NO_CHANNELS_MENU_MEMORY), n,
                    n == 1 ? "" : "s");
        lv_label_set_text(p.mem_text, t);
    }
    {
        int dhz = tone_found(), why = tone_can();

        if (radio_tone_scan && why)
            radio_tone_scan = 0;        /* tuned off FM */
        if (why)
            lv_snprintf(t, sizeof t, "%s", tr_id((uint16_t)why));
        else if (dhz)
            lv_snprintf(t, sizeof t, tr(STR_SCAN_TONE_USE), dhz / 10, dhz % 10);
        else
            lv_snprintf(t, sizeof t, "%s", radio_tone_scan ? tr(STR_SCAN_TONE_LISTEN) : tr(STR_SCAN_TONE_WHAT));
        if (strcmp(lv_label_get_text(p.tone_text), t))
            lv_label_set_text(p.tone_text, t);
    }
    h = sql_open();
    if (h != p.hint_sql) {
        p.hint_sql = h;
        lv_label_set_text(p.hint, h ? tr(STR_SCAN_SQL_OPEN_SCAN_STOPS) : tr(STR_SCAN_ON_ON_AGAIN_2));
        lv_obj_set_style_text_color(p.hint, ui_c(h ? UI_AMBER : UI_DIM), 0);
    }
    h = hold();
    if (h != p.hold_shown) {
        p.hold_shown = h;
        lv_label_set_text(p.resume_text, h ? tr(STR_SCAN_OFF) : tr(STR_SCAN_ON));
    }
}

void scan_ui_closed(void)
{
    tone_stop();
    if (p.scanner)
        scanner_ui_closed();
    p.scanner = 0;
    p.root = 0;
}
