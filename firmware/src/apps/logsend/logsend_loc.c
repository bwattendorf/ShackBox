/* LOG SEND, step 5: where the contacts were made from (B5.4). The places
 * are the logbook's (app/log_locs.h, LOCS.TXT); what is not known yet is
 * put there for a start: the grid from the GPS, else the one of SET > My
 * Station, the zones from the state, else the entity's own. The operator
 * looks it over and takes it. Nothing of it is logged. */
#include "gps.h"
#include "dxcc.h"
#include "entry.h"
#include "lib.h"
#include "log_locs.h"
#include "logsend_in.h"
#include "logsend_job.h"
#include "settings.h"
#include "theme.h"

enum { FROM_CARD, FROM_GPS, FROM_STATION, TYPED };     /* the grid shown is */

static struct {
    struct log_loc list[LOG_LOCS_MAX], now;
    int n;
    int32_t dxcc;
    uint8_t grid_from;
    uint8_t zones_mine;                 /* the zones are a guess of ours: another state moves them */
} s;

static void load(void *arg)
{
    *(int *)arg = log_locs_load(s.list);
}

static void save(void *arg)
{
    *(int *)arg = log_locs_save(s.list, s.n);
}

/* the zones not known yet, from the state or the entity */
static void guess_zones(void)
{
    uint8_t cq = 0, itu = 0;
    char cont[3];

    if (!s.zones_mine && (s.now.cqz || s.now.ituz))
        return;
    if (!log_loc_state_zones(s.dxcc, s.now.state, &cq, &itu) && !log_loc_state_kind(s.dxcc) && s.dxcc > 0)
        dxcc_about((uint16_t)s.dxcc, cont, &cq);
    s.now.cqz = cq;
    s.now.ituz = itu;
    s.zones_mine = 1;
}

static void guess_grid(void)
{
    char g[8] = "", mine[sizeof ((struct settings *)0)->ft8_grid];

    if (s.now.grid[0])
        return;
    gps_grid(g);
    s.grid_from = FROM_GPS;
    if (!g[0]) {
        SETTINGS_FIELD(ft8_grid, &mine);
        mine[sizeof mine - 1] = 0;
        strcpy(g, mine);
        s.grid_from = FROM_STATION;
    }
    if (!log_loc_set_grid(&s.now, g) || !s.now.grid[0])
        s.grid_from = TYPED;
}

/* the place named @name taken up: the card's, or a new one */
static void take(const char *name)
{
    int i = log_locs_find(s.list, s.n, name);

    s.zones_mine = 0;
    if (i >= 0) {
        s.now = s.list[i];
        s.grid_from = FROM_CARD;
        if (!log_loc_state_kind(s.dxcc))
            s.now.state[0] = s.now.county[0] = 0;       /* an entity without them */
    } else {
        memset(&s.now, 0, sizeof s.now);
        if (!log_loc_set_name(&s.now, name))
            log_loc_set_name(&s.now, "Home");
        if (s.dxcc == 6)
            log_loc_set_state(&s.now, "AK", s.dxcc);
        if (s.dxcc == 110)
            log_loc_set_state(&s.now, "HI", s.dxcc);
    }
    guess_grid();
    guess_zones();
}

void ls_loc_start(int32_t dxcc)
{
    int n = 0;

    memset(&s, 0, sizeof s);
    s.dxcc = dxcc;
    if (ls_on_card(load, &n) || n < 0) {
        ls_why(T(WHY_LOCS_READ));
        n = 0;
    }
    s.n = n;
    take(n ? s.list[0].name : "Home");
}

void ls_loc_forget(void)
{
    memset(&s, 0, sizeof s);
}

int ls_loc_save(char *name, int size)
{
    int r = -1;

    if (log_locs_put(s.list, &s.n, &s.now)) {
        ls_why(T(WHY_LOCS_FULL));
        return -1;
    }
    if (ls_on_card(save, &r) || r) {
        ls_why(T(WHY_LOCS_WRITE));
        return -1;
    }
    format(name, size, "%s", s.now.name);
    return 0;
}

/* ------------------------------------------------------------ the fields */

static void taken(int ok)
{
    if (!ok)
        ls_why(T(WHY_LOC_BAD));
    ls_again();
}

static void name_in(const char *t)
{
    if (t[0])
        take(t);
    taken(t[0] != 0);
}

static void grid_in(const char *t)
{
    int ok = log_loc_set_grid(&s.now, t);

    if (ok)
        s.grid_from = TYPED;
    taken(ok);
}

static void state_in(const char *t)
{
    int ok = log_loc_set_state(&s.now, t, s.dxcc);

    if (ok)
        guess_zones();
    taken(ok);
}

static void county_in(const char *t)
{
    taken(log_loc_set_county(&s.now, t));
}

static void cqz_in(const char *t)
{
    s.zones_mine = 0;
    taken(log_loc_set_cqz(&s.now, t));
}

static void ituz_in(const char *t)
{
    s.zones_mine = 0;
    taken(log_loc_set_ituz(&s.now, t));
}

static void iota_in(const char *t)
{
    taken(log_loc_set_iota(&s.now, t));
}

/* a place sends nothing: the web keyboard's ENT may take these */
static void on_name(lv_event_t *e)
{
    ui_entry_open(T(LOC_NAME), UI_ENTRY_CALL, "", LOG_LOC_NAME - 1, name_in);
    ui_entry_web_enter_ok();
}

static void on_grid(lv_event_t *e)
{
    ui_entry_open(T(LOC_GRID), UI_ENTRY_CALL, "", 6, grid_in);
    ui_entry_web_enter_ok();
}

static void on_state(lv_event_t *e)
{
    ui_entry_open(log_loc_state_kind(s.dxcc) == LOG_LOC_PROVINCE ? T(LOC_PROVINCE) : T(LOC_STATE), UI_ENTRY_CALL,
                  "", 2, state_in);
    ui_entry_web_enter_ok();
}

static void on_county(lv_event_t *e)
{
    ui_entry_open(T(LOC_COUNTY), UI_ENTRY_CALL, "", UI_ENTRY_MAX, county_in);
    ui_entry_web_enter_ok();
}

static void on_cqz(lv_event_t *e)
{
    ui_entry_open(T(LOC_CQZ), UI_ENTRY_DIGITS, "", 2, cqz_in);
    ui_entry_web_enter_ok();
}

static void on_ituz(lv_event_t *e)
{
    ui_entry_open(T(LOC_ITUZ), UI_ENTRY_DIGITS, "", 2, ituz_in);
    ui_entry_web_enter_ok();
}

static void on_iota(lv_event_t *e)
{
    ui_entry_open("IOTA", UI_ENTRY_CALL, "", 6, iota_in);
    ui_entry_web_enter_ok();
}

static void on_gps(lv_event_t *e)
{
    char g[8] = "";

    gps_grid(g);
    if (g[0] && log_loc_set_grid(&s.now, g))
        s.grid_from = FROM_GPS;
    else
        ls_why(T(WHY_NO_FIX));
    ls_again();
}

/* ------------------------------------------------------------ the screen */

/* a field: its name small over its value, the whole of it the key */
static void field(int x, int y, int w, const char *name, const char *value, lv_event_cb_t cb)
{
    lv_obj_t *k = ls_key(x, y, w, 36, "", cb, 0), *l;

    l = ui_text(k, &ui_font_semi_10, UI_DIM, name);
    lv_obj_set_pos(l, 6, 3);
    l = ui_text(k, &ui_font_semi_14, value[0] ? UI_FG : UI_DIM, value[0] ? value : "--");
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, w - 12, lv_font_get_line_height(&ui_font_semi_14));
    lv_obj_set_pos(l, 6, 16);
}

static const char *grid_note(void)
{
    if (!s.now.grid[0])
        return T(LOC_GRID_NONE);
    switch (s.grid_from) {
    case FROM_GPS:     return T(LOC_GRID_GPS);
    case FROM_STATION: return T(LOC_GRID_STATION);
    default:           return "";
    }
}

void ls_loc_build(void (*done)(lv_event_t *e))
{
    int y = ls_top() + 24, kind = log_loc_state_kind(s.dxcc);
    char cq[4] = "", itu[4] = "";

    ls_title(T(LOC_TITLE), 5);
    field(4, y, 186, T(LOC_NAME), s.now.name, on_name);
    field(194, y, 96, T(LOC_GRID), s.now.grid, on_grid);
    ls_key(294, y, 88, 36, T(LOC_FROM_GPS), on_gps, 0);
    ls_key(LS_KEY_X, y, LS_KEY_W, 36, T(KEY_SAVE), done, 0);
    y += 40;
    if (kind) {
        field(4, y, 96, kind == LOG_LOC_PROVINCE ? T(LOC_PROVINCE) : T(LOC_STATE), s.now.state, on_state);
        if (s.dxcc != 1)                /* LoTW asks no county of Canada */
            field(104, y, 186, T(LOC_COUNTY), s.now.county, on_county);
        y += 40;
    }
    if (s.now.cqz)
        format(cq, sizeof cq, "%u", s.now.cqz);
    if (s.now.ituz)
        format(itu, sizeof itu, "%u", s.now.ituz);
    field(4, y, 96, T(LOC_CQZ), cq, on_cqz);
    field(104, y, 96, T(LOC_ITUZ), itu, on_ituz);
    field(204, y, 86, "IOTA", s.now.iota, on_iota);
    y += 40;
    y = ls_why_line(y, LS_LEFT_W);
    if (grid_note()[0])
        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_DIM, grid_note());
    if (kind && !s.now.state[0])
        y = ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_AMBER, T(LOC_NO_STATE));
    ls_para(4, y, LS_LEFT_W, &ui_font_semi_10, UI_DIM, T(LOC_CHECK));
}
