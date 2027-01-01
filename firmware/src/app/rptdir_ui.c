/* MENU > DV > RPT DIR: see rptdir_ui.h. Receive only. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "cp_tune.h"
#include "dig_cfg.h"
#include "dig_ui.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "maiden.h"
#include "mem_extra.h"
#include "memory.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "popup.h"
#include "radio.h"
#include "rptdir.h"
#include "rptdir_file.h"
#include "rptdir_ui.h"
#include "rptlist.h"
#include "sd_paths.h"
#include "settings.h"
#include "theme.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define ROW_H    18
#define ROWS     8
#define LIST_Y   40                     /* under the info line and the column heads */
#define SEL_BG   0x0E6A80               /* the row picked, as MEMORY's */
#define LOOK_MS  5000                   /* how often the position is looked at */
#define MOVING_CMS 200                  /* AHEAD: the course only above 2 m/s (7 km/h) */

/* kept in the settings file (app/dig_cfg.h, bytes 720..722) and read
 * again when the page opens */
static int range_i = 1;                 /* 50 km */
static int band_i;                      /* all */
static int ahead;
_Static_assert(RPTDIR_N_RANGES == DIG_CFG_RPT_RANGES && RPTDIR_N_BANDS == DIG_CFG_RPT_BANDS,
               "dig_cfg.h keeps what this page can take");

/* RANGE, BAND and AHEAD into the settings (saved a few seconds later) */
static void save_cfg(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.rptdir.range_i = range_i;
    d.rptdir.band_i = band_i;
    d.rptdir.ahead = ahead;
    dig_cfg_store(&d);
}

enum { POS_NONE, POS_GPS, POS_GRID };

static struct {
    lv_obj_t *root, *info, *heads, *row[ROWS], *row_l[ROWS], *status, *note;
    lv_obj_t *range_val, *band_val, *ahead_val;
    void (*exit)(void);
    struct rptdir_answer *a;            /* the answer shown: the page's memory; 0 none */
    int built, first, picked, dirty, have;
    int state_shown, asked;
    int pos;                            /* POS_* of the last search */
    int32_t lat, lon;                   /* e7, of the last search */
    uint32_t looked;
    char grid[5];
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* where the radio is: POS_GPS, POS_GRID (the square's middle) or POS_NONE */
static int position(int32_t *lat, int32_t *lon)
{
    struct settings s;
    int32_t la, lo;

    if (gps.on && gps.fix) {
        *lat = gps.lat_e6 * 10;
        *lon = gps.lon_e6 * 10;
        return POS_GPS;
    }
    settings_get(&s);
    memcpy(u.grid, s.ft8_grid, 4);
    u.grid[4] = 0;
    if (maiden_pos(u.grid, &la, &lo))
        return POS_NONE;
    *lat = la * 10;
    *lon = lo * 10;
    return POS_GRID;
}

/* the file searched again from where the radio is now */
static void search(void)
{
    struct rptdir_ask q;

    u.pos = position(&q.lat_e7, &q.lon_e7);
    u.looked = now_ms();
    u.dirty = 1;
    if (u.pos == POS_NONE)
        return;
    q.max_km = rptdir_range_km(range_i);
    q.band_mask = rptdir_band_mask(band_i);
    q.course_deg = -1;
    q.cone_deg = RPTDIR_CONE;
    if (ahead && u.pos == POS_GPS && gps.course_cdeg >= 0 && gps.speed_cms >= MOVING_CMS)
        q.course_deg = gps.course_cdeg / 100;
    if (rptdir_file_ask(&q))
        return;                         /* one under way: asked again at the next look */
    u.lat = q.lat_e7;
    u.lon = q.lon_e7;
    u.asked = 1;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_range(lv_event_t *e)
{
    (void)e;
    range_i = (range_i + 1) % RPTDIR_N_RANGES;
    save_cfg();
    search();
}

static void on_band(lv_event_t *e)
{
    (void)e;
    band_i = (band_i + 1) % RPTDIR_N_BANDS;
    save_cfg();
    search();
}

static void on_ahead(lv_event_t *e)
{
    (void)e;
    ahead = !ahead;
    save_cfg();
    search();
}

static void on_reload(lv_event_t *e)
{
    (void)e;
    search();
}

static const struct sbx_rpt *picked(void)
{
    return u.a && u.have && u.picked >= 0 && u.picked < u.a->n ? &u.a->r[u.picked] : 0;
}

static void on_save(lv_event_t *e)
{
    const struct sbx_rpt *r = picked();
    struct mem_ch c, old;
    char t[96];

    (void)e;
    if (!r || rpt_mem_of(r, &c) < 0) {
        menu_ui_note(tr(STR_RPTDIR_PICK_FIRST));
        return;
    }
    for (int ch = 0; ch < MEM_N; ch++)
        if (!memory_get(ch, &old)) {
            memory_put(ch, &c);
            lv_snprintf(t, sizeof t, tr(STR_RPTDIR_SAVED), ch + 1);
            menu_ui_note(t);
            return;
        }
    menu_ui_note(tr(STR_RPTDIR_MEMORY_FULL));
}

/* row @k picked and listened to: its output, in its mode */
static void listen(int k)
{
    const struct sbx_rpt *r;
    struct mem_ch c;
    uint32_t hz;
    int mode;
    char t[120], f[16], o[16], g[16];

    u.picked = k;
    u.dirty = 1;
    if (!(r = picked()))
        return;
    rptdir_freq_text(f, sizeof f, r->out_khz);
    if (mem_extra_busy()) {             /* its shift is not for a transmission under way */
        menu_ui_note(tr(STR_CP_TRANSMITTING));
        return;
    }
    /* as MEMORY's channel (memory_ui.c tune_to): off a code plug channel
     * first, then the frequency, then its shift and tone */
    if (rptdir_tune(r, radio_can_tune, &hz, &mode) || !radio_mode_ok(mode, hz) || rpt_mem_of(r, &c) < 0 ||
        cp_tune_leave(hz, mode)) {
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_CANNOT_TUNE), f);
        menu_ui_note(t);
        return;
    }
    radio_request(hz, mode);
    radio_cp_hand = 1;
    if (mem_extra_apply(&c)) {
        menu_ui_note(tr(STR_MEM_SHIFT_NOT_SET));
        return;
    }
    rptdir_offset_text(o, sizeof o, r->offset_khz);
    /* what was set: a tone this radio has not, or one beside a digital mode, is not */
    rptdir_tone_text(g, sizeof g, c.tmode == TONE_TONE ? r->tone_dhz : 0, c.tmode == TONE_DTCS ? r->dcs : 0);
    lv_snprintf(t, sizeof t, tr(STR_RPTDIR_LISTENING), f, rptdir_mode_name(r->mode), o[0] ? o : "-", g[0] ? g : "-");
    menu_ui_note(t);
}

static void on_row(lv_event_t *e)
{
    listen((int)(intptr_t)lv_event_get_user_data(e) + u.first);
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
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, val ? 1 : 7);
    }
    if (val) {
        *val = ui_text(k, &ui_font_semi_12, UI_CYAN, "");
        lv_obj_align(*val, LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    return k;
}

static lv_obj_t *clipped(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void rptdir_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    struct dig_cfg d;

    dig_cfg_load(&d);                   /* RANGE, BAND and AHEAD as last saved */
    range_i = d.rptdir.range_i;
    band_i = d.rptdir.band_i;
    ahead = d.rptdir.ahead;
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.picked = -1;
    u.state_shown = -1;
    u.info = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    u.heads = clipped(root, LIST_X + 6, top + 22, LIST_W - 10, &ui_font_semi_12, UI_DIM);
    lv_label_set_text(u.heads, tr(STR_RPTDIR_HEADS));
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = b;
        u.row_l[i] = clipped(b, 4, 2, LIST_W - 8, &ui_font_semi_12, UI_FG);
    }
    u.status = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 4, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.note = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_RPTDIR_NOTE));
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.note, LIST_W - 8);
    lv_obj_set_pos(u.note, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 20);
    /* AIS's heights, so that all six fit above the screen's bottom */
    key(top + 4, 36, on_range, tr(STR_RPTDIR_RANGE), &u.range_val);
    key(top + 42, 36, on_band, tr(STR_RPTDIR_BAND), &u.band_val);
    key(top + 80, 36, on_ahead, tr(STR_RPTDIR_AHEAD), &u.ahead_val);
    key(top + 118, 30, on_reload, tr(STR_RPTDIR_RELOAD), 0);
    key(top + 150, 30, on_save, tr(STR_RPTDIR_SAVE), 0);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));
    u.a = page_mem_take(sizeof *u.a, "repeater list");
    u.built = 1;
    if (u.a)
        search();
    rptdir_ui_update();
}

static void draw_keys(void)
{
    char t[24];
    uint32_t km = rptdir_range_km(range_i);

    if (km)
        lv_snprintf(t, sizeof t, "%lu km", (unsigned long)km);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_RPTDIR_ANY));
    lv_label_set_text(u.range_val, t);
    lv_label_set_text(u.band_val, band_i ? rptdir_band_name(band_i) : tr(STR_RPTDIR_ALL));
    lv_label_set_text(u.ahead_val, ahead ? tr(STR_RPTDIR_ON) : tr(STR_RPTDIR_OFF));
    lv_obj_set_style_text_color(u.ahead_val, ui_c(ahead ? UI_CYAN : UI_DIM), 0);
}

static void draw_list(void)
{
    char t[120];
    int n = u.a && u.have ? u.a->n : 0;

    if (u.picked >= n)
        u.picked = n - 1;
    if (u.picked >= 0 && u.picked < u.first)
        u.first = u.picked;
    if (u.picked >= u.first + ROWS)
        u.first = u.picked - ROWS + 1;
    if (u.first > (n > ROWS ? n - ROWS : 0))
        u.first = n > ROWS ? n - ROWS : 0;
    for (int i = 0; i < ROWS; i++) {
        int k = u.first + i;

        if (k >= n) {
            lv_label_set_text(u.row_l[i], "");
            lv_obj_set_style_bg_opa(u.row[i], LV_OPA_TRANSP, 0);
            continue;
        }
        rptdir_row(t, sizeof t, &u.a->r[k]);
        lv_label_set_text(u.row_l[i], t);
        lv_obj_set_style_bg_opa(u.row[i], k == u.picked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void draw_info(void)
{
    char t[120];

    if (u.pos == POS_GPS)
        lv_snprintf(t, sizeof t, "%s", tr(STR_RPTDIR_FROM_GPS));
    else if (u.pos == POS_GRID)
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_FROM_GRID), u.grid);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_RPTDIR_NO_POSITION));
    lv_label_set_text(u.info, t);
    lv_obj_set_style_text_color(u.info, ui_c(u.pos == POS_NONE ? UI_AMBER : UI_FG), 0);
}

static void draw_status(int st)
{
    char t[120], p[48];
    int bad = 1;

    sdp_file_path(SDF_REPEATER, p, sizeof p);
    if (!u.a)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (u.pos == POS_NONE)
        t[0] = 0;
    else if (st == RD_BUSY)
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_READING), p), bad = 0;
    else if (st == RD_NOFILE)
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_NO_FILE), p);
    else if (st == RD_EMPTY)
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_EMPTY), p);
    else if (st == RD_BIG)
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_TOO_BIG), p);
    else if (st == RD_NOCARD)
        lv_snprintf(t, sizeof t, "%s", tr(STR_RPTDIR_NO_CARD));
    else if (st == RD_NOMEM)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (st == RD_ERROR || st == RD_NOPOS)
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_CARD_ERROR), p);
    else if (u.have && !u.a->n)
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_NONE), u.a->lines, u.a->errors);
    else if (u.have)
        lv_snprintf(t, sizeof t, tr(STR_RPTDIR_FOUND), u.a->n, u.a->lines, u.a->errors), bad = u.a->errors > 0;
    else
        t[0] = 0, bad = 0;
    lv_label_set_text(u.status, t);
    lv_obj_set_style_text_color(u.status, ui_c(bad ? UI_AMBER : UI_FG), 0);
}

void rptdir_ui_update(void)
{
    int st;

    if (!u.built)
        return;
    st = rptdir_file_state();
    if (u.a && u.asked && st == RD_DONE && !rptdir_file_take(u.a)) {
        u.have = 1;
        u.asked = 0;
        u.picked = u.a->n ? 0 : -1;
        u.first = 0;
        u.dirty = 1;
        st = RD_IDLE;
    } else if (u.asked && st != RD_BUSY && st != RD_DONE) {
        u.asked = 0;                    /* the search failed: said below */
        u.have = 0;
    }
    /* moved a kilometre (or a fix found, or lost): searched again */
    if (u.a && !u.asked && now_ms() - u.looked >= LOOK_MS) {
        int32_t lat, lon;
        int p = position(&lat, &lon);

        u.looked = now_ms();
        if (p != u.pos || (p != POS_NONE && rptdir_moved(u.lat, u.lon, lat, lon)))
            search();
    }
    if (st != u.state_shown || u.dirty) {
        u.state_shown = st;
        draw_info();
        draw_status(st);
    }
    if (u.dirty) {
        u.dirty = 0;
        draw_keys();
        draw_list();
    }
}

void rptdir_ui_dial(int steps)
{
    int n;

    if (!u.built || !steps || !u.a || !u.have || !(n = u.a->n))
        return;
    u.picked += steps;
    u.picked = u.picked < 0 ? 0 : u.picked >= n ? n - 1 : u.picked;
    u.dirty = 1;
}

void rptdir_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    rptdir_file_cancel();               /* a search under way stopped, its memory back */
    if (u.a)
        vPortFree(u.a);
    u.a = 0;
}
