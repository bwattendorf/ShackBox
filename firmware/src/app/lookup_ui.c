/* The LOOKUP popup: see lookup_ui.h. Reads the card; fetches nothing. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "cfg_file.h"
#include "gps.h"
#include "lang.h"
#include "lookup_ui.h"
#include "lookup_view.h"
#include "page_mem.h"
#include "popup.h"
#include "sd_paths.h"
#include "theme.h"
#include "timeset.h"
#include "track_log.h"

#define PX      16                      /* the card on the screen */
#define PY      26
#define PW      (LV_HOR_RES - 2 * PX)
#define PH      (LV_VER_RES - PY - 4)
#define LINE_H  17
#define TEXT_W  (PW - 24)

static struct {
    lv_obj_t *line[LOOKUP_LINES], *why, *credit;
    char call[LOOKUP_CALL_MAX + 1];
    uint8_t *buf;                       /* LOOKUP.BIN's: lent while it is read; 0 none */
    int open, reading;
} k;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* the GPS's UTC time as Unix seconds; 0 with no time */
static uint32_t utc_now(void)
{
    uint32_t at;
    int y, mo, d, hh, mm, ss;

    if (!timeset_ok(&gps, now_ms()))
        return 0;
    do {
        at = gps.rmc_ms;
        y = gps.year, mo = gps.month, d = gps.day;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    return track_unix(y, mo, d, hh, mm, ss);
}

/* the file's memory back (a read under way let go first) */
static void give_back(void)
{
    if (k.reading)
        cfg_file_cancel();
    k.reading = 0;
    if (k.buf)
        vPortFree(k.buf);
    k.buf = 0;
}

static void closed(void)
{
    give_back();
    memset(&k, 0, sizeof k);
}

static lv_obj_t *line(lv_obj_t *card, int y, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(card, f, colour, "");

    lv_obj_set_pos(l, 4, y);
    lv_obj_set_width(l, TEXT_W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void lookup_ui_open(const char *call)
{
    char title[40], path[48], t[120], key[LOOKUP_CALL_MAX + 1];
    lv_obj_t *card;
    int y = 30;

    if (!call || !call[0])
        return;
    if (lookup_view_call(call, key))
        memcpy(key, "?", 2);
    lv_snprintf(title, sizeof title, tr(STR_LOOKUP_TITLE), key);
    closed();                           /* one of ours open: its memory back first */
    card = ui_popup_open(PX, PY, PW, PH, title, closed);    /* closes any other popup */
    memcpy(k.call, key, sizeof key);
    k.open = 1;
    for (int i = 0; i < LOOKUP_LINES; i++, y += LINE_H)
        k.line[i] = line(card, y, i % 2 ? &ui_font_semi_12 : &ui_font_semi_14, i % 2 ? UI_DIM : UI_FG);
    k.why = line(card, y + 2, &ui_font_semi_12, UI_AMBER);
    k.credit = line(card, y + 2 + LINE_H, &ui_font_semi_12, UI_DIM);
    lv_obj_set_width(k.credit, TEXT_W - UI_POPUP_RETURN_W - 8);
    lv_label_set_text(k.credit, tr(STR_LOOKUP_CARD_ONLY));
    sdp_file_path(SDF_LOOKUP, path, sizeof path);
    if (!strcmp(k.call, "?")) {
        lv_label_set_text(k.why, tr(STR_LOOKUP_NO_CALL));
        return;
    }
    if (!(k.buf = page_mem_take(LOOKUP_FILE_MAX + 1, "lookup cache"))) {
        lv_label_set_text(k.why, tr(STR_LOOKUP_NO_MEM));
        return;
    }
    k.reading = 1;
    cfg_file_read(SDF_LOOKUP, (char *)k.buf, LOOKUP_FILE_MAX + 1);
    lv_snprintf(t, sizeof t, tr(STR_LOOKUP_READING), path);
    lv_label_set_text(k.why, t);
}

void lookup_ui_close(void)
{
    if (k.open)
        ui_popup_close_all();           /* closed(): the memory back */
}

void lookup_ui_update(void)
{
    char lines[LOOKUP_LINES][LOOKUP_LINE_MAX], path[48], t[120];
    int st, found = 0, aprsfi = 0;

    if (!k.open || !k.reading || (st = cfg_file_state()) == CFG_F_BUSY)
        return;
    k.reading = 0;
    if (st == CFG_F_READ)
        found = lookup_view_lines(k.buf, (uint32_t)cfg_file_len(), k.call, utc_now(), lines, &aprsfi);
    give_back();                        /* the lines made: the file's memory back now */
    sdp_file_path(SDF_LOOKUP, path, sizeof path);
    for (int i = 0; i < LOOKUP_LINES; i++)
        lv_label_set_text(k.line[i], st == CFG_F_READ ? lines[i] : "");
    if (st == CFG_F_READ && found)
        t[0] = 0;
    else if (st == CFG_F_READ)
        lv_snprintf(t, sizeof t, tr(STR_LOOKUP_NONE), k.call);
    else if (st == CFG_F_NOFILE)
        lv_snprintf(t, sizeof t, tr(STR_LOOKUP_NO_FILE), path);
    else if (st == CFG_F_NOCARD)
        lv_snprintf(t, sizeof t, "%s", tr(STR_LOOKUP_NO_CARD));
    else
        lv_snprintf(t, sizeof t, tr(STR_LOOKUP_BAD_FILE), path);
    lv_label_set_text(k.why, t);
    if (aprsfi)
        lv_label_set_text(k.credit, sbx_lookup_aprsfi_credit());
}
