/* MENU > PACKET > WL GW: see wlgw_ui.h. Receive only: TUNE sets
 * the receiver (kit_rx_tune), nothing here keys. */
#include "FreeRTOS.h"
#include "task.h"
#include "dig_cfg2.h"
#include "dig_ui.h"
#include "gps.h"
#include "heap_room.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "kit_wifi.h"
#include "lang.h"
#include "lib.h"
#include "maiden.h"
#include "kit_station.h"
#include "popup.h"
#include "settings.h"
#include "theme.h"
#include "timeset.h"
#include "wl_msg.h"
#include "wlgw_run.h"
#include "wlgw_ui.h"

#define INFO_X  6
#define INFO_W  (DIG_UI_KEYS_X - 12)
#define LINE_H  20
#define LIST_Y  46
#define ROW_H   20
#define KEYS    5
#define LOOK_MS 30000                   /* the position looked at again (and the list searched) */

enum { V_LIST, V_SETUP };
enum { POS_NONE, POS_GPS, POS_GRID };

/* the list's filters: saved in the settings (dig_cfg2.h), read when the
 * page opens. MODE goes on after fams[] through the other modems of the
 * list, by name (other[0] set: that one); those are not saved */
static int band_i, fam_i;
static char other[SBX_WLGW_MODEM];

static const struct { uint16_t name; uint32_t mask; } bands[] = {
    { STR_WLGW_BAND, 0 },          /* all bands */
    { STR_WLGW_80M, SBX_WLGW_BAND_80M },
    { STR_WLGW_40M, SBX_WLGW_BAND_40M },
    { STR_WLGW_30M, SBX_WLGW_BAND_30M },
    { STR_WLGW_20M, SBX_WLGW_BAND_20M },
    { STR_WLGW_17M, SBX_WLGW_BAND_17M },
    { STR_WLGW_15M, SBX_WLGW_BAND_15M },
    { STR_WLGW_10M, SBX_WLGW_BAND_10M },
    { STR_WLGW_2M, SBX_WLGW_BAND_2M },
    { STR_WLGW_70CM, SBX_WLGW_BAND_70CM },
};
static const struct { const char *name; uint32_t mask; } fams[] = {
    { 0, 0 },
    { "ARDOP", 1u << SBX_WLGW_ARDOP },
    { "PACTOR", 1u << SBX_WLGW_PACTOR },
    { "VARA", (1u << SBX_WLGW_VARA_HF) | (1u << SBX_WLGW_VARA_FM) },
    { "PACKET", (1u << SBX_WLGW_PACKET) | (1u << SBX_WLGW_ROBUST_PACKET) },
};
static const int hours_steps[] = { 12, 24, 48, 72, 168, 720 };

_Static_assert(DIG_CFG2_WLGW_BANDS == (int)(sizeof bands / sizeof bands[0]), "dig_cfg2 keeps every BAND");
_Static_assert(DIG_CFG2_WLGW_FAMS == (int)(sizeof fams / sizeof fams[0]), "dig_cfg2 keeps every MODE");

static void filters_save(void)
{
    struct dig_cfg2 c;

    dig_cfg2_load(&c);
    c.wlgw.band_i = band_i;
    c.wlgw.fam_i = fam_i;
    dig_cfg2_store(&c);
}

/* MODE: the next of fams[], then of the list's other modems, then all */
static void mode_next(void)
{
    char t[SBX_WLGW_MODEM];
    int i = 0;

    if (!other[0] && ++fam_i < (int)(sizeof fams / sizeof fams[0]))
        return;
    fam_i = 0;
    if (other[0]) {
        while (!wlgw_other(i, t) && strcmp(t, other))
            i++;
        i++;                            /* past it (or past the end: a new list without it) */
    }
    if (wlgw_other(i, other))
        other[0] = 0;
}

static struct {
    lv_obj_t *root, *line[2], *list, *key_l[KEYS], *kbd_panel, *kbd_ta;
    void (*exit)(void);
    int top, built, open, view, dirty, pos, waiting, rows;
    uint32_t looked, list_gen;
    int32_t lat, lon;
    char grid[7];
    struct wlgw_status shown;
    struct sbx_wlgw r[WLGW_N];
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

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
    return wl_unix_from(y, mo, d, hh, mm) + (uint32_t)ss;
}

/* where the radio is (e7): POS_GPS, POS_GRID (the square's middle), POS_NONE */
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
    memcpy(u.grid, s.ft8_grid, 6);
    u.grid[6] = 0;
    if (strlen(u.grid) < 4 || maiden_pos(u.grid, &la, &lo))
        return POS_NONE;
    *lat = la * 10;
    *lon = lo * 10;
    return POS_GRID;
}

static void search(void)
{
    struct wlgw_query q;

    memset(&q, 0, sizeof q);
    u.pos = position(&q.lat_e7, &q.lon_e7);
    u.looked = now_ms();
    if (u.pos == POS_NONE) {
        u.dirty = 1;
        return;
    }
    q.band_mask = bands[band_i].mask;
    q.family_mask = other[0] ? 1u << SBX_WLGW_OTHER : fams[fam_i].mask;
    memcpy(q.modem, other, sizeof q.modem);
    q.now_unix = utc_now();
    q.public_only = 1;
    if (!wlgw_ask_query(&q))
        u.waiting = WG_QUERY;
}

static int wifi_up(void)
{
    struct kit_net n;

    kit_net_get(&n);
    return n.joined;                    /* with an address */
}

/* ------------------------------------------------------------ the keyboard (the key) */

static void close_kbd(void)
{
    if (u.kbd_panel)
        lv_obj_delete_async(u.kbd_panel);
    u.kbd_panel = u.kbd_ta = 0;
}

static void on_key_typed(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY && u.kbd_ta) {
        const char *t = lv_textarea_get_text(u.kbd_ta);

        if (!wlgw_ask_save(t, u.shown.auto_refresh, u.shown.hours))
            u.waiting = WG_SAVE;
    }
    if (u.kbd_ta)
        lv_textarea_set_text(u.kbd_ta, "");     /* LVGL's copy of it gone */
    close_kbd();
    u.dirty = 1;
}

static void open_key_kbd(void)
{
    lv_obj_t *kb;
    int ph = lv_obj_get_height(u.root) - u.top - 4;

    close_kbd();
    u.kbd_panel = ui_box(u.root, 0, u.top, LV_HOR_RES, ph);
    ui_panel_style(u.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.kbd_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(ui_text(u.kbd_panel, &ui_font_semi_14, UI_DIM, tr(STR_WLGW_KEY_LINE)), 10, 4);
    u.kbd_ta = lv_textarea_create(u.kbd_panel);
    lv_textarea_set_one_line(u.kbd_ta, true);
    lv_textarea_set_password_mode(u.kbd_ta, true);
    lv_textarea_set_max_length(u.kbd_ta, WL_KEY_MAX);
    lv_obj_set_size(u.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(u.kbd_ta, 10, 24);
    kb = lv_keyboard_create(u.kbd_panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, u.kbd_ta);
    lv_obj_add_event_cb(kb, on_key_typed, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_key_typed, LV_EVENT_CANCEL, 0);
}

/* ------------------------------------------------------------ keys */

/* a row: the receiver to its dial frequency */
static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e), mode;
    const struct sbx_wlgw *g;
    char t[96];

    if (i < 0 || i >= u.rows)
        return;
    g = &u.r[i];
    mode = g->family == SBX_WLGW_VARA_FM || (g->flags & SBX_WLGW_F_FM) ||
                   (g->family == SBX_WLGW_PACKET && g->dial_hz > 30000000u) ? KIT_FM : KIT_USB;
    if (!g->dial_hz || kit_rx_tune(KIT_RX_MAIN, g->dial_hz, mode)) {    /* the receiver only: TUNE never keys */
        kit_note(tr(STR_WLGW_CANNOT_TUNE));
        return;
    }
    lv_snprintf(t, sizeof t, tr(STR_WLGW_TUNED), g->call, (unsigned)(g->dial_hz / 1000), (unsigned)(g->dial_hz % 1000),
                mode == KIT_FM ? "FM" : "USB");
    kit_note(t);
}

/* a row held: the gateway's station (a tap tunes) */
static int pick_row(intptr_t i, struct stn_open *o)
{
    if (i < 0 || i >= u.rows)
        return 0;
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", u.r[i].call);
    return 1;
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (!u.open)
        return;
    if (u.view == V_LIST) {
        switch (k) {
        case 0:
            band_i = (band_i + 1) % (int)(sizeof bands / sizeof bands[0]);
            filters_save();
            search();
            break;
        case 1:
            mode_next();
            filters_save();
            search();
            break;
        case 2:
            if (u.shown.job == WG_REFRESH)
                wlgw_ask_stop();
            else if (!wlgw_ask_refresh(utc_now()))
                u.waiting = WG_REFRESH;
            break;
        case 3:
            if (!wlgw_ask_import(utc_now()))
                u.waiting = WG_IMPORT;
            break;
        case 4:
            u.view = V_SETUP;
            break;
        }
    } else {
        int h = 0;

        switch (k) {
        case 0:
            open_key_kbd();
            break;
        case 1:
            if (!wlgw_ask_save(0, !u.shown.auto_refresh, u.shown.hours))
                u.waiting = WG_SAVE;
            break;
        case 2:
            for (unsigned i = 0; i < sizeof hours_steps / sizeof hours_steps[0]; i++)
                if (hours_steps[i] > u.shown.hours) {
                    h = hours_steps[i];
                    break;
                }
            if (!wlgw_ask_save(0, u.shown.auto_refresh, h ? h : hours_steps[0]))
                u.waiting = WG_SAVE;
            break;
        case 3:
            if (!wlgw_ask_save("", u.shown.auto_refresh, u.shown.hours))     /* the key forgotten */
                u.waiting = WG_SAVE;
            break;
        case 4:
            u.view = V_LIST;
            break;
        }
    }
    u.dirty = 1;
}

int wlgw_ui_back(void)
{
    if (u.kbd_panel) {                  /* the key's keyboard: nothing taken */
        if (u.kbd_ta)
            lv_textarea_set_text(u.kbd_ta, "");     /* LVGL's copy of it gone */
        close_kbd();
        u.dirty = 1;
        return 1;
    }
    if (u.view != V_LIST) {
        u.view = V_LIST;
        u.dirty = 1;
        return 1;
    }
    return 0;
}

const char *wlgw_ui_page_name(void)
{
    return u.built && u.view == V_SETUP ? "WLGW SETUP" : "WLGW";
}

void wlgw_ui_setup(void)
{
    if (!u.built || !u.open)            /* no memory for the list: the page says so */
        return;
    u.view = V_SETUP;
    u.dirty = 1;
}

int wlgw_ui_in_setup(void)
{
    return u.built && u.view == V_SETUP;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (!wlgw_ui_back() && u.exit)
        u.exit();
}

static void key(int i, int y)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, 33);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    u.key_l[i] = ui_text(k, &ui_font_semi_14, UI_FG, "");
    lv_obj_align(u.key_l[i], LV_ALIGN_CENTER, 0, 0);
}

void wlgw_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *r;
    struct dig_cfg2 c;

    dig_cfg2_load(&c);
    band_i = c.wlgw.band_i;
    fam_i = c.wlgw.fam_i;
    other[0] = 0;
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;
    for (int i = 0; i < 2; i++) {
        u.line[i] = ui_text(root, i ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(u.line[i], INFO_X, top + 2 + i * LINE_H);
        lv_obj_set_width(u.line[i], INFO_W);
        lv_label_set_long_mode(u.line[i], LV_LABEL_LONG_CLIP);
    }
    u.list = ui_box(root, 2, top + LIST_Y, DIG_UI_KEYS_X - 8, LV_VER_RES - UI_PAGE_TOP - top - LIST_Y - 4);
    lv_obj_add_flag(u.list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(u.list, LV_DIR_VER);
    for (int i = 0; i < KEYS; i++)
        key(i, top + 4 + i * 36);
    r = ui_box(root, DIG_UI_KEYS_X, UI_PAGE_RETURN_Y, DIG_UI_KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(r, UI_TILE_NORMAL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(r);
    u.open = !wlgw_open();
    u.waiting = u.open ? WG_LOAD : 0;
    u.built = 1;
    u.dirty = 1;
    wlgw_ui_update();
}

/* ------------------------------------------------------------ drawing */

static const char *fam_name(const struct sbx_wlgw *g, char *t, int size)
{
    static const char *const f[] = { "Packet", "Pactor", "ARDOP", "VARA", "VARA FM", "RPacket", "WINMOR", "?" };
    const char *n = (unsigned)g->family < SBX_WLGW_OTHER ? f[g->family] : g->modem[0] ? g->modem : "?";

    if ((g->family == SBX_WLGW_ARDOP || g->family == SBX_WLGW_VARA_HF || g->family == SBX_WLGW_PACTOR ||
         g->family == SBX_WLGW_OTHER) && g->param > 0)
        lv_snprintf(t, size, "%s %d", n, (int)g->param);
    else
        lv_snprintf(t, size, "%s", n);
    return t;
}

static void rows_draw(void)
{
    char t[112], f[24];
    int n = 0;

    lv_obj_clean(u.list);
    for (; n < WLGW_N && !wlgw_get(n, &u.r[n]); n++) {
        const struct sbx_wlgw *g = &u.r[n];
        lv_obj_t *row = ui_box(u.list, 0, n * ROW_H, DIG_UI_KEYS_X - 14, ROW_H), *l;

        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, ui_c(0x34445C), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)n);
        stn_touch(row, STN_HOLD, pick_row, n);
        lv_snprintf(t, sizeof t, "%-10s %4u.%03u %-10s %5u km %3d", g->call, (unsigned)(g->freq_hz / 1000000),
                    (unsigned)(g->freq_hz / 1000 % 1000), fam_name(g, f, sizeof f), (unsigned)(g->dist_m / 1000),
                    (int)g->bearing);
        l = ui_text(row, &ui_font_semi_14, UI_FG, t);
        lv_obj_set_width(l, DIG_UI_KEYS_X - 18);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
        lv_obj_set_pos(l, 2, 1);
    }
    u.rows = n;
    if (!n && u.shown.have_list)
        lv_obj_set_pos(ui_text(u.list, &ui_font_semi_14, UI_DIM, tr(STR_WLGW_NONE_NEAR)), 2, 2);
}

static void keys_draw(const struct wlgw_status *s)
{
    char t[24];

    if (u.view == V_LIST) {
        lv_label_set_text(u.key_l[0], tr_id(bands[band_i].name));
        lv_obj_set_style_text_font(u.key_l[1], strlen(other) > 8 ? &ui_font_semi_12 : &ui_font_semi_14, 0);
        lv_label_set_text(u.key_l[1], other[0] ? other : fams[fam_i].name ? fams[fam_i].name : tr(STR_WLGW_MODE));
        lv_label_set_text(u.key_l[2], s->job == WG_REFRESH ? tr(STR_WLGW_STOP) : tr(STR_WLGW_REFRESH));
        lv_label_set_text(u.key_l[3], tr(STR_WLGW_IMPORT));
        lv_label_set_text(u.key_l[4], tr(STR_WLGW_SETUP));
        return;
    }
    lv_label_set_text(u.key_l[0], tr(STR_WLGW_KEY));
    lv_obj_set_style_text_font(u.key_l[1], &ui_font_semi_12, 0);     /* AUTO OFF, inside its key */
    lv_label_set_text(u.key_l[1], s->auto_refresh ? tr(STR_WLGW_AUTO_ON) : tr(STR_WLGW_AUTO_OFF));
    lv_snprintf(t, sizeof t, "%dh", s->hours);
    lv_label_set_text(u.key_l[2], t);
    lv_label_set_text(u.key_l[3], tr(STR_WLGW_FORGET));
    lv_label_set_text(u.key_l[4], tr(STR_WLGW_DONE));
}

static void lines_draw(const struct wlgw_status *s)
{
    char t[160], when[32];
    uint32_t now = utc_now();

    if (!u.open) {
        lv_label_set_text(u.line[0], HEAP_NO_ROOM);
        return;
    }
    if (u.view == V_SETUP) {
        lv_snprintf(t, sizeof t, tr(STR_WLGW_SETUP_LINE), s->key_set ? tr(STR_WLGW_KEY_SET) : tr(STR_WLGW_KEY_NONE),
                    s->auto_refresh ? tr(STR_WLGW_AUTO_ON) : tr(STR_WLGW_AUTO_OFF), s->hours);
        lv_label_set_text(u.line[0], t);
        lv_label_set_text(u.line[1], tr(STR_WLGW_SETUP_NOTE));
        return;
    }
    if (s->job == WG_REFRESH || s->job == WG_IMPORT || s->job == WG_CATALOG)
        lv_snprintf(t, sizeof t, tr(STR_WLGW_WORKING), s->line, (unsigned)(s->bytes / 1024));
    else if (s->line[0] && s->last_job != WG_QUERY && s->last_job != WG_LOAD && s->result != WGR_OK)
        lv_snprintf(t, sizeof t, "%s", s->line);
    else if (u.pos == POS_NONE)
        lv_snprintf(t, sizeof t, "%s", tr(STR_WLGW_NO_POS));
    else
        lv_snprintf(t, sizeof t, tr(STR_WLGW_FROM), u.pos == POS_GPS ? tr(STR_WLGW_GPS) : u.grid);
    lv_label_set_text(u.line[0], t);
    lv_obj_set_style_text_color(u.line[0], ui_c(s->result != WGR_OK && s->result != WGR_NOFILE && s->job == WG_NONE ? UI_AMBER : UI_FG), 0);
    if (!s->have_list) {
        lv_label_set_text(u.line[1], tr(STR_WLGW_NO_LIST));
        return;
    }
    wl_date_text(when, sizeof when, s->fetched);
    if (s->fetched && now >= s->fetched)
        lv_snprintf(t, sizeof t, tr(STR_WLGW_AGE), when, (unsigned)((now - s->fetched) / 3600),
                    s->source == 2 ? tr(STR_WLGW_SRC_CAT) : tr(STR_WLGW_SRC_WEB), s->total);
    else
        lv_snprintf(t, sizeof t, tr(STR_WLGW_AGE_UNKNOWN), when[0] ? when : "?",
                    s->source == 2 ? tr(STR_WLGW_SRC_CAT) : tr(STR_WLGW_SRC_WEB), s->total);
    lv_label_set_text(u.line[1], t);
}

void wlgw_ui_update(void)
{
    struct wlgw_status s;

    if (!u.built)
        return;
    wlgw_status(&s);
    if (u.waiting && s.job == WG_NONE && s.last_job == u.waiting) {
        int w = u.waiting;

        u.waiting = 0;
        if (w == WG_LOAD || ((w == WG_REFRESH || w == WG_IMPORT) && s.result == WGR_OK))
            search();                   /* the list (again) */
        else if (w == WG_QUERY) {
            u.list_gen++;
            u.dirty = 1;
        } else if (w != WG_SAVE || s.result != WGR_OK)
            kit_note(s.result == WGR_OK ? tr(STR_WLGW_SAVED) : s.line);
        if ((w == WG_REFRESH || w == WG_IMPORT) && s.result == WGR_OK) {
            char t[64];

            lv_snprintf(t, sizeof t, tr(STR_WLGW_GOT), s.gateways);
            kit_note(t);
        }
    }
    if (u.open && !u.waiting && s.job == WG_NONE) {
        if (now_ms() - u.looked > LOOK_MS && s.last_job != WG_NONE)
            search();                   /* moved, or the grid set meanwhile */
        else if (wlgw_due(&s, utc_now(), wifi_up()) && !wlgw_ask_refresh(utc_now()))
            u.waiting = WG_REFRESH;     /* the automatic refresh (OFF unless set) */
    }
    if (u.dirty || memcmp(&s, &u.shown, sizeof s)) {
        int redraw = u.dirty && u.waiting == 0;

        u.dirty = 0;
        u.shown = s;
        if (redraw || s.n != u.rows)
            rows_draw();
        lines_draw(&s);
        keys_draw(&s);
    }
}

void wlgw_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    u.kbd_panel = u.kbd_ta = 0;
    if (u.open)
        wlgw_close();
    u.open = 0;
}
