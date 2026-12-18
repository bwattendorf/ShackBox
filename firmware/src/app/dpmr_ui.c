/* SET > DV MODES > dPMR: see dpmr_ui.h. Receive only. */
#include <string.h>
#include "dpmr_rx.h"
#include "dpmr_ui.h"
#include "dig_ui.h"
#include "lang.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "voice_set.h"

_Static_assert(VOICE_DPMR_CHANS == DPMR446_CHANS, "voice_set.h keeps dPMR446's channels");
#include "theme.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define ROW_H    18
#define ROWS     5
#define CALL_Y   22                     /* the call now: two lines */
#define LIST_Y   70
#define PATH     RADIO_NXDN48           /* 6.25 kHz and the flat discriminator, as dPMR's 4FSK */
#define QUIET_MS 1500

/* 0 the frequency found, 1..16 dPMR446; a dPMR446 channel is saved
 * (settings dpmr_chan) and read back at the page's first opening */
static int chan;
static int chan_read;                   /* dpmr_chan read since the start */

static struct {
    lv_obj_t *root, *info, *who, *what, *row[ROWS], *status, *note;
    lv_obj_t *chan_val, *voice_val, *inv_val;
    void (*exit)(void);
    int built, listening;
    uint32_t seq_shown, hz_shown, status_colour, found_hz;
    int chan_shown;
    uint32_t samples_seen, samples_at;
    uint32_t was_hz;
    int was_mode, tuned;
} u;

/* the page's voice, polarity and channel into the settings */
static void dpmr_ui_save(void)
{
    struct dpmr_rx_status st;
    struct settings s;

    dpmr_rx_status(&st);
    settings_get(&s);
    voice_set_dpmr(&s, st.voice_on, st.invert, chan);
    settings_set(&s);
}

/* and back from them: voice and polarity at each opening (the listener's
 * as the settings say), the channel at the first */
static void dpmr_ui_load(void)
{
    struct settings s;

    settings_get(&s);
    dpmr_rx_voice(s.dpmr_voice_off != 1);
    dpmr_rx_invert(s.dpmr_invert == 1);
    if (!chan_read) {
        chan_read = 1;
        if (voice_set_dpmr_chan(&s))
            chan = voice_set_dpmr_chan(&s);
    }
}

static uint32_t chan_hz(void)
{
    return chan ? dpmr446_hz(chan) : u.found_hz;
}

static int tune(uint32_t hz)
{
    if (!u.listening)
        return -1;
    if (!radio_can_tune(hz) || !radio_mode_ok(PATH, hz)) {
        menu_ui_note(tr(STR_DPMR_CANNOT_TUNE));
        return -1;
    }
    if (!u.tuned) {
        u.was_hz = radio_want_hz ? radio_want_hz : radio.hz;
        u.was_mode = radio.mode;
        u.tuned = 1;
    }
    radio_request(hz, PATH);
    return 0;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_chan(lv_event_t *e)
{
    int was = chan;

    (void)e;
    chan = (chan + 1) % (DPMR446_CHANS + 1);
    if (!chan && !u.found_hz)
        chan = 1;                       /* nothing found: dPMR446's only */
    if (tune(chan_hz()))
        chan = was;
    else
        dpmr_ui_save();
}

static void on_voice(lv_event_t *e)
{
    struct dpmr_rx_status s;

    (void)e;
    dpmr_rx_status(&s);
    dpmr_rx_voice(!s.voice_on);
    dpmr_ui_save();
}

static void on_inv(lv_event_t *e)
{
    struct dpmr_rx_status s;

    (void)e;
    dpmr_rx_status(&s);
    dpmr_rx_invert(!s.invert);
    dpmr_ui_save();
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    dpmr_rx_clear();
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, lv_obj_t **val)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, val ? 0 : 7);
    }
    if (val) {
        *val = ui_text(k, &ui_font_semi_12, UI_CYAN, "");
        lv_obj_align(*val, LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    return k;
}

static lv_obj_t *clipped(int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(u.root, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void dpmr_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    uint32_t hz = radio_want_hz ? radio_want_hz : radio.hz;

    memset(&u, 0, sizeof u);
    dpmr_ui_load();                     /* voice, polarity, channel as saved */
    u.root = root;
    u.exit = exit;
    if ((radio.mode == RADIO_FM || RADIO_MODE_DV(radio.mode)) && radio_mode_ok(PATH, hz))
        u.found_hz = hz;
    if (!chan && !u.found_hz)
        chan = 1;
    u.info = clipped(LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    u.who = clipped(LIST_X + 4, top + CALL_Y, LIST_W - 8, &ui_font_bold_18, UI_CYAN);
    u.what = clipped(LIST_X + 4, top + CALL_Y + 24, LIST_W - 8, &ui_font_semi_12, UI_DIM);
    for (int i = 0; i < ROWS; i++)
        u.row[i] = clipped(LIST_X + 4, top + LIST_Y + i * ROW_H, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.status = clipped(LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 4, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.note = ui_text(root, &ui_font_semi_12, UI_AMBER, tr(STR_DPMR_NOTE));
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.note, LIST_W - 8);
    lv_obj_set_pos(u.note, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 20);
    key(top + 4, 36, on_chan, tr(STR_DPMR_CHAN), &u.chan_val);
    key(top + 42, 36, on_voice, tr(STR_DPMR_VOICE), &u.voice_val);
    key(top + 80, 36, on_inv, tr(STR_DPMR_POLARITY), &u.inv_val);
    key(top + 118, 30, on_clear, tr(STR_DPMR_CLEAR), 0);
    ui_return_icon(key(LV_VER_RES - 6 - UI_POPUP_RETURN_H, UI_POPUP_RETURN_H, on_return, 0, 0));
    u.seq_shown = 0xFFFFFFFFu;
    u.samples_at = lv_tick_get();
    u.built = 1;
    /* the listener first: keying refused before the radio is tuned */
    u.listening = !dpmr_rx_want(1);
    if (u.listening)
        tune(chan_hz());
    dpmr_ui_update();
}

static void draw_status(const struct dpmr_rx_status *s)
{
    uint32_t colour, now = lv_tick_get();
    char t[120];
    int quiet;

    if (s->samples != u.samples_seen) {
        u.samples_seen = s->samples;
        u.samples_at = now;
    }
    quiet = now - u.samples_at > QUIET_MS;
    if (radio.mode != PATH)
        lv_snprintf(t, sizeof t, "%s", tr(STR_DPMR_NOT_PATH));
    else if (quiet)
        lv_snprintf(t, sizeof t, "%s", tr(STR_DPMR_NO_SAMPLES));
    else
        lv_snprintf(t, sizeof t, tr(STR_DPMR_COUNTS), (unsigned long)s->counts.headers,
                    (unsigned long)s->counts.frames, (unsigned long)s->counts.cch_bad,
                    (unsigned long)s->counts.corrected, (unsigned long)s->counts.uncorrectable,
                    (unsigned long)s->voice_frames);
    if (strcmp(lv_label_get_text(u.status), t))
        lv_label_set_text(u.status, t);
    colour = !quiet && radio.mode == PATH ? UI_FG : UI_AMBER;
    if (colour != u.status_colour) {
        u.status_colour = colour;
        lv_obj_set_style_text_color(u.status, ui_c(colour), 0);
    }
}

void dpmr_ui_update(void)
{
    struct dpmr_rx_status s;
    struct dpmr_call c;
    uint32_t hz = radio_want_hz ? radio_want_hz : radio.hz;
    char t[120], cc[8];
    int want_cc;

    if (!u.built)
        return;
    dpmr_rx_status(&s);
    draw_status(&s);
    if (s.seq == u.seq_shown && hz == u.hz_shown && chan == u.chan_shown)
        return;
    u.seq_shown = s.seq;
    u.hz_shown = hz;
    u.chan_shown = chan;
    if (chan)
        lv_label_set_text_fmt(u.chan_val, "446 #%d", chan);
    else
        lv_label_set_text(u.chan_val, tr(STR_DPMR_FOUND));
    lv_label_set_text(u.voice_val, s.voice_on ? tr(STR_DPMR_ON) : tr(STR_DPMR_OFF));
    lv_obj_set_style_text_color(u.voice_val, ui_c(s.voice_on ? UI_CYAN : UI_DIM), 0);
    lv_label_set_text(u.inv_val, s.invert ? tr(STR_DPMR_INVERTED) : tr(STR_DPMR_NORMAL));
    want_cc = sbx_dpmr_cc_for_freq(hz, 1);
    if (s.cc_heard >= 0)
        lv_snprintf(cc, sizeof cc, "%d", s.cc_heard);
    else
        lv_snprintf(cc, sizeof cc, "--");
    lv_snprintf(t, sizeof t, tr(STR_DPMR_INFO), (unsigned long)(hz / 1000000), (unsigned long)(hz % 1000000),
                cc, want_cc);
    lv_label_set_text(u.info, t);
    if (dpmr_rx_get(0, &c) || c.how != DPMR_OPEN) {
        lv_label_set_text(u.who, tr(STR_DPMR_NO_CALL));
        lv_label_set_text(u.what, "");
    } else {
        lv_label_set_text_fmt(u.who, "%lu  >  %lu", (unsigned long)c.calling, (unsigned long)c.called);
        lv_label_set_text_fmt(u.what, tr(STR_DPMR_NOW), c.packet ? "PACKET" : c.voice ? "VOICE" : "DATA",
                              (int)c.mode, (unsigned)c.frames, (unsigned)c.bad, c.emergency ? tr(STR_DPMR_EMERGENCY) : "");
    }
    for (int i = 0; i < ROWS; i++) {
        if (dpmr_rx_get(i, &c)) {
            lv_label_set_text(u.row[i], i == 0 ? tr(STR_DPMR_NONE_YET) : "");
            continue;
        }
        dpmr_row(t, sizeof t, &c);
        lv_label_set_text(u.row[i], t);
        lv_obj_set_style_text_color(u.row[i], ui_c(c.emergency ? UI_AMBER : c.how == DPMR_OPEN ? UI_CYAN : UI_FG), 0);
    }
}

void dpmr_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    if (u.tuned)
        radio_request(u.was_hz, u.was_mode);    /* the radio as the page found it */
    dpmr_rx_want(0);                    /* the listener let go: keying allowed again */
}
