/* The DV SET page: see dv_set_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dv_set.h"
#include "dv_set_ui.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "settings.h"
#include "theme.h"
#include "lang.h"

#define LBL_X   14
#define VAL_X   150
#define KEY_W   70
#define KEY_H   26

/* stock's items with nothing behind them yet, and why */
static const uint16_t not_yet[][2] = {
    { STR_DVSET_RX_CS_SPEED, STR_DVSET_NOT_YET_NO_RX },
    { STR_DVSET_DV_AUTO_DETECT, STR_DVSET_NOT_YET_FM_IS },
    { STR_DVSET_DV_FAST_DATA, STR_DVSET_NOT_YET_VOICE_FRAMES },
};

static struct {
    lv_obj_t *root;
    lv_obj_t *k_sql[3], *k_hist[2], *k_beep[2], *my, *seen;
    void (*exit)(void);
    int sql_shown, hist_shown, beep_shown, my_sql_shown;
    char my_shown[16];
    uint32_t seen_sum;                  /* what the "Received" line was drawn from */
} d;

void dv_set_ui_my(const struct settings *s, char *out, int size)
{
    int n = (int)sizeof s->ft8_call;

    if (size <= 0)
        return;
    if (n > size - 1)
        n = size - 1;
    memcpy(out, s->ft8_call, (size_t)n);
    out[n] = 0;
}

void dv_set_ui_apply(const struct settings *s)
{
    char my[16];

    dv_set_ui_my(s, my, sizeof my);
    dv_set_apply(s->dv_dsql, my);
}

/* ------------------------------------------------------------ the page */

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static void on_sql(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    struct settings s;

    if (i >= DV_DSQL_N) {
        menu_ui_note(tr(STR_DVSET_CODE_SQUELCH_NOT_YET));
        return;
    }
    settings_get(&s);
    s.dv_dsql = (uint8_t)i;
    settings_set(&s);
    dv_set_ui_apply(&s);                /* at once, not at the next second */
}

static void on_hist(lv_event_t *e)
{
    struct settings s;

    settings_get(&s);
    s.dv_rx_latest = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    settings_set(&s);
}

static void on_beep(lv_event_t *e)
{
    struct settings s;

    settings_get(&s);
    s.standby_beep = (uint8_t)(intptr_t)lv_event_get_user_data(e);      /* beep.h beep_over */
    settings_set(&s);
}

static lv_obj_t *key(int x, int y, lv_event_cb_t cb, intptr_t id, const char *name)
{
    lv_obj_t *k = ui_box(d.root, x, y, KEY_W, KEY_H);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    return k;
}

static lv_obj_t *label(int x, int y, const lv_font_t *font, uint32_t colour, const char *t)
{
    lv_obj_t *l = ui_text(d.root, font, colour, t);

    lv_obj_set_pos(l, x, y);
    return l;
}

void dv_set_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 6;
    lv_obj_t *k;

    d.root = root;
    d.exit = exit;
    d.sql_shown = d.hist_shown = d.beep_shown = -1;
    d.my_sql_shown = -1;                /* the MY line drawn the first time */
    d.seen_sum = ~0u;

    label(LBL_X, y + 5, &ui_font_semi_14, UI_DIM, tr(STR_DVSET_DIGITAL_SQL));
    d.k_sql[0] = key(VAL_X, y, on_sql, DV_DSQL_OFF, tr(STR_DVSET_OFF));
    d.k_sql[1] = key(VAL_X + 76, y, on_sql, DV_DSQL_CSQL, tr(STR_DVSET_CSQL));
    k = d.k_sql[2] = ui_box(root, VAL_X + 152, y, KEY_W, KEY_H);
    ui_tile_style(k, UI_TILE_OFF);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_sql, LV_EVENT_CLICKED, (void *)(intptr_t)DV_DSQL_N);
    lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FAINT, tr(STR_DVSET_CODE)));
    label(VAL_X + 228, y + 6, &ui_font_semi_12, UI_FAINT, tr(STR_DVSET_NOT_YET));
    y += 32;

    label(LBL_X, y, &ui_font_semi_14, UI_DIM, tr(STR_DVSET_MY_CALL));
    d.my = label(VAL_X, y, &ui_font_semi_14, UI_FG, "");
    y += 24;

    label(LBL_X, y + 5, &ui_font_semi_14, UI_DIM, tr(STR_DVSET_RX_HISTORY));
    d.k_hist[0] = key(VAL_X, y, on_hist, 0, tr(STR_DVSET_ALL));
    d.k_hist[1] = key(VAL_X + 76, y, on_hist, 1, tr(STR_DVSET_LATEST));
    label(VAL_X + 152, y + 6, &ui_font_semi_12, UI_DIM, tr(STR_DVSET_ONE_LINE_A_CALLER));
    y += 29;

    label(LBL_X, y + 5, &ui_font_semi_14, UI_DIM, tr(STR_DVSET_STANDBY_BEEP));     /* the other's over has ended */
    d.k_beep[0] = key(VAL_X, y, on_beep, 0, tr(STR_DVSET_OFF));
    d.k_beep[1] = key(VAL_X + 76, y, on_beep, 1, tr(STR_DISP_ON));
    y += 30;

    label(LBL_X, y, &ui_font_semi_14, UI_DIM, tr(STR_DVSET_RECEIVED));
    d.seen = label(VAL_X, y + 1, &ui_font_semi_12, UI_FG, "");
    y += 22;

    for (unsigned i = 0; i < sizeof not_yet / sizeof not_yet[0]; i++, y += 15) {
        label(LBL_X, y, &ui_font_semi_12, UI_FAINT, tr_id(not_yet[i][0]));
        label(VAL_X, y, &ui_font_semi_12, UI_FAINT, tr_id(not_yet[i][1]));
    }
    y += 4;
    label(LBL_X, y, &ui_font_semi_12, UI_FAINT, tr(STR_DVSET_BK_EMR_DV_DATA));
    label(LBL_X, y + 15, &ui_font_semi_12, UI_AMBER, tr(STR_DVSET_TX_LOCKED_BENCH_CHECK));

    k = ui_box(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
               UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
    dv_set_ui_update();
}

static void pick_style(lv_obj_t *k, int on)
{
    lv_obj_set_style_bg_color(k, ui_c(on ? UI_SELECT : UI_UNSEL), 0);
}

static int same(const char *a, const char *b)
{
    for (; *a && *a == *b; a++, b++)
        ;
    return *a == *b;
}

void dv_set_ui_update(void)
{
    struct settings s;
    char my[16], t[96];
    uint32_t sum;
    int f1;

    if (!d.root)
        return;
    settings_get(&s);
    if (s.dv_dsql != d.sql_shown) {
        d.sql_shown = s.dv_dsql;
        for (int i = 0; i < DV_DSQL_N; i++)
            pick_style(d.k_sql[i], s.dv_dsql == i);
    }
    if (s.dv_rx_latest != d.hist_shown) {
        d.hist_shown = s.dv_rx_latest;
        pick_style(d.k_hist[0], !s.dv_rx_latest);
        pick_style(d.k_hist[1], s.dv_rx_latest != 0);
    }
    if ((s.standby_beep == 1) != d.beep_shown) {
        d.beep_shown = s.standby_beep == 1;
        pick_style(d.k_beep[0], !d.beep_shown);
        pick_style(d.k_beep[1], d.beep_shown);
    }
    dv_set_ui_my(&s, my, sizeof my);
    if (!same(my, d.my_shown) || s.dv_dsql != d.my_sql_shown) {
        memcpy(d.my_shown, my, sizeof my);
        d.my_sql_shown = s.dv_dsql;
        if (my[0])
            format(t, sizeof t, tr(STR_DVSET_SET_MY_STATION), my);
        else
            format(t, sizeof t, s.dv_dsql ? tr(STR_DVSET_NONE_CSQL_KEEPS_ALL)
                                          : tr(STR_DVSET_NONE_SET_MY_STATION));
        lv_label_set_text(d.my, t);
        lv_obj_set_style_text_color(d.my, ui_c(my[0] ? UI_FG : s.dv_dsql ? UI_AMBER : UI_DIM), 0);
    }
    f1 = dv_rx_seen.flag1;
    sum = dv_rx_seen.headers * 31u + (uint32_t)f1 * 7u + dv_rx_seen.bk * 131u + dv_rx_seen.emr * 1031u +
          dv_rx_seen.muted_calls * 10007u;
    if (sum != d.seen_sum) {
        d.seen_sum = sum;
        if (!dv_rx_seen.headers)
            format(t, sizeof t, tr(STR_DVSET_NO_D_STAR_HEADER));
        else
            format(t, sizeof t, tr(STR_DVSET_HEADERS_LAST_BK_EMR),
                   (unsigned long)dv_rx_seen.headers,
                   (f1 & DV_FLAG_BK) && (f1 & DV_FLAG_EMR) ? tr(STR_DVSET_BK_EMR) : f1 & DV_FLAG_BK ? tr(STR_DVSET_BK)
                   : f1 & DV_FLAG_EMR ? tr(STR_DVSET_EMR) : tr(STR_DVSET_NORMAL),
                   (unsigned long)dv_rx_seen.bk, (unsigned long)dv_rx_seen.emr,
                   (unsigned long)dv_rx_seen.muted_calls);
        lv_label_set_text(d.seen, t);
    }
}

void dv_set_ui_closed(void)
{
    d.root = 0;
}
