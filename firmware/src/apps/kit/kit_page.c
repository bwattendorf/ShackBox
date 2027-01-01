/* A ShackBox page as an app: see kit_page.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "dials.h"
#include "dsp.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "handover.h"
#include "keys.h"
#include "kit_guard.h"
#include "kit_launch.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "timeset.h"
#include "kit_status.h"
#include "lang.h"
#include "lang_card.h"
#include "popup.h"
#include "level_box.h"
#include "radio.h"
#include "remote.h"
#include "rx_clock.h"
#include "kit_clock.h"
#include "settings.h"
#include "status_bar.h"
#include "theme.h"
#include "theme_card.h"
#include "tx_guard.h"
#include "tz_clock.h"
#include "../../app/menu_nav.h"          /* P_WLAN */

#define NOTE_MS   1500                  /* as menu_ui.c's */
#define STATUS_MS 100

static struct {
    lv_obj_t *status, *root, *note, *wait;
    TickType_t note_at, status_at;
    int open, ever;
    int on_setup;                       /* started on the page's settings, and they are still shown */
    int counts;                         /* MAIN's, towards a detent */
    int back_was;                       /* kit_page_wlan_set: the page the way back had, + 1; 0 not asked */
} u;
static struct rx_clock utc;             /* the status bar's clock, the gui task's */
static volatile int card_done;          /* the settings, the theme and the language read */
static uint32_t start_utc;
static uint32_t gps_ms;                 /* when utc was last the GPS's ... */
static int gps_heard;                   /* ... if it ever was */
static struct { int64_t off; int src; } told;   /* utc for kit_clock(), any task's: in a critical section */

/* ------------------------------------------------------------ the notes */

void kit_note_in(const char *t, uint32_t colour)
{
    int w;

    if (u.note)
        lv_obj_delete(u.note);
    /* as wide as its text needs, the screen's width at most */
    w = lv_text_get_width(t, (uint32_t)strlen(t), &ui_font_bold_16, 0) + 24;
    u.note = ui_box(lv_layer_top(), 0, 0, w < 280 ? 280 : w > LV_HOR_RES - 8 ? LV_HOR_RES - 8 : w, 44);
    ui_panel_style(u.note, 8, UI_PANEL, UI_PANEL_HI, colour);
    lv_obj_center(ui_text(u.note, &ui_font_bold_16, UI_FG, t));
    lv_obj_align(u.note, LV_ALIGN_BOTTOM_MID, 0, -46);
    u.note_at = xTaskGetTickCount();
}

void kit_note(const char *t)
{
    kit_note_in(t, UI_CYAN);
}

/* ------------------------------------------------------- the status bar */

static int local_minutes(uint32_t now)
{
    uint64_t ms;
    int m;

    m = rx_clock_ms(&utc, &gps, now, &ms);      /* ten times a second (status) */
    if (m == RX_T_GPS) {
        gps_ms = now;
        gps_heard = 1;
    }
    taskENTER_CRITICAL();
    told.off = (int64_t)ms - (int64_t)now;
    told.src = m;
    taskEXIT_CRITICAL();
    if (m == RX_T_NONE)
        return -1;
    m = (int)(ms / 60000u % 1440u);
    return ((m + tz_clock_offset_q() * 15) % 1440 + 1440) % 1440;
}

_Static_assert(KIT_CLOCK_SHACKBOX == RX_T_SHACKBOX && KIT_CLOCK_GPS == RX_T_GPS && KIT_CLOCK_HELD == RX_T_HELD, "one list");

int kit_clock(uint64_t *utc_ms)
{
    int64_t off;
    int src;

    taskENTER_CRITICAL();
    off = told.off;
    src = told.src;
    taskEXIT_CRITICAL();
    *utc_ms = src == RX_T_NONE ? 0 : (uint64_t)(off + (int64_t)((uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS));
    return src;                         /* RX_T_* and KIT_CLOCK_* are the same four */
}

/* as radio_ui.c's; the battery from the charger (app_kit polls it once a
 * second) and the Wi-Fi from the module (kit_status.c); Bluetooth is not
 * an app's to know (nothing pairs here): not shown rather than guessed */
static void status(void)
{
    struct ui_status s = {
        .tx = radio_tx.on != 0,
        .fpga_test = radio_fpga_ours != 0 && tx_guard_test_fpga_state() != TXG_FPGA_RELEASE,
        .fpga_tx_refused = radio_fpga_ours != 0 && tx_guard_test_fpga_state() == TXG_FPGA_REFUSED,
        .tx_ok = radio_tx_possible(),
        .minutes = local_minutes((uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS),
        .gps = !gps.on ? UI_GPS_OFF : gps.fix ? UI_GPS_FIX : UI_GPS_NO_FIX,
        .phones = radio_phones() != 0,
        .sd = ic705_dir ? remote_busy() ? UI_SD_BUSY : UI_SD_OK
                        : card_result > 0 || card_result == E_NOCARD ? UI_SD_NONE : UI_SD_ERROR,
    };

    kit_status_battery(&s);
    kit_status_net(&s);
    ui_status_bar_set(u.status, &s);
}

/* ------------------------------------------- MAIN and the usual frequencies */

#define TUNE_W  112                     /* a frequency's key in the list */
#define TUNE_H  42

static struct {
    lv_obj_t *list;                     /* while open; the page's root holds it */
    struct kit_spin spin;
    uint32_t was_hz, went_hz;           /* where the page found the radio, and took it; 0 not moved */
    int was_mode, went_mode;
    int mine;                           /* the operator has tuned, or sent: the radio stays there */
} tn;

/* 1 if it went; never while transmitting */
static int tune_to(uint32_t hz, int mode)
{
    if (radio_tx.on) {
        kit_note(tr(STR_KTUNE_NOT_IN_TX));
        return 0;
    }
    return !kit_rx_tune(KIT_RX_MAIN, hz, mode);
}

static void tune_close(void)
{
    if (tn.list)
        lv_obj_delete_async(tn.list);
    tn.list = 0;
}

static void on_tune_close(lv_event_t *e)
{
    (void)e;
    tune_close();
}

static void on_tune_spot(lv_event_t *e)
{
    const struct kit_spot *s = lv_event_get_user_data(e);

    if (tune_to(s->hz, s->mode))
        tn.mine = 1;
    tune_close();
}

static void on_tune_list(lv_event_t *e)
{
    const struct kit_tune *t = app_def.page->tune;
    struct kit_rx r;
    lv_obj_t *k;

    (void)e;
    if (tn.list) {
        tune_close();
        return;
    }
    kit_rx_get(KIT_RX_MAIN, &r);
    tn.list = ui_box(u.root, 2, KIT_PAGE_BAR + 2, LV_HOR_RES - 4, LV_VER_RES - KIT_PAGE_TOP - KIT_PAGE_BAR - 4);
    ui_panel_style(tn.list, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(tn.list, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_pos(ui_text(tn.list, &ui_font_semi_14, UI_DIM, tr(STR_KTUNE_USUAL)), 10, 6);
    for (int i = 0; i < t->n; i++) {
        const struct kit_spot *s = &t->spots[i];
        lv_obj_t *l;

        k = ui_box(tn.list, 8 + i % 4 * (TUNE_W + 4), 30 + i / 4 * (TUNE_H + 5), TUNE_W, TUNE_H);
        ui_tile_style(k, r.hz == s->hz ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, on_tune_spot, LV_EVENT_CLICKED, (void *)s);
        l = ui_text(k, &ui_font_semi_12, UI_DIM, "");
        lv_label_set_text_fmt(l, "%d m  %s", kit_tune_band(s->hz), kit_mode_name(s->mode));
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 2);
        l = ui_text(k, &ui_font_bold_16, UI_FG, "");
        lv_label_set_text_fmt(l, "%d.%03d.%02d", (int)(s->hz / 1000000), (int)(s->hz / 1000 % 1000), (int)(s->hz % 1000 / 10));
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    lv_obj_set_pos(ui_text(tn.list, &ui_font_semi_12, UI_DIM, tr(STR_KTUNE_CUSTOM)), 10, 30 + 3 * (TUNE_H + 5) + 8);
    k = ui_box(tn.list, LV_HOR_RES - 4 - 84, 30 + 3 * (TUNE_H + 5) + 2, 76, 34);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_tune_close, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
}

/* the page built: to the mode's usual frequency on this band */
static void tune_open(void)
{
    const struct kit_tune *t = app_def.page->tune;
    struct kit_rx r;
    uint32_t hz;
    int mode;

    memset(&tn, 0, sizeof tn);
    if (!t || !t->n)
        return;
    {                                   /* the frequency, drawn there by the page, looks and is a key */
        lv_obj_t *k = ui_box(u.root, 3, 1, 132, KIT_PAGE_BAR - 2);

        lv_obj_set_style_border_width(k, 1, 0);
        lv_obj_set_style_border_color(k, ui_c(UI_EDGE), 0);
        lv_obj_set_style_radius(k, 4, 0);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(k, 3);
        lv_obj_add_event_cb(k, on_tune_list, LV_EVENT_CLICKED, 0);
    }
    if (kit_rx_get(KIT_RX_MAIN, &r) || !r.up || radio_tx.on || !kit_tune_open(t, r.hz, r.mode, &hz, &mode) ||
        !tune_to(hz, mode))
        return;
    tn.was_hz = r.hz;
    tn.was_mode = r.mode;
    tn.went_hz = hz;
    tn.went_mode = mode;
    if (hz != r.hz)
        kit_note(tr(STR_KTUNE_WENT));
}

/* the page closed: the radio back where it was, unless the operator has
 * tuned or sent from here */
static void tune_closed(void)
{
    struct kit_rx r;

    tn.list = 0;                        /* gone with the root */
    if (tn.was_hz && !tn.mine && !radio_tx.on && !kit_rx_get(KIT_RX_MAIN, &r) && r.hz == tn.went_hz && r.mode == tn.went_mode)
        kit_rx_tune(KIT_RX_MAIN, tn.was_hz, tn.was_mode);
    tn.was_hz = 0;
}

static void tune_turn(int steps)
{
    struct kit_rx r;
    int32_t by = kit_tune_turn(&tn.spin, steps, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS), app_def.page->tune->step);

    if (kit_rx_get(KIT_RX_MAIN, &r) || !r.up || (by < 0 && r.hz < (uint32_t)-by))
        return;
    if (tune_to(r.hz + (uint32_t)by, KIT_MODE_KEEP))    /* refused off the bands: stays */
        tn.mine = 1;
}

/* ------------------------------------------------------------- the page */

static void on_exit(void)
{
    kit_page_close();
    app_kit_exit();
}

/* 1: ShackBox started the app on its settings (kit_page.h) */
static int asked_setup(void)
{
    const char *v = kit_launch_arg("view");

    return v && !strcmp(v, "setup");
}

static void build(void)
{
    const struct kit_page *p = app_def.page;
    lv_obj_t *bar;

    if (u.wait)
        lv_obj_delete(u.wait);
    u.wait = 0;
    if (!u.status) {
        ui_screen_style(lv_screen_active());
        u.status = ui_status_bar_create(lv_screen_active());
        status();
    }
    u.root = ui_box(lv_layer_top(), 0, KIT_PAGE_TOP, LV_HOR_RES, LV_VER_RES - KIT_PAGE_TOP);
    lv_obj_set_style_bg_opa(u.root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u.root, ui_c(UI_BG0), 0);
    lv_obj_add_flag(u.root, LV_OBJ_FLAG_CLICKABLE);     /* touches stop here */
    bar = ui_box(u.root, 0, 0, LV_HOR_RES, KIT_PAGE_BAR);
    ui_panel_style(bar, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_align(ui_text(bar, &ui_font_bold_16, UI_FG, p->title ? lang_str(p->title) : app_def.name), LV_ALIGN_CENTER, 0, 0);
    u.open = u.ever = 1;
    p->build(u.root, KIT_PAGE_BAR, on_exit);
    tune_open();
    u.on_setup = 0;
    if (p->setup && asked_setup()) {    /* SET > App Settings: on its settings */
        p->setup();
        u.on_setup = p->in_setup && p->in_setup();
    }
}

void kit_page_close(void)
{
    if (!u.open)
        return;
    u.open = 0;
    lv_obj_delete(u.root);              /* as menu_ui.c: the root, then the page told */
    u.root = 0;
    if (app_def.page->closed)
        app_def.page->closed();
    tune_closed();
}

void kit_page_wlan_set(void)
{
    int was = handover_set_page(HANDOVER, P_WLAN);

    if (was >= 0 && !u.back_was)
        u.back_was = was + 1;
    on_exit();
}

int kit_page_open(void)
{
    return u.open;
}

/* -------------------------------------------------------- the app kit's */

/* the page's clock as a real UTC for the launch block: a contact logged on a
 * page app then carries the exact press time, not now - age (kit_launch.h) */
static int page_utc(uint32_t *date, uint32_t *time)
{
    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    uint64_t ms;
    struct timeset_tm tm;

    if (rx_clock_ms(&utc, &gps, now, &ms) == RX_T_NONE || !ms)
        return 0;                       /* no time known: the age mechanism stamps it */
    timeset_civil((uint32_t)(ms / 1000), &tm);
    *date = (uint32_t)(tm.year * 10000 + tm.month * 100 + tm.day);
    *time = (uint32_t)(tm.hh * 10000 + tm.mm * 100 + tm.ss);
    return 1;
}

enum kit_date_src kit_date(struct kit_date *out)
{
    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    uint64_t ms = 0;
    struct timeset_tm tm;
    enum kit_date_src src = kit_date_good(rx_clock_ms(&utc, &gps, now, &ms), gps_heard ? now - gps_ms : UINT32_MAX);

    memset(out, 0, sizeof *out);
    if (!ms)
        return KIT_DATE_NONE;
    timeset_civil((uint32_t)(ms / 1000), &tm);
    out->y = (uint16_t)tm.year;
    out->m = (uint8_t)tm.month;
    out->d = (uint8_t)tm.day;
    return src;
}

static int logsend_mark(struct settings *s, void *arg)
{
    uint8_t to = (uint8_t)*(int *)arg;

    if (s->logsend_set == to)
        return 0;
    s->logsend_set = to;
    return 1;
}

void kit_logsend_set(int tag)
{
    settings_update(logsend_mark, &tag);
}

uint32_t kit_utc(void)
{
    uint64_t ms = 0;

    rx_clock_ms(&utc, &gps, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS), &ms);
    return (uint32_t)(ms / 1000);
}

static void start(void)
{
    struct handover h;

    if (handover_peek(HANDOVER, &h))
        start_utc = h.utc;
    rx_clock_start(&utc, start_utc, 0);
    kit_launch_set_utc_src(page_utc);   /* page-app contacts carry the press time */
    gps_init();
}

/* the remote task, the settings read */
static void card(void)
{
    struct settings s;

    settings_get(&s);
    gps_set_on(!s.gps_off);             /* as ShackBox keeps it (SET > GPS) */
    lang_card_load_if(lang_card_chosen(s.lang_card));
    theme_card_start(&s);
    card_done = 1;
}

static void card_turn(void)
{
    theme_card_poll();
}

static void first(lv_obj_t *scr)
{
    u.wait = ui_text(scr, &ui_font_bold_18, UI_DIM, app_def.name);
    lv_obj_center(u.wait);
}

static void pass(void)
{
    TickType_t now = xTaskGetTickCount();

    if (!u.open) {
        if (app_kit_exiting())
            return;                     /* on the way back; not possible: built again below */
        if (!u.ever && (!card_done || !app_kit_radio_up()) && now < pdMS_TO_TICKS(KIT_PAGE_WAIT_MS))
            return;
        theme_card_take();              /* ShackBox's theme, before anything is drawn in it */
        if (u.ever)
            kit_note_in("BOOT.BIN could not be loaded", UI_RED);
        if (u.back_was)                 /* stayed: EXIT goes where it went before */
            handover_set_page(HANDOVER, u.back_was - 1);
        u.back_was = 0;
        build();
    }
    if (u.note && now - u.note_at > pdMS_TO_TICKS(NOTE_MS)) {
        lv_obj_delete(u.note);
        u.note = 0;
    }
    if (now - u.status_at >= pdMS_TO_TICKS(STATUS_MS)) {
        u.status_at = now;
        status();
    }
    if (radio_tx.on)
        tn.mine = 1;
    if (u.on_setup && !app_def.page->in_setup()) {
        u.on_setup = 0;                 /* its settings closed: back to the list they were opened from */
        on_exit();
        return;
    }
    if (app_def.page->update)
        app_def.page->update();
}

/* the AF/RF-SQL knob, as radio_ui.c's on every page of ShackBox: turned
 * the volume; pushed, RF GAIN and SQL in a box, a touch
 * between them, until the box goes or a second push */
enum { KNOB_RF, KNOB_SQL };
#define KNOB_AF_MS 2000
#define KNOB_RF_MS 3000
static int knob_rf_sql, knob_item;

static void knob_show(void);

static void knob_tapped(int item)
{
    knob_item = item;
    knob_show();
}

static void knob_show(void)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    if (knob_rf_sql) {
        struct ui_level_item items[2] = {
            [KNOB_RF]  = { lang_str(STR_RADIO_RF_GAIN), r.rf_gain * 100 / 255 },
            [KNOB_SQL] = { lang_str(STR_RADIO_SQL), r.sql * 100 / 255 },
        };

        ui_level_box_show(items, 2, knob_item, KNOB_RF_MS, knob_tapped);
    } else {
        struct ui_level_item item = { lang_str(STR_RADIO_AF_GAIN), r.volume * 100 / 255 };

        ui_level_box_show(&item, 1, 0, KNOB_AF_MS, 0);
    }
}

static int clamp255(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static void knob_turn(int steps)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    if (knob_rf_sql && !ui_level_box_is_open())
        knob_rf_sql = 0;                /* the box timed out: AF again */
    if (!knob_rf_sql)
        kit_rx_volume(KIT_RX_MAIN, clamp255(r.volume + steps * 4));
    else if (knob_item == KNOB_RF)
        kit_rx_rf_gain(KIT_RX_MAIN, clamp255(r.rf_gain + steps * 4));
    else
        kit_rx_sql(KIT_RX_MAIN, clamp255(r.sql + steps * 4));
    knob_show();
}

static void knob_push(void)
{
    if (knob_rf_sql && ui_level_box_is_open()) {
        ui_level_box_hide();
        knob_rf_sql = 0;
        return;
    }
    knob_rf_sql = 1;
    knob_item = KNOB_SQL;
    knob_show();
}

static void input(const struct input_event *e)
{
    const struct kit_page *p = app_def.page;

    if (!u.open)
        return;
    if (e->type == INPUT_DIAL && e->id == DIAL_AF) {
        knob_turn(e->value);
    } else if (e->type == INPUT_KEY && e->id == KEY_AF_PUSH) {
        if (e->value)
            knob_push();
    } else if (e->type == INPUT_DIAL && e->id == DIAL_MAIN) {
        u.counts += e->value;           /* a step a detent (4 counts), as menu_ui.c */
        if (u.counts / 4 && p->main_dial)
            p->main_dial(u.counts / 4);
        else if (u.counts / 4 && p->tune)
            tune_turn(u.counts / 4);
        u.counts %= 4;
    } else if (e->type == INPUT_DIAL && e->id == DIAL_MULTI) {
        if (p->multi)
            p->multi(e->value);
    } else if (e->type == INPUT_KEY && e->value) {      /* acts on the key going down */
        if (e->id == KEY_EXIT && tn.list)
            tune_close();
        else if (e->id == KEY_EXIT && !(p->back && p->back()))
            on_exit();
        else if (e->id == KEY_MENU)
            on_exit();                  /* ShackBox's MENU is ShackBox's */
        else if (e->id == KEY_MULTI_PUSH && p->push)
            p->push();
    }
}

const struct kit_shell kit_page_shell = {
    .start = start, .card = card, .card_turn = card_turn, .first = first, .pass = pass, .input = input,
};
