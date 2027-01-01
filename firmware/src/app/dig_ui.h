/* What the CW and RTTY pages share (dig_ui.c): the frequency and mode on
 * the title's line (as FT8's page), a waterfall of the 8 kHz receive audio
 * (dig_rx_audio, audio_spec) with its scale, an info line, the decoded
 * text (the newest at the bottom, the oldest scrolling off the top), a
 * status line, and a column of keys on the right. Built under a menu
 * frame's title bar: @top is its height. */
#ifndef DIG_UI_H
#define DIG_UI_H

#include "FreeRTOS.h"
#include "task.h"
#include "lvgl.h"
#include "dig_tune.h"

#define DIG_UI_WF_X   10
#define DIG_UI_WF_W   384
#define DIG_UI_WF_H   36
#define DIG_UI_BINS   192               /* the most: 3 kHz */
#define DIG_UI_KEYS_X (LV_HOR_RES - 70)
#define DIG_UI_KEY_W  64

struct dig_page {
    lv_obj_t *root, *freq, *mode, *wf, *info, *status, *text;
    void (*exit)(void);
    int top, span_hz, bins, floor_lo;
    int16_t db[DIG_UI_BINS];            /* the last row, tenths of a dB */
    int32_t floor10;                    /* the noise's level, followed slowly; 0 not yet */
    TickType_t wf_at;
    uint32_t hz_shown, text_seq;
    int mode_shown;
    char info_shown[96], status_shown[96];
    struct dig_quiet quiet;             /* no new sound: no rows, and after a while */
    lv_obj_t *quiet_note;               /* this over the waterfall; 0 without its pixels */
    int quiet_shown;
};

/* @span_hz across the waterfall (1500 or 3000), @scale its four labels
 * (0, a third, two thirds, all); the noise floor taken from @floor_hz up */
void dig_page_build(struct dig_page *p, lv_obj_t *root, int top, void (*exit)(void), int span_hz,
                    const char *const scale[4], int floor_hz);
/* the page closed (its root deleted): the waterfall's pixels, taken from
 * the heap by dig_page_build (page_mem.h), given back. Refused there, the
 * page goes on without its waterfall (a note in its place): the decoder,
 * the text and a touch to tune still work. */
void dig_page_closed(struct dig_page *p);
/* often: the title line, the text, the waterfall; 1 at a row's turn
 * (p->db and p->floor10 fresh). With no new sound coming in (dig_tune.h
 * dig_quiet_row) no row is drawn, p->db is silence's, the floor stays,
 * and after half a second a note over the waterfall says so */
int dig_page_update(struct dig_page *p);
int dig_page_touch_hz(const struct dig_page *p);   /* the audio Hz under the touch on the waterfall */
/* a key at @y, @h high: @caption small over a value (returned in @value),
 * or only @caption (@value 0) */
lv_obj_t *dig_page_key(struct dig_page *p, int y, int h, lv_event_cb_t cb, const char *caption,
                       lv_obj_t **value);
void dig_page_return(struct dig_page *p, int y);   /* the return key */
/* a LOG key on the title bar (opens the shared confirm card); @cb its handler */
lv_obj_t *dig_page_log_key(struct dig_page *p, lv_event_cb_t cb);
lv_obj_t *dig_page_line(struct dig_page *p, uint32_t colour);   /* a marker down the waterfall */
void dig_page_line_at(const struct dig_page *p, lv_obj_t *line, int hz);
void dig_page_set(lv_obj_t *o, char *shown, const char *t);     /* a label, if it changed */
/* the status line's first word: the radio in a mode the page cannot use,
 * or the squelch closed; 0 neither. @page: DIG_PAGE_* */
#define DIG_PAGE_CW   0
#define DIG_PAGE_RTTY 1
#define DIG_PAGE_PSK  2
const char *dig_page_radio_problem(int page);

#endif
