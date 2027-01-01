/* The CW and RTTY pages' common parts: see dig_ui.h */
#include <string.h>
#include "audio_spec.h"
#include "dig_rx.h"
#include "dig_text.h"
#include "dig_tune.h"
#include "dig_ui.h"
#include "kit_radio.h"
#include "page_mem.h"
#include "popup.h"
#include "theme.h"
#include "lang.h"

#define WF_MS     100                   /* a row this often */
#define INFO_Y    54                    /* under @top: the info line, */
#define TEXT_Y    74                    /* the text, */
#define TEXT_H    134
#define STATUS_Y  211                   /* the status line */
#define TEXT_X    6
#define TEXT_W    (DIG_UI_KEYS_X - 2 * TEXT_X)
#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

#define WF_BYTES  (DIG_UI_WF_H * DIG_UI_WF_W * sizeof(uint16_t))

/* one page open at a time: the pixels, from the heap while it is open
 * (page_mem.h); 0 closed, or refused */
static uint16_t *wf_px;
static uint16_t palette[256];
static char text[DIG_TEXT_N + 1];

/* dark blue, blue, cyan, yellow, white: as FT8's */
static void make_palette(void)
{
    static const uint8_t stop[5][3] = { { 0, 0, 24 }, { 0, 40, 170 }, { 0, 200, 220 }, { 250, 220, 0 },
                                        { 255, 255, 255 } };

    for (int i = 0; i < 256; i++) {
        int s = i * 4 / 256, t = i * 4 % 256;
        const uint8_t *a = stop[s], *b = stop[s + 1];

        palette[i] = RGB565(a[0] + (b[0] - a[0]) * t / 256, a[1] + (b[1] - a[1]) * t / 256,
                            a[2] + (b[2] - a[2]) * t / 256);
    }
}

void dig_page_build(struct dig_page *p, lv_obj_t *root, int top, void (*exit)(void), int span_hz,
                    const char *const scale[4], int floor_hz)
{
    lv_obj_t *box;

    memset(p, 0, sizeof *p);
    p->root = root;
    p->exit = exit;
    p->top = top;
    p->span_hz = span_hz;
    p->bins = DIG_HZ_BIN(span_hz);
    if (p->bins > DIG_UI_BINS)
        p->bins = DIG_UI_BINS;
    p->floor_lo = DIG_HZ_BIN(floor_hz);
    p->quiet.heard = dig_rx_audio(p->db, 0);    /* from now: what the ring holds came before the page */
    p->mode_shown = -1;
    p->text_seq = 0xFFFFFFFFu;          /* drawn at once */
    if (!palette[255])
        make_palette();
    if (!wf_px)
        wf_px = page_mem_take(WF_BYTES, "waterfall");
    /* the frequency on the title's line, left of the page's name */
    p->freq = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(p->freq, 8, 2);
    p->mode = ui_text(root, &ui_font_bold_16, UI_GREEN, "");
    lv_obj_set_pos(p->mode, 92, 2);
    if (wf_px) {
        memset(wf_px, 0, WF_BYTES);
        p->wf = lv_canvas_create(root);
        lv_canvas_set_buffer(p->wf, wf_px, DIG_UI_WF_W, DIG_UI_WF_H, LV_COLOR_FORMAT_RGB565);
    } else {                            /* the place kept, for the markers and a touch */
        p->wf = ui_box(root, 0, 0, DIG_UI_WF_W, DIG_UI_WF_H);
        lv_obj_center(ui_text(p->wf, &ui_font_semi_12, UI_RED, tr(STR_DIG_NOT_ENOUGH_MEMORY_FOR)));
    }
    lv_obj_set_pos(p->wf, DIG_UI_WF_X, top + 2);
    lv_obj_add_flag(p->wf, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(p->wf, 4);
    if (wf_px) {                        /* in its middle while no new sound comes in (quiet_show) */
        p->quiet_note = ui_text(root, &ui_font_semi_12, UI_AMBER, tr(STR_DIG_NO_AUDIO));
        lv_obj_set_style_bg_opa(p->quiet_note, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(p->quiet_note, ui_c(UI_BG0), 0);
        lv_obj_set_style_pad_hor(p->quiet_note, 6, 0);
        lv_obj_align_to(p->quiet_note, p->wf, LV_ALIGN_CENTER, 0, 0);
        lv_obj_add_flag(p->quiet_note, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < 4; i++) {       /* under it, each at its place */
        int x = DIG_UI_WF_X + i * DIG_UI_WF_W / 3;
        int lw = lv_text_get_width(scale[i], strlen(scale[i]), &ui_font_semi_12, 0);
        lv_obj_t *l = ui_text(root, &ui_font_semi_12, UI_DIM, scale[i]);

        lv_obj_set_pos(l, i == 0 ? x : i == 3 ? x - lw : x - lw / 2, top + 2 + DIG_UI_WF_H);
    }
    p->info = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(p->info, 8, top + INFO_Y);
    box = ui_box(root, TEXT_X, top + TEXT_Y, TEXT_W, TEXT_H);   /* clips the oldest off its top */
    ui_panel_style(box, 4, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    p->text = ui_text(box, &ui_font_semi_14, UI_FG, "");
    lv_label_set_long_mode(p->text, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(p->text, TEXT_W - 12);
    lv_obj_align(p->text, LV_ALIGN_BOTTOM_LEFT, 6, -3);
    p->status = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(p->status, 8, top + STATUS_Y);
}

/* the note over the waterfall: no new sound is coming in */
static void quiet_show(struct dig_page *p, int on)
{
    if (!p->quiet_note || on == p->quiet_shown)
        return;
    p->quiet_shown = on;
    if (on) {
        lv_obj_remove_flag(p->quiet_note, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_to_index(p->quiet_note, -1);    /* the foreground: over the page's marker lines */
    } else {
        lv_obj_add_flag(p->quiet_note, LV_OBJ_FLAG_HIDDEN);
    }
}

/* a row's turn: a new row on top of the waterfall, the others down one.
 * None while no new sound comes in: it would be the last row again, and
 * the waterfall looked frozen with nothing to say why (#254) */
static void waterfall_row(struct dig_page *p)
{
    static int16_t x[AUDIO_SPEC_N];
    int bin_w = DIG_UI_WF_W / p->bins;
    uint32_t heard = dig_rx_audio(x, AUDIO_SPEC_N);
    int32_t mean;

    if (!dig_quiet_row(&p->quiet, x, AUDIO_SPEC_N, heard)) {
        memset(p->db, 0, sizeof p->db);     /* silence's levels (audio_spec.h); the floor as it was */
        quiet_show(p, dig_quiet_long(&p->quiet));
        return;
    }
    quiet_show(p, 0);
    audio_spec(x, p->db, p->bins);
    mean = dig_floor10(p->db, p->floor_lo, p->bins);
    p->floor10 = p->floor10 ? p->floor10 + (mean - p->floor10) / 8 : mean;
    if (!wf_px)
        return;                         /* the levels kept (a touch snaps to them), nothing drawn */
    memmove(wf_px + DIG_UI_WF_W, wf_px, WF_BYTES - DIG_UI_WF_W * sizeof wf_px[0]);
    for (int k = 0; k < p->bins; k++) {
        int v = (p->db[k] - p->floor10 + 30) * 255 / 300;  /* 3 dB under the floor to 27 over */
        uint16_t c = palette[v < 0 ? 0 : v > 255 ? 255 : v];

        for (int i = 0; i < bin_w; i++)
            wf_px[k * bin_w + i] = c;
    }
    lv_obj_invalidate(p->wf);
}

void dig_page_closed(struct dig_page *p)
{
    p->root = 0;
    vPortFree(wf_px);                   /* the canvas, gone with the root, no longer draws it */
    wf_px = 0;
}

int dig_page_update(struct dig_page *p)
{
    struct kit_rx rx;
    uint32_t hz, seq;
    char t[32];

    kit_rx_get(KIT_RX_MAIN, &rx);
    hz = rx.hz;
    if (hz != p->hz_shown) {
        p->hz_shown = hz;
        lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
        lv_label_set_text(p->freq, t);
    }
    if (rx.mode != p->mode_shown) {
        p->mode_shown = rx.mode;
        lv_label_set_text(p->mode, rx.mode <= KIT_WFM ? kit_mode_name(rx.mode) : "");
    }
    seq = dig_rx_text(text, sizeof text, p->text_seq);
    if (seq != p->text_seq) {
        p->text_seq = seq;
        lv_label_set_text(p->text, text);
    }
    if (xTaskGetTickCount() - p->wf_at < pdMS_TO_TICKS(WF_MS))
        return 0;
    p->wf_at = xTaskGetTickCount();
    waterfall_row(p);
    return 1;
}

int dig_page_touch_hz(const struct dig_page *p)
{
    lv_point_t pt;
    lv_area_t a;
    int x;

    lv_indev_get_point(lv_indev_active(), &pt);
    lv_obj_get_coords(p->wf, &a);
    x = pt.x - a.x1 - DIG_UI_WF_W / p->bins / 2;    /* a bin is drawn from its frequency right */
    x = x < 0 ? 0 : x >= DIG_UI_WF_W ? DIG_UI_WF_W - 1 : x;
    return x * p->span_hz / DIG_UI_WF_W;
}

static lv_obj_t *key_box(struct dig_page *p, int y, int h, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(p->root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    return k;
}

lv_obj_t *dig_page_key(struct dig_page *p, int y, int h, lv_event_cb_t cb, const char *caption,
                       lv_obj_t **value)
{
    lv_obj_t *k = key_box(p, y, h, cb), *l;

    if (!value) {
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, caption));
        return k;
    }
    l = ui_text(k, &ui_font_semi_12, UI_DIM, caption);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, h < 34 ? -2 : 1);    /* a low key: the fonts' own space let go */
    *value = ui_text(k, &ui_font_bold_16, UI_FG, "");
    lv_obj_align(*value, LV_ALIGN_BOTTOM_MID, 0, h < 34 ? 2 : -1);
    return k;
}

static void on_return(lv_event_t *e)
{
    struct dig_page *p = lv_event_get_user_data(e);

    if (p->exit)
        p->exit();
}

void dig_page_return(struct dig_page *p, int y)
{
    lv_obj_t *k = ui_box(p->root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, UI_POPUP_RETURN_H);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, p);
    ui_return_icon(k);
}

/* a LOG key on the title bar's right (freq is at its left, the page name
 * centred): it opens the shared confirm card and keys nothing. It is up on
 * the bar, clear of the mode keys below, so no transmit or stop key moves. */
lv_obj_t *dig_page_log_key(struct dig_page *p, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(p->root, LV_HOR_RES - 58, 1, 54, p->top - 2), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    l = ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_QSO_LOG));
    lv_obj_center(l);
    return k;
}

lv_obj_t *dig_page_line(struct dig_page *p, uint32_t colour)
{
    lv_obj_t *l = ui_box(p->root, DIG_UI_WF_X, p->top + 2, 2, DIG_UI_WF_H + 4);

    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(l, ui_c(colour), 0);
    return l;
}

void dig_page_line_at(const struct dig_page *p, lv_obj_t *line, int hz)
{
    int x = hz * DIG_UI_WF_W / p->span_hz + DIG_UI_WF_W / p->bins / 2;  /* the middle of its bin */

    x = x < 1 ? 1 : x > DIG_UI_WF_W - 1 ? DIG_UI_WF_W - 1 : x;
    lv_obj_set_x(line, DIG_UI_WF_X + x - 1);
}

void dig_page_set(lv_obj_t *o, char *shown, const char *t)
{
    if (strcmp(t, shown)) {
        int i;

        for (i = 0; i < 95 && t[i]; i++)  /* shown: the page's 96 bytes */
            shown[i] = t[i];
        shown[i] = 0;
        lv_label_set_text(o, t);
    }
}

const char *dig_page_radio_problem(int page)
{
    struct kit_rx rx;
    int m;

    kit_rx_get(KIT_RX_MAIN, &rx);
    m = rx.mode;
    if (page == DIG_PAGE_PSK ? m != KIT_USB && m != KIT_LSB
        : page == DIG_PAGE_RTTY ? m != KIT_RTTY && m != KIT_USB && m != KIT_LSB
        : m != KIT_CW && m != KIT_CWR && m != KIT_USB && m != KIT_LSB)
        return page == DIG_PAGE_PSK ? tr(STR_DIG_PSK_THE_RADIO_IN)
             : page == DIG_PAGE_RTTY ? tr(STR_DIG_RTTY_THE_RADIO_IN) : tr(STR_DIG_CW_THE_RADIO_IN);
    if (!rx.open)
        return tr(STR_DIG_THE_SQUELCH_IS_CLOSED);
    return 0;
}
