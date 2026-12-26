/* The shared LOG confirm card: see kit_qso.h. */
#define LOG_TAG "app"
#include "kit_qso.h"
#include "kit_launch.h"
#include "kit_radio.h"
#include "entry.h"
#include "popup.h"
#include "theme.h"
#include "lang.h"
#include "lib.h"
#include "lvgl.h"
#include "radio.h"

#define WATCH_MS 20                     /* a transmission seen this soon: before a finger gets to STOP */

static struct {
    char call[24], mode[12], submode[16], rs[12], rr[12];
    int popup;                          /* the card's or the call entry's (ui_popup_id) */
    lv_timer_t *watch;                  /* runs only while that one is open */
} d;
static int (*busy_fn)(void);

/* on the air, or about to be: a stop key may be needed */
static int sending(void)
{
    return radio_tx.on || (busy_fn && busy_fn());
}

void kit_qso_set_busy(int (*sending)(void))
{
    busy_fn = sending;
}

static void copy(char *dst, int cap, const char *s)
{
    int i = 0;

    if (s)
        for (; s[i] && i < cap - 1; i++)
            dst[i] = s[i];
    dst[i] = 0;
}

/* a short-lived note over everything (own, not kit_page's kit_note, which an
 * own-screen app does not link); an LVGL one-shot timer removes it */
static void note_gone(lv_timer_t *t)
{
    lv_obj_t *box = lv_timer_get_user_data(t);

    if (box)
        lv_obj_delete(box);
}

static void qso_note(const char *text)
{
    lv_obj_t *box;
    lv_timer_t *t;
    int w = lv_text_get_width(text, (uint32_t)strlen(text), &ui_font_bold_16, 0) + 24;

    box = ui_box(lv_layer_top(), 0, 0, w < 240 ? 240 : w > LV_HOR_RES - 8 ? LV_HOR_RES - 8 : w, 44);
    ui_panel_style(box, 8, UI_PANEL, UI_PANEL_HI, UI_CYAN);
    lv_obj_center(ui_text(box, &ui_font_bold_16, UI_FG, text));
    lv_obj_align(box, LV_ALIGN_BOTTOM_MID, 0, -46);
    t = lv_timer_create(note_gone, 2500, box);
    lv_timer_set_repeat_count(t, 1);
}

/* LOG shut because of a transmission: what was in it is not kept */
static void not_now(void)
{
    d.call[0] = 0;
    qso_note(tr_id(STR_QSO_BUSY));
}

/* A transmission starting under the open card or entry: that one popup shut,
 * so that the page's STOP is in reach. The timer ends with the popup. */
static void log_watch(lv_timer_t *t)
{
    int open = ui_popup_has(d.popup);

    if (open && !sending())
        return;
    d.watch = 0;
    lv_timer_delete(t);
    if (open) {
        ui_popup_close_id(d.popup);
        not_now();
    }
}

/* the popup just opened is LOG's: watched from now */
static void watch(void)
{
    d.popup = ui_popup_id();
    if (!d.watch)
        d.watch = lv_timer_create(log_watch, WATCH_MS, 0);
}

static void on_save(lv_event_t *e)
{
    char note[48];
    int r;

    (void)e;
    if (sending()) {                    /* in the moment before log_watch shuts it */
        ui_popup_close_id(d.popup);
        not_now();
        return;
    }
    /* kit_out_qso stamps the press time and never keys the radio */
    r = kit_out_qso(d.call, "", d.mode, d.submode[0] ? d.submode : 0,
                    d.rs[0] ? d.rs : 0, d.rr[0] ? d.rr : 0);
    ui_popup_close();
    if (r == 0)
        format(note, sizeof note, tr_id(STR_QSO_LOGGED_N), kit_log_count());
    else if (kit_log_full())
        copy(note, sizeof note, tr_id(STR_QSO_FULL));
    else
        copy(note, sizeof note, tr_id(STR_QSO_NOTLOGGED));
    qso_note(note);
}

static void open_card(void)
{
    lv_obj_t *card, *save, *l;
    struct kit_rx rx;
    char line[48];

    kit_rx_get(0, &rx);
    card = ui_popup_open(90, 70, 300, 132, tr_id(STR_QSO_TITLE), 0);
    watch();
    l = ui_text(card, &ui_font_bold_16, UI_FG, "");
    format(line, sizeof line, "%s  %s", tr_id(STR_QSO_CALL), d.call);
    lv_label_set_text(l, line);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 12, 36);
    l = ui_text(card, &ui_font_semi_14, UI_CYAN, "");
    if (rx.hz)
        format(line, sizeof line, "%s  %lu.%03lu MHz", d.mode,
               (unsigned long)(rx.hz / 1000000), (unsigned long)(rx.hz / 1000 % 1000));
    else
        format(line, sizeof line, "%s", d.mode);
    lv_label_set_text(l, line);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 12, 62);
    /* SAVE at the bottom left, clear of the popup's return key (BACK, bottom right) */
    save = ui_box(card, 0, 0, 96, 40);
    lv_obj_add_flag(save, LV_OBJ_FLAG_CLICKABLE);
    ui_tile_style(save, UI_TILE_CYAN);
    lv_obj_align(save, LV_ALIGN_BOTTOM_LEFT, 12, -8);
    l = ui_text(save, &ui_font_bold_16, UI_FG, tr_id(STR_QSO_SAVE));
    lv_obj_center(l);
    lv_obj_add_event_cb(save, on_save, LV_EVENT_CLICKED, 0);
}

static void on_call(const char *text)
{
    if (!text || !text[0])
        return;                         /* no call: nothing kept, no card */
    if (sending()) {                    /* since the entry opened: no card either */
        not_now();
        return;
    }
    copy(d.call, sizeof d.call, text);
    open_card();
}

void kit_qso_log(const char *call, const char *mode, const char *submode,
                 const char *rst_sent, const char *rst_rcvd)
{
    if (sending()) {                    /* a stop key may be needed: not now */
        qso_note(tr_id(STR_QSO_BUSY));
        return;
    }
    copy(d.mode, sizeof d.mode, mode && mode[0] ? mode : "SSB");
    copy(d.submode, sizeof d.submode, submode);
    copy(d.rs, sizeof d.rs, rst_sent);
    copy(d.rr, sizeof d.rr, rst_rcvd);
    if (call && call[0]) {
        copy(d.call, sizeof d.call, call);
        open_card();
    } else {
        d.call[0] = 0;
        ui_entry_open(tr_id(STR_QSO_CALL_TITLE), UI_ENTRY_CALL, "", 16, on_call);
        ui_entry_web_enter_ok();         /* a call sends nothing on the air */
        watch();
    }
}
