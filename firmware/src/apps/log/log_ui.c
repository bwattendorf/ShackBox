/* See log_ui.h. The browse list, newest first. The card driver does the
 * card reads; this only draws a snapshot and moves the view. Receive side
 * only: nothing here keys or tunes. */
#include "log_ui.h"

#include <string.h>

#include "lang.h"
#include "log_card.h"
#include "popup.h"
#include "str_id.h"
#include "theme.h"

#define LEFT   8
#define ROW_H  20
#define KEY_W  70
#define KEY_H  UI_POPUP_RETURN_H
#define KEY_GAP 4

static struct {
    void (*exit)(void);
    lv_obj_t *head;                     /* the column header */
    lv_obj_t *row[LOG_VIS];
    lv_obj_t *foot;                     /* the state / position line */
    lv_obj_t *key[3], *key_lbl[3];      /* OLDER, NEWER, EXIT */
    int shown_seq;
    uint32_t shown_top, shown_total;
    int shown_state;
} u;

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    switch (k) {
    case 0:                             /* OLDER: down the list (back in time) */
        log_scroll(LOG_VIS - 1);
        break;
    case 1:                             /* NEWER */
        log_scroll(-(LOG_VIS - 1));
        break;
    case 2:
        u.exit();
        break;
    default:
        break;
    }
}

static lv_obj_t *key(lv_obj_t *root, int i, int x, const char *label)
{
    lv_obj_t *box = ui_box(root, x, UI_PAGE_RETURN_Y, KEY_W, KEY_H);

    ui_tile_style(box, UI_TILE_NORMAL);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    u.key_lbl[i] = ui_text(box, &ui_font_semi_14, UI_FG, label);
    lv_obj_center(u.key_lbl[i]);
    return box;
}

void log_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 4;

    memset(&u, 0, sizeof u);
    u.exit = exit;
    u.shown_seq = -1;
    u.shown_state = -1;

    u.head = ui_text(root, &ui_font_semi_14, UI_FG, "DATE      TIME  CALL        FREQ     MODE");
    lv_obj_set_pos(u.head, LEFT, y);
    y += ROW_H + 2;
    for (int i = 0; i < LOG_VIS; i++) {
        u.row[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(u.row[i], LEFT, y + i * ROW_H);
    }
    u.foot = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.foot, LEFT, UI_PAGE_RETURN_Y + 4);

    u.key[2] = key(root, 2, LV_HOR_RES - KEY_W - 6, tr_id(STR_LOGBK_EXIT));
    u.key[1] = key(root, 1, LV_HOR_RES - 2 * KEY_W - 6 - KEY_GAP, tr_id(STR_LOGBK_NEWER));
    u.key[0] = key(root, 0, LV_HOR_RES - 3 * KEY_W - 6 - 2 * KEY_GAP, tr_id(STR_LOGBK_OLDER));
    /* log_start() runs from the app's card_ready (the remote task) */
}

/* a contact into one line: "26-12-20 1210 K2BBB     7.074  FT8  L" */
static void row_text(const struct log_row *r, char *out, int cap)
{
    char marks[4];
    int m = 0;

    if (r->conf & 1)
        marks[m++] = 'Q';               /* a card */
    if (r->conf & 2)
        marks[m++] = 'L';               /* LoTW */
    if (r->conf & 4)
        marks[m++] = 'E';               /* eQSL */
    marks[m] = 0;

    if (r->freq_hz)
        lv_snprintf(out, cap, "%02lu-%02lu-%02lu %02lu%02lu %-10s %lu.%03lu %-4s %s",
                    (unsigned long)(r->date / 10000 % 100), (unsigned long)(r->date / 100 % 100),
                    (unsigned long)(r->date % 100), (unsigned long)(r->time / 10000),
                    (unsigned long)(r->time / 100 % 100), r->call,
                    (unsigned long)(r->freq_hz / 1000000u), (unsigned long)(r->freq_hz / 1000u % 1000u),
                    r->mode, marks);
    else
        lv_snprintf(out, cap, "%02lu-%02lu-%02lu %02lu%02lu %-10s %-8s %-4s %s",
                    (unsigned long)(r->date / 10000 % 100), (unsigned long)(r->date / 100 % 100),
                    (unsigned long)(r->date % 100), (unsigned long)(r->time / 10000),
                    (unsigned long)(r->time / 100 % 100), r->call, "", r->mode, marks);
}

void log_ui_update(void)
{
    struct log_snap s;
    char t[96];

    log_snap_get(&s);
    if (s.state == u.shown_state && s.top == u.shown_top && s.total == u.shown_total &&
        s.state != LGB_READY)
        return;

    for (int i = 0; i < LOG_VIS; i++) {
        if (s.state == LGB_READY && (uint32_t)i < s.n) {
            row_text(&s.page[i], t, sizeof t);
            lv_label_set_text(u.row[i], t);
        } else {
            lv_label_set_text(u.row[i], "");
        }
    }

    switch (s.state) {
    case LGB_READING:
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_READING));
        break;
    case LGB_NOLOG:
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_EMPTY));
        break;
    case LGB_NOMEM:
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_NOMEM));
        break;
    case LGB_ERROR:
        lv_label_set_text(u.foot, s.err);
        break;
    case LGB_READY:
        if (!s.total)
            lv_label_set_text(u.foot, tr_id(STR_LOGBK_EMPTY));
        else {
            lv_snprintf(t, sizeof t, "%lu-%lu / %lu%s", (unsigned long)(s.top + 1),
                        (unsigned long)(s.top + s.n), (unsigned long)s.total,
                        s.truncated ? " +" : "");
            lv_label_set_text(u.foot, t);
        }
        break;
    default:
        lv_label_set_text(u.foot, "");
        break;
    }
    u.shown_state = s.state;
    u.shown_top = s.top;
    u.shown_total = s.total;
}

void log_ui_closed(void)
{
    log_leaving();
}

void log_ui_main(int steps)
{
    if (steps)
        log_scroll(steps);              /* a detent a contact */
}

int log_ui_back(void)
{
    return 0;                           /* no sub-view: EXIT leaves the app */
}
