/* The Hellschreiber receive page: see hell_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "audio_spec.h"
#include "dig_cfg.h"
#include "dig_tune.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "hell_rx.h"
#include "hell_strip.h"
#include "hell_tx.h"
#include "hell_ui.h"
#include "feld_tx.h"
#include "log.h"
#include "menu_ui.h"
#include "radio.h"
#include "theme.h"
#include "tx_guard.h"
#include "gen_tx_text.h"
#include "lang.h"

#undef LOG_TAG
#define LOG_TAG "hell"

#define SPAN_HZ  3000                   /* across the waterfall */
#define WF_X     10
#define WF_W     384                    /* 2 pixels a bin */
#define WF_H     28
#define WF_MS    100                    /* a row this often */
#define SNAP     4                      /* a touch: the signal this many bins either side */
#define SNAP_MIN10 60                   /* .. 6 dB over the floor */
#define FLOOR_HZ 200
#define INFO_Y   44                     /* under @top */
#define PIC_X    8
#define PIC_Y    66
#define PIC_W    396                    /* 198 columns, 28 characters a line */
#define PIC_LINES 2                     /* 23 s of picture, 2 pixels a slot */
#define STATUS_Y 188
#define NOTE_Y   204
#define DRAIN    32                     /* columns drawn a call at most */
#define KEY_H    28                     /* six keys over the return key */
#define KEY_DY   31
#define SHIFT_BINS DIG_HZ_BIN(HELL_FSK_SHIFT)
#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

/* as last left, kept in the settings file (app/dig_cfg.h, bytes 654..658)
 * and read again when the page opens */
static int tone = 980, mode = HELL_FELD, contrast = 1, autos = 1;
static int loaded;                      /* read from the settings */

static void load(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    tone = d.hell.tone;
    mode = d.hell.mode;
    contrast = d.hell.contrast;
    autos = d.hell.autos;
    loaded = 1;
}

/* the page's choices into the settings (saved a few seconds later) */
static void save(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.hell.tone = tone;
    d.hell.mode = mode;
    d.hell.contrast = contrast;
    d.hell.autos = autos;
    dig_cfg_store(&d);
}
/* the heap, while the page is open (the picture goes with it) */
static uint8_t *pic;                    /* HELL_STRIP_BYTES(PIC_W, PIC_LINES), L8 */
static uint16_t *wf_px;                 /* WF_W x WF_H, RGB565 */
static struct hell_strip strip;
static uint16_t palette[256];

static struct {
    struct dig_page p;                  /* only its root and exit: for the keys */
    lv_obj_t *root, *freq, *rmode, *wf, *line, *line2, *info, *status, *pic, *mode_val, *con_val, *auto_val;
    lv_obj_t *kbd_panel, *kbd_ta;       /* the TX line, while it is open */
    int top, bins;
    int16_t db[DIG_UI_BINS];
    int32_t floor10;
    TickType_t wf_at;
    uint32_t hz_shown;
    int rmode_shown, line_shown, line2_shown, mode_shown, con_shown, auto_shown;
    char info_shown[96], status_shown[96];
} h;

static const char *const mode_name[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM" };

/* dark blue, blue, cyan, yellow, white: as the other waterfalls */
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

/* the buffers: 0 if the heap has not the room */
static int alloc(void)
{
    size_t pb = HELL_STRIP_BYTES(PIC_W, PIC_LINES), wb = (size_t)WF_W * WF_H * 2;
    size_t before;
    uint8_t *b;

    if (pic)
        return 1;
    before = xPortGetFreeHeapSize();
    if (!heap_room(pb + wb) || !(b = pvPortMalloc(pb + wb))) {
        LOGE("no room for the picture (%u bytes; %u free)", (unsigned)(pb + wb), (unsigned)before);
        return 0;
    }
    wf_px = (uint16_t *)(void *)b;      /* first: the heap's alignment */
    pic = b + wb;
    memset(wf_px, 0, wb);
    hell_strip_init(&strip, pic, PIC_W, PIC_LINES);
    make_palette();
    LOGI("picture %u + waterfall %u bytes from the heap: %u free before, %u after", (unsigned)pb,
         (unsigned)wb, (unsigned)before, (unsigned)xPortGetFreeHeapSize());
    return 1;
}

/* the blank tone, or 0 (Feld) */
static int blank_tone(void)
{
    return mode == HELL_FSK ? tone + HELL_FSK_SHIFT : mode == HELL_FSKR ? tone - HELL_FSK_SHIFT : 0;
}

static void restart(void)
{
    tone = hell_tone(tone);
    if (mode == HELL_FSK && tone + HELL_FSK_SHIFT > HELL_TONE_MAX + HELL_FSK_SHIFT / 2)
        tone = hell_tone(HELL_TONE_MAX - HELL_FSK_SHIFT / 2);   /* the blank tone in the passband */
    if (mode == HELL_FSKR && tone - HELL_FSK_SHIFT < HELL_TONE_MIN)
        tone = hell_tone(HELL_TONE_MIN + HELL_FSK_SHIFT);       /* the blank tone in range */
    hell_rx_start(mode, tone);
    save();
}

static void on_mode(lv_event_t *e)
{
    (void)e;
    /* FSK-R's ink is FSK's blank: the same pair of tones, read the other way */
    if (mode == HELL_FSK)
        tone += HELL_FSK_SHIFT;
    else if (mode == HELL_FSKR)
        tone -= HELL_FSK_SHIFT;
    mode = mode == HELL_FELD ? HELL_FSK : mode == HELL_FSK ? HELL_FSKR : HELL_FELD;
    restart();
}

static void on_auto(lv_event_t *e)
{
    (void)e;
    autos = !autos;
    hell_rx_auto(autos);
    save();
}

static void on_slip(lv_event_t *e)
{
    (void)e;
    if (autos) {                        /* auto would put it back */
        autos = 0;
        hell_rx_auto(0);
        save();
    }
    hell_rx_slip();
}

static void on_contrast(lv_event_t *e)
{
    (void)e;
    contrast = (contrast + 1) % HELL_CONTRASTS;
    save();
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    hell_strip_clear(&strip);
    lv_obj_invalidate(h.pic);
}

/* The TX line: the text, sent with the page's mode: FSK or FSK-R as FSK
 * Hell with the page's pair (hell_tx.h), FELD as Feld Hell on the page's
 * tone (feld_tx.h, refused while the ARM's transmit audio is compiled
 * off); each locked until its bench check; Transmit OFF and the rest
 * refuse, the note says why */
static void close_line(void)
{
    if (h.kbd_panel)
        lv_obj_delete_async(h.kbd_panel);
    h.kbd_panel = h.kbd_ta = 0;
}

static void on_line(lv_event_t *e)
{
    int why;

    if (lv_event_get_code(e) == LV_EVENT_READY && h.kbd_ta) {
        if (mode == HELL_FELD) {
            why = feld_tx_send(lv_textarea_get_text(h.kbd_ta), tone, radio.hz, radio.mode);
            if (why != TXG_OK)
                menu_ui_note(why == TXG_LOCKED && feld_tx_locked() ? tr(STR_HELL_FELD_TX_LOCKED)
                             : why == TXG_LOCKED || why == GEN_TX_NO_SOUND ? tr(STR_HELL_FELD_TX_NO_AUDIO)
                             : why == TXG_NO_MODE ? tr(STR_HELL_HELL_THE_RADIO_IN) : gen_tx_why_tr(why));
        } else {
            why = hell_tx_send(lv_textarea_get_text(h.kbd_ta), mode, tone, radio.hz, radio.mode);
            if (why != TXG_OK)
                menu_ui_note(why == TXG_LOCKED && hell_tx_locked() ? tr(STR_HELL_TX_LOCKED)
                             : why == TXG_NO_MODE ? tr(STR_HELL_HELL_THE_RADIO_IN) : gen_tx_why_tr(why));
        }
        if (why != TXG_OK) {
            return;                     /* the line kept: try again */
        }
    }
    close_line();
}

static void on_tx(lv_event_t *e)
{
    lv_obj_t *kb;
    int ph = lv_obj_get_height(h.root) - h.top - 4;

    (void)e;
    close_line();
    h.kbd_panel = ui_box(h.root, 0, h.top, LV_HOR_RES, ph);
    ui_panel_style(h.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(h.kbd_panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_pos(ui_text(h.kbd_panel, &ui_font_semi_14, UI_DIM,
                           mode == HELL_FELD ? tr(STR_HELL_FELD_TX_LINE) : tr(STR_HELL_TX_LINE)), 10, 4);
    h.kbd_ta = lv_textarea_create(h.kbd_panel);
    lv_textarea_set_one_line(h.kbd_ta, true);
    lv_textarea_set_max_length(h.kbd_ta, (HELL_TX_TEXT < FELD_TX_TEXT ? HELL_TX_TEXT : FELD_TX_TEXT) - 1);
    lv_obj_set_size(h.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(h.kbd_ta, 10, 24);
    kb = lv_keyboard_create(h.kbd_panel);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, h.kbd_ta);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_CANCEL, 0);
}

/* a touch on the waterfall: the tone on the signal there */
static void on_wf(lv_event_t *e)
{
    lv_point_t pt;
    lv_area_t a;
    int bin;

    (void)e;
    lv_indev_get_point(lv_indev_active(), &pt);
    lv_obj_get_coords(h.wf, &a);
    bin = DIG_HZ_BIN(hell_x_tone(pt.x - a.x1, WF_W, SPAN_HZ));
    bin = dig_snap(h.db, h.bins, bin, SNAP, h.floor10, SNAP_MIN10);
    if (mode != HELL_FELD) {            /* the pair: ink low (FSK) or high (FSK-R) */
        bin = hell_pair_low(h.db, h.bins, bin, SHIFT_BINS);
        tone = DIG_BIN_HZ(bin) + (mode == HELL_FSKR ? HELL_FSK_SHIFT : 0);
    } else {
        tone = DIG_BIN_HZ(bin);
    }
    restart();
}

static lv_obj_t *label(int x, int y, const lv_font_t *f, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(h.root, f, colour, t);

    lv_obj_set_pos(l, x, y);
    return l;
}

void hell_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const scale[4] = { "0", "1000", "2000", "3000 Hz" };
    lv_obj_t *box, *l;

    load();                             /* as last saved */
    memset(&h, 0, sizeof h);
    h.root = h.p.root = root;
    h.p.exit = exit;
    h.top = top;
    h.bins = DIG_HZ_BIN(SPAN_HZ);
    h.rmode_shown = h.line_shown = h.line2_shown = h.mode_shown = h.con_shown = h.auto_shown = -1;
    if (!alloc()) {
        label(8, top + 60, &ui_font_semi_14, UI_RED, HEAP_NO_ROOM);
        dig_page_return(&h.p, top + 190);
        return;
    }
    h.freq = label(8, 2, &ui_font_bold_16, UI_FG, "");
    h.rmode = label(92, 2, &ui_font_bold_16, UI_GREEN, "");
    h.wf = lv_canvas_create(root);
    lv_canvas_set_buffer(h.wf, wf_px, WF_W, WF_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(h.wf, WF_X, top + 2);
    lv_obj_add_flag(h.wf, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(h.wf, 4);
    lv_obj_add_event_cb(h.wf, on_wf, LV_EVENT_CLICKED, 0);
    for (int i = 0; i < 4; i++) {
        int x = WF_X + i * WF_W / 3;
        int lw = lv_text_get_width(scale[i], strlen(scale[i]), &ui_font_semi_12, 0);

        label(i == 0 ? x : i == 3 ? x - lw : x - lw / 2, top + 2 + WF_H, &ui_font_semi_12, UI_DIM, scale[i]);
    }
    h.line = ui_box(root, WF_X, top, 2, WF_H + 4);
    lv_obj_set_style_bg_opa(h.line, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(h.line, ui_c(UI_RED), 0);
    h.line2 = ui_box(root, WF_X, top, 2, WF_H + 4);    /* FSK's blank tone */
    lv_obj_set_style_bg_opa(h.line2, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(h.line2, ui_c(UI_GREEN), 0);
    lv_obj_add_flag(h.line2, LV_OBJ_FLAG_HIDDEN);
    h.info = label(8, top + INFO_Y, &ui_font_semi_14, UI_FG, "");
    box = ui_box(root, PIC_X - 3, top + PIC_Y - 3, PIC_W + 6, strip.h + 6);
    ui_panel_style(box, 4, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    h.pic = lv_canvas_create(root);
    lv_canvas_set_buffer(h.pic, pic, PIC_W, strip.h, LV_COLOR_FORMAT_L8);
    lv_obj_set_pos(h.pic, PIC_X, top + PIC_Y);
    h.status = label(8, top + STATUS_Y, &ui_font_semi_12, UI_DIM, "");
    l = label(8, top + NOTE_Y, &ui_font_semi_12, UI_DIM,
              tr(STR_HELL_READ_A_REAL_FELD));
    lv_obj_set_width(l, LV_HOR_RES - 16);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    dig_page_key(&h.p, top + 2, KEY_H, on_mode, tr(STR_HELL_MODE), &h.mode_val);
    dig_page_key(&h.p, top + 2 + KEY_DY, KEY_H, on_auto, tr(STR_HELL_AUTO), &h.auto_val);
    dig_page_key(&h.p, top + 2 + 2 * KEY_DY, KEY_H, on_slip, tr(STR_HELL_SLIP), 0);
    dig_page_key(&h.p, top + 2 + 3 * KEY_DY, KEY_H, on_contrast, tr(STR_HELL_CONTRAST), &h.con_val);
    dig_page_key(&h.p, top + 2 + 4 * KEY_DY, KEY_H, on_clear, tr(STR_HELL_CLEAR), 0);
    dig_page_key(&h.p, top + 2 + 5 * KEY_DY, KEY_H, on_tx, tr(STR_HELL_TX), 0);
    dig_page_return(&h.p, top + 190);
    hell_rx_auto(autos);
    restart();
}

/* a new row on top of the waterfall, the others down one */
static void waterfall_row(void)
{
    static int16_t x[AUDIO_SPEC_N];
    int bin_w = WF_W / h.bins;
    int32_t mean;

    hell_rx_audio(x, AUDIO_SPEC_N);
    audio_spec(x, h.db, h.bins);
    mean = dig_floor10(h.db, DIG_HZ_BIN(FLOOR_HZ), h.bins);
    h.floor10 = h.floor10 ? h.floor10 + (mean - h.floor10) / 8 : mean;
    memmove(wf_px + WF_W, wf_px, (size_t)WF_W * (WF_H - 1) * sizeof wf_px[0]);
    for (int k = 0; k < h.bins; k++) {
        int v = (h.db[k] - h.floor10 + 30) * 255 / 300;  /* 3 dB under the floor to 27 over */
        uint16_t c = palette[v < 0 ? 0 : v > 255 ? 255 : v];

        for (int i = 0; i < bin_w; i++)
            wf_px[k * bin_w + i] = c;
    }
    lv_obj_invalidate(h.wf);
}

/* the columns received since last time, into the picture */
static void draw_cols(void)
{
    static uint8_t c[DRAIN * HELL_ROWS];
    int n = hell_rx_cols(c, DRAIN), moved = 0, x0 = -1, x, y;

    if (!n)
        return;
    for (int i = 0; i < n; i++) {
        if (hell_strip_put(&strip, c + i * HELL_ROWS, contrast)) {
            moved = 1;
            x0 = -1;
        }
        if (x0 < 0)
            hell_strip_last(&strip, &x0, &y);
    }
    if (moved) {
        lv_obj_invalidate(h.pic);
    } else {
        lv_area_t a;

        lv_obj_get_coords(h.pic, &a);
        hell_strip_last(&strip, &x, &y);
        a.y1 += y;
        a.y2 = a.y1 + HELL_LINE_H - 1;
        a.x2 = a.x1 + x + HELL_COL_W - 1;
        a.x1 += x0;
        lv_obj_invalidate_area(h.pic, &a);
    }
}

void hell_ui_update(void)
{
    struct hell_rx_status s;
    uint32_t hz;
    char t[96];

    hell_tx_poll();                     /* the line's transmission ended when it is out */
    feld_tx_poll();
    if (!h.root || !h.pic)
        return;
    hz = radio_want_hz ? radio_want_hz : radio.hz;
    if (hz != h.hz_shown) {
        h.hz_shown = hz;
        lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                    (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
        lv_label_set_text(h.freq, t);
    }
    if (radio.mode != h.rmode_shown) {
        h.rmode_shown = radio.mode;
        lv_label_set_text(h.rmode, radio.mode >= 0 && radio.mode < (int)(sizeof mode_name / sizeof mode_name[0])
                                       ? mode_name[radio.mode] : "");
    }
    if (xTaskGetTickCount() - h.wf_at >= pdMS_TO_TICKS(WF_MS)) {
        h.wf_at = xTaskGetTickCount();
        waterfall_row();
    }
    draw_cols();
    if (tone != h.line_shown) {
        h.line_shown = tone;
        lv_obj_set_x(h.line, WF_X + hell_tone_x(tone, WF_W, SPAN_HZ) - 1);
    }
    if (blank_tone() != h.line2_shown) {
        h.line2_shown = blank_tone();
        if (h.line2_shown) {
            lv_obj_set_x(h.line2, WF_X + hell_tone_x(h.line2_shown, WF_W, SPAN_HZ) - 1);
            lv_obj_remove_flag(h.line2, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(h.line2, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (mode != h.mode_shown) {
        h.mode_shown = mode;
        lv_label_set_text(h.mode_val, mode == HELL_FSK ? tr(STR_HELL_FSK) : mode == HELL_FSKR ? tr(STR_HELL_FSK_R) : tr(STR_HELL_FELD));
    }
    if (autos != h.auto_shown) {
        h.auto_shown = autos;
        lv_label_set_text(h.auto_val, autos ? tr(STR_HELL_ON) : tr(STR_HELL_OFF));
    }
    if (contrast != h.con_shown) {
        h.con_shown = contrast;
        lv_label_set_text_fmt(h.con_val, "%d", contrast + 1);
    }
    hell_rx_status(&s);
    {
        int a = s.clock_ppm < 0 ? -s.clock_ppm : s.clock_ppm;
        char clk[16];

        lv_snprintf(clk, sizeof clk, "%c%d.%02d%%", s.clock_ppm < 0 ? '-' : '+', a / 10000, a / 100 % 100);
        if (mode == HELL_FELD)
            lv_snprintf(t, sizeof t, tr(STR_HELL_FELD_HELL_TONE_HZ), tone,
                        s.signal ? tr(STR_HELL_SIGNAL) : tr(STR_HELL_NO_SIGNAL), clk);
        else
            lv_snprintf(t, sizeof t, tr(STR_HELL_FM_HELL_FSK_INK), tone, blank_tone(),
                        s.signal ? tr(STR_HELL_SIGNAL) : tr(STR_HELL_NO_SIGNAL), clk);
    }
    dig_page_set(h.info, h.info_shown, t);
    if (hell_tx_on_air() || feld_tx_on_air())
        lv_snprintf(t, sizeof t, "%s", tr(STR_HELL_TX));      /* sending */
    else if (radio.mode != RADIO_USB && radio.mode != RADIO_LSB)
        lv_snprintf(t, sizeof t, tr(STR_HELL_HELL_THE_RADIO_IN));
    else if (!radio.squelch_open)
        lv_snprintf(t, sizeof t, tr(STR_HELL_THE_SQUELCH_IS_CLOSED));
    else if (s.no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (s.mode != mode || s.tone != tone)
        lv_snprintf(t, sizeof t, tr(STR_HELL_STARTING_THE_RECEIVER));
    else if (s.bad)
        lv_snprintf(t, sizeof t, tr(STR_HELL_THE_RECEIVER_REFUSED_THE));
    else if (s.signal && autos && s.locked)
        lv_snprintf(t, sizeof t, tr(STR_HELL_AUTO_IS_FOLLOWING_THE), (unsigned long)s.cols_lost);
    else if (s.signal && autos)
        lv_snprintf(t, sizeof t, tr(STR_HELL_SIGNAL_AUTO_STANDS_THE));
    else if (s.signal)
        lv_snprintf(t, sizeof t, tr(STR_HELL_SIGNAL_SLIP_UNTIL_THE));
    else
        lv_snprintf(t, sizeof t, tr(STR_HELL_LISTENING_TOUCH_THE_SIGNAL));
    dig_page_set(h.status, h.status_shown, t);
}

void hell_ui_dial(int steps)
{
    if (!h.root || !h.pic)
        return;
    tone += steps * HELL_TONE_STEP;
    restart();
}

void hell_ui_preset(int tone_hz)
{
    if (!loaded)
        load();                         /* the rest as saved */
    tone = hell_tone(tone_hz);
    if (h.root && h.pic)
        restart();                      /* saved there */
    else
        save();                         /* read again when the page opens */
}

void hell_ui_closed(void)
{
    hell_tx_stop();                     /* nobody left to end it: now */
    feld_tx_stop();
    h.root = 0;
    h.kbd_panel = h.kbd_ta = 0;         /* deleted with the page */
    hell_rx_off();
    vPortFree(wf_px);                   /* the canvases, gone with the root, no longer draw them */
    wf_px = 0;
    pic = 0;
}

int hell_ui_tone(void)
{
    if (!loaded && !h.root)
        load();                         /* the page not opened since the start: as saved */
    return tone;
}
