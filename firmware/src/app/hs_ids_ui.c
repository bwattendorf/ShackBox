/* DV GW > SETUP > LINKS > IDs: see hs_ids_ui.h */
#include <stdint.h>
#include "hs_ids_ui.h"
#include "ids.h"
#include "ids_make.h"
#include "lang.h"
#include "lib.h"
#include "popup.h"
#include "sd_paths.h"
#include "theme.h"

/* STR_HSI_TEXTS, a line each (one text: ShackBox's own table is full) */
enum { T_TITLE, T_STORED, T_NONE, T_MAKE, T_HOW, T_NOT_LIST, T_FULL, T_CARD, T_BIG, T_CHANGED };

static struct {
    lv_obj_t *panel, *stored, *say, *bar, *key_t;
    struct ids_make_status st;          /* as drawn */
    uint32_t records, stamp;
    int there, drawn;
} u;

/* line @i of the texts into @out */
static const char *text(int i, char *out, int size)
{
    const char *t = tr(STR_HSI_TEXTS), *e;
    int n = 0;

    while (i-- > 0 && (t = strchr(t, '\n')))
        t++;
    if (t) {
        e = strchr(t, '\n');
        n = e ? (int)(e - t) : (int)strlen(t);
        if (n > size - 1)
            n = size - 1;
        memcpy(out, t, (unsigned)n);
    }
    out[n] = 0;
    return out;
}

/* how the last MAKE went, or goes, into @t */
static void state_text(const struct ids_make_status *s, char *t, int size)
{
    char f[64];

    t[0] = 0;
    if (s->state == IDM_BUSY)
        lv_snprintf(t, (unsigned)size, tr(STR_POTA_NEAR_READING), IDS_CSV, s->pct);
    else if (s->state == IDM_STOPPED)
        lv_snprintf(t, (unsigned)size, "%s", tr(STR_PIC_STOPPED));
    else if (s->state == IDM_FAILED)
        switch (s->why) {
        case IDW_NOCARD:  lv_snprintf(t, (unsigned)size, "%s", tr(STR_SD_NO_CARD)); break;
        case IDW_NOFILE:  lv_snprintf(t, (unsigned)size, "%s: %s", IDS_CSV, tr(STR_STN_ST_NOFILE)); break;
        case IDW_MEMORY:  lv_snprintf(t, (unsigned)size, "%s", tr(STR_UPD_E_NOMEM)); break;
        case IDW_FULL:    text(T_FULL, t, size); break;
        case IDW_CHANGED: lv_snprintf(t, (unsigned)size, "%s: %s", IDS_CSV, text(T_CHANGED, f, sizeof f)); break;
        case IDW_BIG:     lv_snprintf(t, (unsigned)size, "%s: %s", IDS_CSV, text(T_BIG, f, sizeof f)); break;
        case IDW_CARD:    text(T_CARD, t, size); break;
        default:          lv_snprintf(t, (unsigned)size, "%s: %s", IDS_CSV, text(T_NOT_LIST, f, sizeof f)); break;
        }
}

static void draw(void)
{
    char t[128], f[64], day[12];
    int busy = u.st.state == IDM_BUSY;

    lv_snprintf(day, sizeof day, "%04u-%02u-%02u", (unsigned)(1980 + (u.stamp >> 25)), (unsigned)(u.stamp >> 21 & 15),
                (unsigned)(u.stamp >> 16 & 31));
    if (u.there > 0)
        lv_snprintf(t, sizeof t, text(T_STORED, f, sizeof f), (unsigned long)u.records, day);
    else if (u.there < 0)
        lv_snprintf(t, sizeof t, "%s: %s", IDS_FILE, tr(STR_STN_ST_BAD));
    else
        text(T_NONE, t, sizeof t);
    lv_label_set_text(u.stored, t);
    lv_obj_set_style_text_color(u.stored, ui_c(u.there > 0 ? UI_GREEN : UI_FG), 0);
    state_text(&u.st, t, sizeof t);
    lv_label_set_text(u.say, t);
    lv_obj_set_style_text_color(u.say, ui_c(u.st.state == IDM_FAILED ? UI_AMBER : UI_CYAN), 0);
    lv_bar_set_value(u.bar, u.st.pct, LV_ANIM_OFF);
    if (busy)
        lv_obj_remove_flag(u.bar, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(u.bar, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(u.key_t, busy ? tr(STR_MEM_CHIRP_CANCEL) : text(T_MAKE, t, sizeof t));
}

static void on_make(lv_event_t *e)
{
    (void)e;
    if (u.st.state == IDM_BUSY)
        ids_make_stop();
    else
        ids_make_start();
    hs_ids_ui_update();
}

static void on_back(lv_event_t *e)
{
    (void)e;
    hs_ids_ui_back();
}

static lv_obj_t *key(int x, int y, int w, lv_event_cb_t cb)
{
    lv_obj_t *b = ui_box(u.panel, x, y, w, UI_POPUP_RETURN_H);

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, 0);
    return b;
}

static lv_obj_t *label(int y, int lines, const lv_font_t *f, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(u.panel, f, colour, t);

    lv_obj_set_pos(l, 10, y);
    lv_obj_set_size(l, LV_HOR_RES - 20, lines * lv_font_get_line_height(f));
    lv_label_set_long_mode(l, lines > 1 ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
    return l;
}

void hs_ids_ui_open(lv_obj_t *root, int top, int h)
{
    int ph = h - top - 4, y = ph - UI_POPUP_RETURN_H - 4;
    char t[200], f[160], where[48], path[32];

    hs_ids_ui_closed();
    u.panel = ui_box(root, 0, top, LV_HOR_RES, ph);
    ui_panel_style(u.panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    label(4, 1, &ui_font_semi_12, UI_DIM, text(T_TITLE, t, sizeof t));
    u.stored = label(24, 1, &ui_font_semi_14, UI_FG, "");
    sdp_path(SDP_CONFIG, SDP_AT_WRITE, path, sizeof path);
    lv_snprintf(where, sizeof where, "%s\\%s", path, IDS_CSV);
    lv_snprintf(t, sizeof t, text(T_HOW, f, sizeof f), where);
    label(48, 3, &ui_font_semi_12, UI_DIM, t);
    u.say = label(y - 40, 1, &ui_font_semi_14, UI_CYAN, "");
    u.bar = lv_bar_create(u.panel);
    lv_obj_set_pos(u.bar, 10, y - 16);
    lv_obj_set_size(u.bar, LV_HOR_RES - 20, 8);
    lv_bar_set_range(u.bar, 0, 100);
    lv_obj_set_style_bg_color(u.bar, ui_c(UI_EDGE), 0);
    lv_obj_set_style_bg_opa(u.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u.bar, ui_c(UI_CYAN), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(u.bar, LV_OPA_COVER, LV_PART_INDICATOR);
    u.key_t = ui_text(key(10, y, 104, on_make), &ui_font_semi_14, UI_FG, "");
    lv_obj_center(u.key_t);
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, y, UI_POPUP_RETURN_W, on_back));
    ids_look();                         /* what is on the card now */
    hs_ids_ui_update();
}

void hs_ids_ui_update(void)
{
    struct ids_make_status s;
    uint32_t records, stamp;
    int there;

    if (!u.panel)
        return;
    memset(&s, 0, sizeof s);
    ids_make_get(&s);
    there = ids_stored(&records, &stamp);
    if (u.drawn && !memcmp(&s, &u.st, sizeof s) && there == u.there && records == u.records && stamp == u.stamp)
        return;
    u.st = s;
    u.there = there;
    u.records = records;
    u.stamp = stamp;
    u.drawn = 1;
    draw();
    lv_obj_center(u.key_t);
}

int hs_ids_ui_back(void)
{
    if (!u.panel)
        return 0;
    lv_obj_delete_async(u.panel);
    hs_ids_ui_closed();
    return 1;
}

void hs_ids_ui_closed(void)
{
    memset(&u, 0, sizeof u);
}
