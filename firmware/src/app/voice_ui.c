/* The VOICE MODES page: see voice_ui.h */
#include <stdint.h>
#include "lang.h"
#include "lib.h"
#include "mic_eq.h"
#include "passband.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "rx_dsp.h"
#include "settings.h"
#include "theme.h"
#include "voice_set.h"
#include "voice_ui.h"

#define LBL_X   14
#define AGC_X   80
#define FIL_X   190
#define NOW_X   290
#define GREY_X  150
#define KEY_W   96
#define ROW_H   22
#define KEY_H   20
#define GREY_H  14
#define ROWS    4
/* the NB row: LEVEL, WIDTH and DEPTH keys after its label */
static const int nb_x[3] = { 40, 108, 176 }, nb_w[3] = { 64, 64, 56 };
/* then NR's label and its LEVEL key */
#define NR_LBL_X 240
#define NR_X     266
#define NR_W     64

static const int row_mode[ROWS] = { RADIO_LSB, RADIO_USB, RADIO_AM, RADIO_FM };
static const char *const row_name[ROWS] = { "LSB", "USB", "AM", "FM" };

/* what is not on this page, and where it is. The tones and the repeater
 * offset: the FUNCTION popup's TONE and DUP tiles; VOX: the VOX key
 * (radio_ui.c). tools/test_voice_where.py holds the first row's text to
 * those, in every language. Its key's name is from when they were not
 * built (#202); kept, a translation on a card has it by that name */
static const uint16_t elsewhere[][2] = {
    { STR_VOICE_TONES, STR_VOICE_NOT_YET_TX },
    { STR_VOICE_DV, STR_VOICE_DV_WHERE },
};

/* the microphone EQ preset's button text (mic_eq.h; the page cycles the
 * first three, Custom shows if a card set it) */
static const uint16_t eq_name[MIC_EQ_PRESETS] = {
    STR_VOICE_EQ_FLAT, STR_VOICE_EQ_PRESENCE, STR_VOICE_EQ_WARM, STR_VOICE_EQ_CUSTOM,
};

static struct {
    lv_obj_t *root;
    lv_obj_t *agc[ROWS], *fil[ROWS], *now[ROWS], *start, *wfm, *tbw, *deemph, *nb[3], *nr, *mon, *mic_eq;
    void (*exit)(void);
    int agc_shown[ROWS], fil_shown[ROWS], now_shown[ROWS], start_shown, wfm_shown, tbw_shown, deemph_shown, nb_shown[3], nr_shown, mon_shown, mic_eq_shown;
} v;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (v.exit)
        v.exit();
}

/* the AGC row @r shows: the kept one, else the default (MID) */
static int agc_of_row(const struct settings *s, int r)
{
    int a = voice_set_agc(s, row_mode[r]);

    return a >= 0 ? a : RADIO_AGC_MID;
}

static void on_agc(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);
    struct settings s;

    if (r < 0 || r >= ROWS || !radio_func_ok(RADIO_FUNC_AGC, row_mode[r]))
        return;
    settings_get(&s);
    voice_set_req = VOICE_REQ(VOICE_REQ_AGC, row_mode[r], voice_set_next_agc(agc_of_row(&s, r)));
}

static void on_fil(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e), m, f;

    if (r < 0 || r >= ROWS)
        return;
    m = row_mode[r];
    f = voice_set_next_filter(m, radio_mode_filter(m), radio_filter_count(m), radio_filter_ok);
    if (f < 0 || f == radio_mode_filter(m)) {
        menu_ui_note(tr(STR_VOICE_NO_FILTER));
        return;
    }
    voice_set_req = VOICE_REQ(VOICE_REQ_FILTER, m, f);
}

static void on_start(lv_event_t *e)
{
    struct settings s;

    (void)e;
    settings_get(&s);
    voice_set_req = VOICE_REQ(VOICE_REQ_START, 0, s.vs_funcs_start == VOICE_START_OFF ? 0 : VOICE_START_OFF);
}

/* WFM on the phones: STEREO <-> MONO */
static void on_wfm(lv_event_t *e)
{
    struct settings s;

    (void)e;
    settings_get(&s);
    voice_set_req = VOICE_REQ(VOICE_REQ_WFM_MONO, 0, voice_set_wfm_mono(&s) ? 0 : VOICE_WFM_MONO);
}

/* WFM's de-emphasis: AUTO (by the region) -> 75 us -> 50 us. Receive
 * only: the SHARC's WFM audio (drivers/rx_dsp.h) */
static void on_deemph(lv_event_t *e)
{
    struct settings s;

    (void)e;
    settings_get(&s);
    voice_set_req = VOICE_REQ(VOICE_REQ_DEEMPH, 0, voice_set_next_deemph(voice_set_deemph(&s)));
}

/* The NB's LEVEL, WIDTH (10 up) and DEPTH (1 up), as stock's 24 word.
 * Receive only (drivers/rx_dsp.h) */
static void on_nb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    struct settings s;

    settings_get(&s);
    if (k == 0)
        voice_set_req = VOICE_REQ(VOICE_REQ_NB_LEVEL, 0, voice_set_next_nb_pct(voice_set_nb_level(&s)));
    else if (k == 1)
        voice_set_req = VOICE_REQ(VOICE_REQ_NB_WIDTH, 0, voice_set_next_nb_pct(voice_set_nb_width(&s)));
    else
        voice_set_req = VOICE_REQ(VOICE_REQ_NB_DEPTH, 0, voice_set_next_nb_depth(voice_set_nb_depth(&s)));
}

/* NR's level, 1 up (15 then 0), as stock's 46 word. Receive only */
static void on_nr(lv_event_t *e)
{
    struct settings s;

    (void)e;
    settings_get(&s);
    voice_set_req = VOICE_REQ(VOICE_REQ_NR_LEVEL, 0, voice_set_next_nr_level(voice_set_nr_level(&s)));
}

/* SSB's TX bandwidth: WIDE -> MID -> NAR. Only the transmit audio's
 * passband: it keys nothing (voice_set.h) */
/* the transmit monitor, OFF <-> ON (to the headphones only; its level
 * MULTI > MONITOR). Receive side: the SHARC's headphones audio */
static void on_mon(lv_event_t *e)
{
    struct settings s;

    (void)e;
    settings_get(&s);
    voice_set_req = VOICE_REQ(VOICE_REQ_MONITOR, 0, !voice_set_monitor(&s));
}

static void on_tbw(lv_event_t *e)
{
    struct settings s;

    (void)e;
    settings_get(&s);
    voice_set_req = VOICE_REQ(VOICE_REQ_TBW, 0, voice_set_next_tbw(voice_set_tbw(&s)));
}

/* only mic_eq (the microphone EQ preset), in the settings as they are
 * now (settings_update): a whole copy taken before could put back what
 * another task has just saved. Short, calls nothing. */
static int set_mic_eq_byte(struct settings *s, void *arg)
{
    uint8_t p = *(uint8_t *)arg;

    if (s->mic_eq == p)
        return 0;
    s->mic_eq = p;
    return 1;
}

static void on_mic_eq(lv_event_t *e)
{
    struct settings s;
    uint8_t next;

    (void)e;
    settings_get(&s);
    next = (uint8_t)((s.mic_eq + 1) % 3);   /* Flat -> Presence -> Warm */
    settings_update(set_mic_eq_byte, &next);
    mic_eq_set(next, 0);                          /* apply it live; audio only, keys nothing */
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, lv_obj_t **val)
{
    lv_obj_t *k = ui_box(v.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (val) {
        *val = ui_text(k, &ui_font_semi_14, UI_FG, "");
        lv_obj_center(*val);
    }
    return k;
}

static lv_obj_t *text(int x, int y, const char *s, uint32_t colour)
{
    lv_obj_t *l = ui_text(v.root, &ui_font_semi_14, colour, s);

    lv_obj_set_pos(l, x, y);
    return l;
}

static void small(int x, int y, const char *s, uint32_t colour)
{
    lv_obj_set_pos(ui_text(v.root, &ui_font_semi_12, colour, s), x, y);
}

void voice_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 4;

    v.root = root;
    v.exit = exit;
    v.start_shown = -1;
    text(LBL_X, y, tr(STR_VOICE_MODE), UI_DIM);
    text(AGC_X, y, tr(STR_VOICE_AGC), UI_DIM);
    text(FIL_X, y, tr(STR_VOICE_FILTER), UI_DIM);
    y += 18;
    for (int r = 0; r < ROWS; r++, y += ROW_H) {
        v.agc_shown[r] = v.fil_shown[r] = v.now_shown[r] = -2;
        text(LBL_X, y + 3, row_name[r], UI_FG);
        if (radio_func_ok(RADIO_FUNC_AGC, row_mode[r])) {
            key(AGC_X, y, KEY_W, KEY_H, on_agc, r, &v.agc[r]);
        } else {
            v.agc[r] = 0;
            text(AGC_X, y + 3, tr(STR_VOICE_FIXED), UI_FAINT);
        }
        key(FIL_X, y, KEY_W, KEY_H, on_fil, r, &v.fil[r]);
        v.now[r] = text(NOW_X, y + 3, "", UI_CYAN);
    }
    text(LBL_X, y + 3, tr(STR_VOICE_FUNCS_AT_START), UI_DIM);
    key(FIL_X, y, KEY_W, KEY_H, on_start, 0, &v.start);
    /* the transmit microphone EQ (mic_eq.h): neutral names, Flat the
       default; audio only, keys nothing */
    v.mic_eq_shown = -2;
    small(NOW_X, y + 4, tr(STR_VOICE_MIC_EQ), UI_DIM);
    key(NOW_X + 50, y, 78, KEY_H, on_mic_eq, 0, &v.mic_eq);
    y += ROW_H;
    v.wfm_shown = v.tbw_shown = v.deemph_shown = v.mon_shown = -1;
    text(LBL_X, y + 3, tr(STR_VOICE_WFM_AUDIO), UI_DIM);
    key(FIL_X, y, KEY_W, KEY_H, on_wfm, 0, &v.wfm);
    key(NOW_X, y, KEY_W, KEY_H, on_deemph, 0, &v.deemph);     /* its de-emphasis */
    y += ROW_H;
    text(LBL_X, y + 3, tr(STR_VOICE_TBW), UI_DIM);
    key(FIL_X, y, KEY_W, KEY_H, on_tbw, 0, &v.tbw);
    key(NOW_X, y, KEY_W, KEY_H, on_mon, 0, &v.mon);   /* the transmit monitor; its level MULTI's */
    y += ROW_H;
    text(LBL_X, y + 3, tr(STR_VOICE_NB), UI_DIM);
    for (int k = 0; k < 3; k++) {
        v.nb_shown[k] = -1;
        key(nb_x[k], y, nb_w[k], KEY_H, on_nb, k, &v.nb[k]);
    }
    text(NR_LBL_X, y + 3, tr(STR_VOICE_NR), UI_DIM);
    v.nr_shown = -1;
    key(NR_X, y, NR_W, KEY_H, on_nr, 0, &v.nr);
    y += ROW_H;
    for (unsigned i = 0; i < sizeof elsewhere / sizeof elsewhere[0]; i++, y += GREY_H) {
        small(LBL_X, y, tr_id(elsewhere[i][0]), UI_FAINT);
        small(GREY_X, y, tr_id(elsewhere[i][1]), UI_FAINT);
    }
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0));
    voice_ui_update();
}

static const char *agc_name(int a)
{
    return a == RADIO_AGC_FAST ? tr(STR_RADIO_FAST) : a == RADIO_AGC_SLOW ? tr(STR_RADIO_SLOW) : tr(STR_RADIO_MID);
}

void voice_ui_update(void)
{
    struct settings s;
    char t[16];

    if (!v.root)
        return;
    settings_get(&s);
    for (int r = 0; r < ROWS; r++) {
        int m = row_mode[r], a = agc_of_row(&s, r), f = radio_mode_filter(m), now = radio.rx && radio.mode == m;

        if (v.agc[r] && a != v.agc_shown[r]) {
            v.agc_shown[r] = a;
            lv_label_set_text(v.agc[r], agc_name(a));
        }
        if (f != v.fil_shown[r]) {
            v.fil_shown[r] = f;
            if (f >= 0)
                format(t, sizeof t, tr(STR_RADIO_FIL), f + 1);
            else
                format(t, sizeof t, "%s", tr(STR_VOICE_NO_CHOICE));
            lv_label_set_text(v.fil[r], t);
        }
        if (now != v.now_shown[r]) {
            v.now_shown[r] = now;
            lv_label_set_text(v.now[r], now ? tr(STR_VOICE_NOW) : "");
        }
    }
    {
        int off = s.vs_funcs_start == VOICE_START_OFF;

        if (off != v.start_shown) {
            v.start_shown = off;
            lv_label_set_text(v.start, off ? tr(STR_VOICE_START_OFF) : tr(STR_VOICE_AS_LEFT));
        }
    }
    {
        int p = s.mic_eq;                   /* the microphone EQ preset */

        if (p < 0 || p >= MIC_EQ_PRESETS)
            p = MIC_EQ_FLAT;                    /* a damaged value is Flat */
        if (v.mic_eq && p != v.mic_eq_shown) {
            v.mic_eq_shown = p;
            lv_label_set_text(v.mic_eq, tr_id(eq_name[p]));
        }
    }
    {
        int mono = voice_set_wfm_mono(&s), tbw = voice_set_tbw(&s);
        /* the de-emphasis: AUTO shows what the region made of it (the radio task's choice) */
        int d = voice_set_deemph(&s), us50 = rx_dsp_deemph50 == 1;
        int shown = d == VOICE_DEEMPH_AUTO ? 3 + us50 : d;

        if (mono != v.wfm_shown) {
            v.wfm_shown = mono;
            lv_label_set_text(v.wfm, mono ? tr(STR_VOICE_MONO) : tr(STR_VOICE_STEREO));
        }
        if (shown != v.deemph_shown) {
            v.deemph_shown = shown;
            lv_label_set_text(v.deemph, d == VOICE_DEEMPH_75 ? tr(STR_VOICE_DEEMPH_75)
                                        : d == VOICE_DEEMPH_50 ? tr(STR_VOICE_DEEMPH_50)
                                        : us50 ? tr(STR_VOICE_DEEMPH_AUTO50) : tr(STR_VOICE_DEEMPH_AUTO75));
        }
        if (tbw != v.tbw_shown) {
            v.tbw_shown = tbw;
            lv_label_set_text(v.tbw, tbw == PASSBAND_TBW_WIDE ? tr(STR_VOICE_TBW_WIDE)
                                     : tbw == PASSBAND_TBW_4K ? "4 kHz" : tbw == PASSBAND_TBW_5K ? "5 kHz"
                                     : tbw == PASSBAND_TBW_NAR ? tr(STR_VOICE_TBW_NAR) : tr(STR_VOICE_TBW_MID));
        }
        if (voice_set_monitor(&s) != v.mon_shown) {
            v.mon_shown = voice_set_monitor(&s);
            lv_label_set_text(v.mon, v.mon_shown ? tr(STR_VOICE_MON_ON) : tr(STR_VOICE_MON_OFF));
        }
    }
    {
        static const uint16_t fmt[3] = { STR_VOICE_NB_LEVEL, STR_VOICE_NB_WIDTH, STR_VOICE_NB_DEPTH };
        int nb[3] = { voice_set_nb_level(&s), voice_set_nb_width(&s), voice_set_nb_depth(&s) };

        for (int k = 0; k < 3; k++)
            if (nb[k] != v.nb_shown[k]) {
                v.nb_shown[k] = nb[k];
                format(t, sizeof t, tr_id(fmt[k]), nb[k]);
                lv_label_set_text(v.nb[k], t);
            }
        if (voice_set_nr_level(&s) != v.nr_shown) {
            v.nr_shown = voice_set_nr_level(&s);
            format(t, sizeof t, tr(STR_VOICE_NR_LEVEL), v.nr_shown);
            lv_label_set_text(v.nr, t);
        }
    }
}

void voice_ui_closed(void)
{
    v.root = 0;
}
