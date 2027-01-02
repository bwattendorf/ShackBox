/* The SSTV receive page: see sstv_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_cfg.h"
#include "heap_room.h"
#include "kit_page.h"
#include "popup.h"
#include "kit_radio.h"
#include "gen_tx_text.h"
#include "sstv_pd.h"
#include "sstv_rx.h"
#include "sstv_tx.h"
#include "sstv_ui.h"
#include "theme.h"
#include "lang.h"
#include "kit_qso.h"

#define KEYS_X     (LV_HOR_RES - 70)
#define KEY_W      64
#define PIC_X      6                    /* the picture, 320 x 256 shown 240 x 192 */
#define PIC_Y      26
#define PIC_W      240
#define PIC_H      192
#define INFO_X     256                  /* the column beside it */
#define INFO_W     148
#define STATUS_Y   224
#define LEVEL_DB10 600                  /* the bar: -60 dB empty, 0 full */
#define CONFIRM_MS 3000

static struct {
    lv_obj_t *root, *freq, *mode, *image, *empty, *state, *vis, *line, *level, *bar, *bar_fill;
    lv_obj_t *name, *note, *status, *save_text, *auto_text, *view_text, *send_text;
    void (*exit)(void);
    lv_image_dsc_t dsc;
    const uint8_t *px;                  /* the picture shown, 0 none yet */
    struct sstv_status s;
    uint32_t seq, hz_shown;
    int mode_shown, fill_shown;
    int viewing, sel;                   /* the saved pictures shown; which (0 the newest) */
    TickType_t drop_at;                 /* VIEW pressed once on an unsaved picture */
    /* SEND (sstv_tx.h): pressed once, the mode picked by MULTI; pressed
       again, the picture sent; while sending, STOP */
    int picking, choice, send_shown;
    TickType_t sent_at;
} v;

/* the main receiver as it is now */
static struct kit_rx rx_now(void)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    return r;
}

static void set_text(lv_obj_t *o, const char *t)
{
    if (strcmp(lv_label_get_text(o), t))
        lv_label_set_text(o, t);
}

static void set_colour(lv_obj_t *o, uint32_t c)
{
    lv_obj_set_style_text_color(o, ui_c(c), 0);
}

static int confirming(void)
{
    return v.drop_at && xTaskGetTickCount() - v.drop_at < pdMS_TO_TICKS(CONFIRM_MS);
}

static void show_file(int i)
{
    struct sstv_file f;

    if (sstv_rx_list(i, &f))
        return;
    v.sel = i;
    sstv_rx_ask(SSTV_J_VIEW, f.name);
}

static void leave_view(void)
{
    v.viewing = 0;
    sstv_rx_clear();                    /* the file off; receiving from a blank picture */
}

static void on_save(lv_event_t *e)
{
    (void)e;
    if (!v.s.open)
        kit_note(tr(STR_SSTV_SSTV_NO_CARD));
    else if (!v.s.has)
        kit_note(tr(STR_SSTV_SSTV_NOTHING_TO_SAVE));
    else if (v.s.saved)
        kit_note(tr(STR_SSTV_SSTV_SAVED_ALREADY));
    else
        sstv_rx_ask(SSTV_J_SAVE, 0);
}

/* AUTO SAVE: kept in the settings file (app/dig_cfg.h, byte 668) */
static void on_auto(lv_event_t *e)
{
    struct dig_cfg d;

    (void)e;
    sstv_rx_auto(!sstv_rx_auto_on());
    dig_cfg_load(&d);
    d.sstv.autosave = !!sstv_rx_auto_on();
    dig_cfg_store(&d);
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    if (v.viewing)
        leave_view();
    else
        sstv_rx_clear();
}

static void on_view(lv_event_t *e)
{
    (void)e;
    if (v.viewing) {
        leave_view();
        return;
    }
    if (v.s.state == SSTV_S_RX) {
        kit_note(tr(STR_SSTV_SSTV_A_PICTURE_IS));
        return;
    }
    if (!v.s.open) {
        kit_note(tr(STR_SSTV_SSTV_NO_CARD));
        return;
    }
    if (!v.s.n) {
        kit_note(v.s.looked ? tr(STR_SSTV_SSTV_NO_PICTURES_SAVED) : tr(STR_SSTV_SSTV_READING_THE_CARD));
        sstv_rx_ask(SSTV_J_LOOK, 0);
        return;
    }
    if (v.s.has && !v.s.saved && !confirming()) {
        v.drop_at = xTaskGetTickCount() | 1;    /* asked again: the status line says why */
        return;
    }
    v.drop_at = 0;
    v.viewing = 1;
    show_file(0);
}

/* a touch on the picture: the next older saved one, when viewing */
static void on_picture(lv_event_t *e)
{
    (void)e;
    if (v.viewing)
        show_file(v.sel + 1 < v.s.n ? v.sel + 1 : 0);
    else
        kit_note(tr(STR_SSTV_VIEW_THE_SAVED_PICTURES));
}

/* SEND: pick the mode, then send; while sending, stop */
static void on_send(lv_event_t *e)
{
    int why;

    (void)e;
    if (sstv_tx_on_air()) {
        sstv_tx_stop();
        return;
    }
    if (sstv_tx_locked()) {
        kit_note(tr(STR_SSTV_TX_LOCKED));
        return;
    }
    if (!v.picking) {
        if (!v.s.has || v.s.state == SSTV_S_RX) {
            kit_note(tr(STR_SSTV_TX_NO_PICTURE));
            return;
        }
        if (!sstv_tx_mode_ok(rx_now().mode)) {     /* receive in LSB/FM, send USB only: said before picking (#109 A8) */
            kit_note(tr(STR_SSTV_TX_USB_ONLY));
            return;
        }
        v.picking = 1;
        v.choice = sstv_tx_choice();
        return;
    }
    v.picking = 0;
    why = sstv_tx_send(v.choice, rx_now().hz, rx_now().mode);
    if (why == TXG_OK) {
        v.sent_at = xTaskGetTickCount();
        return;
    }
    kit_note(why == SSTV_TX_NO_PICTURE ? tr(STR_SSTV_TX_NO_PICTURE) : why == TXG_NO_MODE ? tr(STR_SSTV_TX_USB_ONLY)
                 : why == TXG_LOCKED ? tr(STR_SSTV_TX_LOCKED) : gen_tx_why_tr(why));
}

/* what became of a picture sent */
static void sent(void)
{
    int r;

    if (!sstv_tx_poll(&r))
        return;
    kit_note(r == GEN_TX_DONE ? tr(STR_SSTV_TX_SENT) : r == GEN_TX_REFUSED ? tr(STR_SSTV_TX_REFUSED)
                 : r == GEN_TX_CUT ? tr(STR_SSTV_TX_CUT) : tr(STR_SSTV_TX_STOPPED));
}

/* the SEND key's words: locked, SEND, SEND again, STOP */
static void send_key(void)
{
    int k = sstv_tx_on_air() ? 3 : v.picking ? 2 : sstv_tx_locked() ? 0 : 1;

    if (k == v.send_shown)
        return;
    v.send_shown = k;
    lv_obj_set_style_text_font(v.send_text, k == 1 || k == 3 ? &ui_font_bold_16 : &ui_font_semi_12, 0);
    set_colour(v.send_text, k == 0 ? UI_FAINT : k == 3 ? UI_RED : k == 2 ? UI_AMBER : UI_FG);
    set_text(v.send_text, k == 0 ? tr(STR_SSTV_TX_LOCKED_BENCH_FIRST) : k == 1 ? tr(STR_SSTV_SEND)
                          : k == 2 ? tr(STR_SSTV_SEND_NOW) : tr(STR_SSTV_STOP));
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (v.exit)
        v.exit();
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(v.root, KEYS_X, y, KEY_W, h);

    ui_tile_style(k, cb ? UI_TILE_NORMAL : UI_TILE_OFF);
    if (cb) {
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    }
    return k;
}

static lv_obj_t *text_at(const lv_font_t *font, uint32_t colour, int x, int y)
{
    lv_obj_t *l = ui_text(v.root, font, colour, "");

    lv_obj_set_pos(l, x, y);
    return l;
}

/* LOG: SSTV is a picture mode with no decoded callsign, so its LOG opens the
 * confirm card's call entry; keys nothing (SEND is the transmit key). */
static void on_log(lv_event_t *e)
{
    (void)e;
    kit_qso_log("", "SSTV", "", "59", "59");
}

void sstv_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k, *l, *frame;
    struct dig_cfg d;

    (void)top;
    dig_cfg_load(&d);
    if (d.sstv.autosave >= 0)
        sstv_rx_auto(d.sstv.autosave);  /* AUTO SAVE as last saved; else as the receiver has it */
    lv_image_cache_drop(&v.dsc);
    memset(&v, 0, sizeof v);
    v.root = root;
    v.exit = exit;
    v.mode_shown = v.fill_shown = -1;
    v.seq = 0xFFFFFFFFu;
    /* the frequency on the title's line, left of the page's name (as CW's) */
    v.freq = text_at(&ui_font_bold_16, UI_FG, 8, 2);
    v.mode = text_at(&ui_font_bold_16, UI_GREEN, 92, 2);
    frame = ui_box(root, PIC_X - 2, PIC_Y - 2, PIC_W + 4, PIC_H + 4);
    ui_panel_style(frame, 0, UI_PANEL, UI_PANEL, UI_EDGE);
    v.empty = ui_text(frame, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_width(v.empty, PIC_W - 16);    /* a long note wraps inside the frame */
    lv_label_set_long_mode(v.empty, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(v.empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(v.empty);
    v.image = lv_image_create(root);
    lv_obj_set_pos(v.image, PIC_X, PIC_Y);
    lv_obj_add_flag(v.image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(v.image, on_picture, LV_EVENT_CLICKED, 0);
    v.state = text_at(&ui_font_bold_18, UI_DIM, INFO_X, 24);
    v.vis = text_at(&ui_font_semi_14, UI_FG, INFO_X, 48);
    v.line = text_at(&ui_font_semi_14, UI_FG, INFO_X, 66);
    v.level = text_at(&ui_font_semi_14, UI_FG, INFO_X, 84);
    v.bar = ui_box(root, INFO_X, 103, INFO_W, 8);
    lv_obj_set_style_bg_opa(v.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(v.bar, ui_c(UI_EDGE_DIM), 0);
    lv_obj_set_style_radius(v.bar, 2, 0);
    v.bar_fill = ui_box(v.bar, 0, 0, 0, 8);
    lv_obj_set_style_bg_opa(v.bar_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(v.bar_fill, ui_c(UI_GREEN), 0);
    lv_obj_set_style_radius(v.bar_fill, 2, 0);
    v.name = text_at(&ui_font_semi_14, UI_CYAN, INFO_X, 116);
    v.note = text_at(&ui_font_semi_12, UI_DIM, INFO_X, 136);
    lv_label_set_long_mode(v.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(v.note, INFO_W);
    l = text_at(&ui_font_semi_12, UI_AMBER, INFO_X, 158);     /* four lines, over the status line */
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, INFO_W);
    lv_label_set_text(l, tr(STR_SSTV_MARTIN_SCOTTIE_ROBOT_36));
    v.status = text_at(&ui_font_semi_12, UI_DIM, 8, STATUS_Y);
    lv_label_set_long_mode(v.status, LV_LABEL_LONG_DOT);
    lv_obj_set_width(v.status, KEYS_X - 12);

    k = key(24, 32, on_save);
    v.save_text = ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_SSTV_SAVE));
    lv_obj_center(v.save_text);
    k = key(60, 36, on_auto);
    l = ui_text(k, &ui_font_semi_12, UI_DIM, tr(STR_SSTV_AUTO_SAVE));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 1);
    v.auto_text = ui_text(k, &ui_font_bold_16, UI_FG, "");
    lv_obj_align(v.auto_text, LV_ALIGN_BOTTOM_MID, 0, -1);
    k = key(100, 30, on_clear);
    lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_SSTV_CLEAR)));
    k = key(134, 32, on_view);
    v.view_text = ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_SSTV_VIEW));
    lv_obj_center(v.view_text);
    k = key(172, 32, on_send);          /* SEND (locked until the bench check: it says so) */
    v.send_text = ui_text(k, &ui_font_semi_12, UI_FAINT, "");
    lv_obj_set_style_text_align(v.send_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(v.send_text);
    v.send_shown = -1;
    ui_return_icon(key(208, UI_POPUP_RETURN_H, on_return));
    /* LOG on the title bar's right, clear of the SAVE/SEND keys below */
    k = ui_box(root, LV_HOR_RES - 58, 1, 54, KIT_PAGE_BAR - 2);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_log, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_QSO_LOG)));
    kit_qso_set_busy(sstv_tx_on_air);   /* never over the stop key, also before it is on the air */

    sstv_rx_on(1);                      /* the task the first time; decoding while open */
    sstv_rx_ask(SSTV_J_LOOK, 0);
}

/* the picture's buffer, once the task has it: shown whole, scaled down to
 * 240 x 192 as it is drawn (no second copy). The scale is set itself:
 * LV_IMAGE_ALIGN_STRETCH works it out from the object's size when the
 * alignment is set, and not again when the size changes (LVGL 9.2), so
 * the picture was drawn 1:1 and cut to the box. */
static void picture(void)
{
    const uint8_t *px = sstv_rx_pixels();

    if (px && !v.px) {
        struct sstv_fit f;

        sstv_fit_box(SSTV_W, SSTV_H, PIC_W, PIC_H, &f);
        v.px = px;
        lv_image_cache_drop(&v.dsc);
        memset(&v.dsc, 0, sizeof v.dsc);
        v.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        v.dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        v.dsc.header.w = SSTV_W;
        v.dsc.header.h = SSTV_H;
        v.dsc.header.stride = SSTV_W * 2;
        v.dsc.data_size = SSTV_W * SSTV_H * 2;
        v.dsc.data = px + SSTV_BMP_OFF;
        lv_image_set_src(v.image, &v.dsc);
        lv_image_set_inner_align(v.image, LV_IMAGE_ALIGN_TOP_LEFT);
        lv_image_set_pivot(v.image, 0, 0);
        lv_image_set_scale(v.image, (uint32_t)f.scale);
        lv_image_set_antialias(v.image, false);
        lv_obj_set_size(v.image, f.w, f.h);
        set_text(v.empty, "");
    }
    if (!v.px)
        set_text(v.empty, v.s.no_mem ? HEAP_NO_ROOM : "");
    if (v.px && v.s.seq != v.seq) {
        v.seq = v.s.seq;
        lv_obj_invalidate(v.image);
    }
}

static void title(void)
{
    uint32_t hz = rx_now().hz;
    char t[32];

    if (hz != v.hz_shown) {
        v.hz_shown = hz;
        lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
        lv_label_set_text(v.freq, t);
    }
    if (rx_now().mode != v.mode_shown) {
        v.mode_shown = rx_now().mode;
        lv_label_set_text(v.mode, rx_now().mode <= KIT_WFM ? kit_mode_name(rx_now().mode) : "");
    }
}

/* the status line's first say: the radio in a mode the page cannot use,
 * or the squelch closed; 0 neither */
static const char *radio_problem(void)
{
    int m = rx_now().mode;

    if (m != KIT_USB && m != KIT_LSB && m != KIT_FM)
        return tr(STR_SSTV_SSTV_THE_RADIO_IN);
    if (!rx_now().open)
        return tr(STR_SSTV_THE_SQUELCH_IS_CLOSED);
    return 0;
}

void sstv_ui_update(void)
{
    static const uint16_t state_name[] = { STR_SSTV_WAITING, STR_SSTV_RECEIVING, STR_SSTV_DONE, STR_SSTV_LOST, STR_SSTV_SAVED_FILE };
    const uint32_t state_colour[] = { UI_DIM, UI_GREEN, UI_CYAN, UI_AMBER, UI_CYAN };
    const char *problem;
    char t[96];
    int x, st, rows, gone;

    if (!v.root)
        return;
    sstv_rx_status(&v.s);
    if (v.viewing && v.s.state == SSTV_S_RX)
        v.viewing = 0;                  /* a picture began: it has the screen */
    if (v.viewing && v.sel >= v.s.n)
        v.sel = v.s.n ? v.s.n - 1 : 0;
    title();
    picture();
    sent();
    send_key();
    if (v.picking && (v.s.state == SSTV_S_RX || !v.s.has))
        v.picking = 0;                  /* a picture began, or it was cleared: nothing picked to send */
    st = v.s.state >= 0 && v.s.state <= SSTV_S_FILE ? v.s.state : SSTV_S_WAIT;
    gone = st == SSTV_S_RX && v.s.signal & SSTV_PD_GONE;    /* in a fade: the lines go on */
    set_text(v.state, !v.s.on ? tr(STR_SSTV_STARTING) : gone ? tr(STR_SSTV_NO_SIGNAL) : tr_id(state_name[st]));
    set_colour(v.state, gone ? UI_AMBER : state_colour[st]);
    if (*sstv_rx_mode_name(v.s.mode))
        lv_snprintf(t, sizeof t, "%s", sstv_rx_mode_name(v.s.mode));
    else
        lv_snprintf(t, sizeof t, "%s", st == SSTV_S_FILE ? "" : tr(STR_SSTV_VIS_NONE_YET));
    set_text(v.vis, t);
    rows = v.s.rows > 0 ? v.s.rows : SSTV_H;
    if (st == SSTV_S_FILE)
        t[0] = 0;
    else if (v.s.missed)
        lv_snprintf(t, sizeof t, tr(STR_SSTV_LINE_OF_LOST), v.s.line, rows, v.s.missed);
    else
        lv_snprintf(t, sizeof t, tr(STR_SSTV_LINE_OF), v.s.line, rows);
    set_text(v.line, t);
    lv_snprintf(t, sizeof t, tr(STR_SSTV_AUDIO_DB), (v.s.level10 - 5) / 10);
    set_text(v.level, t);
    x = (v.s.level10 + LEVEL_DB10) * INFO_W / LEVEL_DB10;
    x = x < 0 ? 0 : x > INFO_W ? INFO_W : x;
    if (x != v.fill_shown) {
        v.fill_shown = x;
        lv_obj_set_width(v.bar_fill, x);
    }
    if (v.s.saved)
        lv_snprintf(t, sizeof t, "%s", v.s.name);
    else
        lv_snprintf(t, sizeof t, "%s", v.s.has ? tr(STR_SSTV_NOT_SAVED) : "");
    set_text(v.name, t);
    set_colour(v.name, v.s.saved ? UI_CYAN : UI_AMBER);
    if (v.s.busy & SSTV_J_SAVE)
        lv_snprintf(t, sizeof t, tr(STR_SSTV_SAVING));
    else if (v.s.busy & SSTV_J_VIEW)
        lv_snprintf(t, sizeof t, tr(STR_SSTV_READING));
    else
        lv_snprintf(t, sizeof t, "%s", v.s.note);
    set_text(v.note, t);
    set_colour(v.note, v.s.error ? UI_RED : UI_DIM);

    set_colour(v.save_text, v.s.open && v.s.has && !v.s.saved ? UI_FG : UI_FAINT);
    set_text(v.auto_text, sstv_rx_auto_on() ? tr(STR_SSTV_ON) : tr(STR_SSTV_OFF));
    set_colour(v.auto_text, sstv_rx_auto_on() ? UI_CYAN : UI_DIM);
    set_text(v.view_text, v.viewing ? tr(STR_SSTV_LIVE) : tr(STR_SSTV_VIEW));
    set_colour(v.view_text, v.viewing || (v.s.open && v.s.n && st != SSTV_S_RX) ? UI_FG : UI_FAINT);

    problem = radio_problem();
    if (sstv_tx_on_air()) {
        const struct sstv_tx_mode *m = &sstv_tx_modes[sstv_tx_choice()];
        int left = m->seconds - (int)((xTaskGetTickCount() - v.sent_at) / pdMS_TO_TICKS(1000));

        lv_snprintf(t, sizeof t, tr(STR_SSTV_TX_SENDING), m->name, left > 0 ? left : 0);
        set_colour(v.status, UI_RED);
    } else if (v.picking) {
        lv_snprintf(t, sizeof t, tr(STR_SSTV_TX_PICK), sstv_tx_modes[v.choice].name, sstv_tx_modes[v.choice].seconds);
        set_colour(v.status, UI_AMBER);
    } else if (confirming()) {
        lv_snprintf(t, sizeof t, tr(STR_SSTV_THE_PICTURE_IS_NOT));
        set_colour(v.status, UI_AMBER);
    } else {
        v.drop_at = 0;
        set_colour(v.status, problem && !v.viewing ? UI_AMBER : UI_DIM);
        if (v.viewing)
            lv_snprintf(t, sizeof t, tr(STR_SSTV_SAVED_PICTURE_OF_MULTI), v.sel + 1,
                         v.s.n);
        else if (problem)
            lv_snprintf(t, sizeof t, "%s", problem);
        else if (!v.s.on)
            lv_snprintf(t, sizeof t, tr(STR_SSTV_STARTING_THE_DECODER));
        else if (st == SSTV_S_RX && v.s.seconds)
            lv_snprintf(t, sizeof t, gone ? tr(STR_SSTV_FADED_GOES_ON)
                            : v.s.signal & SSTV_PD_JOINED ? tr(STR_SSTV_JOINED_S_LEFT)
                            : v.s.signal & SSTV_PD_RESUMED ? tr(STR_SSTV_RESUMED_S_LEFT)
                            : tr(STR_SSTV_RECEIVING_ABOUT_S_LEFT), v.s.seconds * (rows - v.s.line) / rows);
        else if (st == SSTV_S_LOST)
            lv_snprintf(t, sizeof t, tr(STR_SSTV_THE_SIGNAL_S_SYNC));
        else if (st == SSTV_S_DONE)
            lv_snprintf(t, sizeof t, v.s.signal & SSTV_PD_JOINED ? tr(STR_SSTV_DONE_JOINED)
                            : v.s.signal & SSTV_PD_RESUMED ? tr(STR_SSTV_DONE_RESUMED)
                            : tr(STR_SSTV_PICTURE_DONE_LISTENING_FOR));
        else
            lv_snprintf(t, sizeof t, tr(STR_SSTV_LISTENING_FOR_A_VIS));
    }
    set_text(v.status, t);
}

void sstv_ui_dial(int steps)
{
    int i;

    if (v.root && v.picking) {          /* SEND pressed once: the mode */
        v.choice = ((v.choice + steps) % SSTV_TX_MODES + SSTV_TX_MODES) % SSTV_TX_MODES;
        return;
    }
    if (!v.root || !v.viewing || !v.s.n)
        return;                         /* receiving: no slant or tuning knob in the decoder */
    i = v.sel + steps;
    i = i < 0 ? 0 : i >= v.s.n ? v.s.n - 1 : i;
    if (i != v.sel)
        show_file(i);
}

int sstv_ui_back(void)
{
    if (v.root && v.picking) {
        v.picking = 0;                  /* nothing sent */
        return 1;
    }
    if (!v.root || !v.viewing)
        return 0;
    leave_view();
    return 1;
}

void sstv_ui_closed(void)
{
    sstv_tx_stop();                     /* no sending with the page gone */
    v.picking = 0;
    v.root = 0;
    v.px = 0;
    lv_image_cache_drop(&v.dsc);
    sstv_rx_on(0);
}
