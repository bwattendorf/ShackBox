/* The NETS page: see nets_ui.h. Three views on the kit's page: the LIST
 * (nets on now, then the next ones, or every net when the time is not yet
 * known), a DETAILS view for one net, and a FILTER view (day and band).
 * A touch on a net opens its details, where TUNE tunes the main receiver
 * to it (receive only, through the kit; nothing is keyed or sent). */
#include "nets_ui.h"
#include "app_kit.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "lang.h"
#include "nets_band.h"
#include "nets_card.h"
#include "nets_view.h"
#include "popup.h"
#include "shackbox_netfinder.h"
#include "theme.h"

#define KEY_W   74
#define KEY_X   (LV_HOR_RES - KEY_W - 4)
#define LIST_W  (KEY_X - 8)
#define LIST_X  4
#define ROWS    5
#define ROW_H   36                      /* a row's pitch (two text lines) */
#define MAX_ENT 48

enum { V_LIST, V_DETAILS, V_FILTER };

struct ent {
    uint8_t is_hdr;
    uint16_t hdr_id;                    /* a str id, when is_hdr */
    int net;                            /* the net's index, when !is_hdr */
    int64_t start;                      /* its meeting's UTC start, 0 untimed */
    uint8_t on;                         /* on now */
};

static struct {
    void (*exit)(void);
    int view;
    int first;                          /* the list's first shown entry */
    int sel;                            /* the net shown in DETAILS */
    struct nets_filter f;
    int count;
    struct ent ent[MAX_ENT];
    char wd_buf[64];                    /* STR_NETS_WD split */
    const char *wd[7];

    lv_obj_t *list, *det, *filt;        /* the three view containers */
    lv_obj_t *hdr;                      /* the list's top line */
    lv_obj_t *row[ROWS], *row_a[ROWS], *row_b[ROWS];
    lv_obj_t *det_title, *det_body[14], *tune_key;
    lv_obj_t *day_key, *band_key, *filt_note;
} u;

/* ---------------------------------------------------------- small helpers */

static void split_wd(void)
{
    const char *s = tr(STR_NETS_WD);
    int n = 0, at = 0;

    while (*s && n < 7) {
        while (*s == ' ')
            s++;
        if (!*s)
            break;
        u.wd[n++] = u.wd_buf + at;
        while (*s && *s != ' ' && at < (int)sizeof u.wd_buf - 1)
            u.wd_buf[at++] = *s++;
        if (at < (int)sizeof u.wd_buf)
            u.wd_buf[at++] = 0;
    }
    while (n < 7)                        /* a short translation: pad */
        u.wd[n++] = "?";
}

static void mhz(uint32_t hz, char *o, int c)
{
    lv_snprintf(o, (uint32_t)c, "%lu.%03lu", (unsigned long)(hz / 1000000u),
                (unsigned long)(hz / 1000u % 1000u));
}

/* a key (a tile) with centred text and a click handler */
static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, void *data)
{
    lv_obj_t *k = ui_box(parent, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, data);
    return k;
}

static lv_obj_t *key_label(lv_obj_t *k, int w, int h, const char *t)
{
    lv_obj_t *l = ui_text(k, &ui_font_bold_16, UI_FG, t);

    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, 0, (h - 18) / 2);
    return l;
}

static void show_view(int v)
{
    u.view = v;
    lv_obj_add_flag(u.list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(u.det, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(u.filt, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(v == V_LIST ? u.list : v == V_DETAILS ? u.det : u.filt, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------------------------------------------------- events */

static void on_return(lv_event_t *e)
{
    (void)e;
    if (!nets_ui_back())
        u.exit();
}

static void on_filter_key(lv_event_t *e)
{
    (void)e;
    show_view(V_FILTER);
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e) + u.first;

    if (i >= 0 && i < u.count && !u.ent[i].is_hdr) {
        u.sel = u.ent[i].net;
        show_view(V_DETAILS);
    }
}

static void on_day(lv_event_t *e)
{
    (void)e;
    /* All -> Today -> Sun .. Sat -> All */
    if (u.f.day == NETS_DAY_ALL)
        u.f.day = NETS_DAY_TODAY;
    else if (u.f.day == NETS_DAY_TODAY)
        u.f.day = 0;
    else if (u.f.day >= 6)
        u.f.day = NETS_DAY_ALL;
    else
        u.f.day++;
    u.first = 0;
}

static void on_band(lv_event_t *e)
{
    (void)e;
    if (u.f.band == NETS_BAND_ALL)
        u.f.band = 0;
    else if (u.f.band >= nets_band_count() - 1)
        u.f.band = NETS_BAND_ALL;
    else
        u.f.band++;
    u.first = 0;
}

static void on_tune(lv_event_t *e)
{
    void *w = nets_card_work();
    struct sbx_net n;
    char t[48], f[16];

    (void)e;
    if (!w || sbx_net_get(w, (uint32_t)u.sel, &n))
        return;
    mhz(n.freq_hz, f, sizeof f);
    if (kit_rx_tune(KIT_RX_MAIN, n.freq_hz, nets_kit_mode(n.mode, n.freq_hz)) == 0) {
        lv_snprintf(t, sizeof t, tr(STR_NETS_TUNED), f, nets_mode_name(n.mode));
        kit_note(t);
    } else {
        kit_note(tr(STR_NETS_OFFBAND));
    }
}

/* ---------------------------------------------------------- building the list */

static void build_entries(void)
{
    void *w = nets_card_work();
    uint32_t now32 = nets_card_now_utc();
    int off = nets_card_offset_min();
    int today = now32 ? nets_weekday_at(now32, off) : -1;
    struct nets_filter f = u.f;
    int c = 0;

    u.count = 0;
    if (!w)
        return;
    if (f.day == NETS_DAY_TODAY && !now32)
        f.day = NETS_DAY_ALL;           /* no clock: "today" is unknown */

    if (!now32) {                       /* untimed: every net that passes */
        int total = sbx_net_count(w);

        u.ent[c].is_hdr = 1;
        u.ent[c].hdr_id = STR_NETS_ALL_NETS;
        c++;
        for (int i = 0; i < total && c < MAX_ENT; i++) {
            struct sbx_net n;

            if (sbx_net_get(w, (uint32_t)i, &n) || !nets_passes(&n, &f, today))
                continue;
            u.ent[c].is_hdr = 0;
            u.ent[c].net = i;
            u.ent[c].start = 0;
            u.ent[c].on = 0;
            c++;
        }
        u.count = c;
        return;
    }

    int32_t idx[16];
    int64_t st[16];
    int n_on = sbx_net_on_now(w, (int64_t)now32, idx, st, 16);
    int hdr_at = -1;

    if (n_on > 16)
        n_on = 16;
    for (int k = 0; k < n_on && c < MAX_ENT; k++) {
        struct sbx_net n;

        if (sbx_net_get(w, (uint32_t)idx[k], &n) || !nets_passes(&n, &f, today))
            continue;
        if (hdr_at < 0) {
            hdr_at = c;
            u.ent[c].is_hdr = 1;
            u.ent[c].hdr_id = STR_NETS_ON_NOW;
            c++;
        }
        u.ent[c].is_hdr = 0;
        u.ent[c].net = idx[k];
        u.ent[c].start = st[k];
        u.ent[c].on = 1;
        c++;
    }

    int32_t uidx[24];
    int64_t ust[24];
    int n_up = sbx_net_upcoming(w, (int64_t)now32, 0, uidx, ust, 24);
    hdr_at = -1;

    for (int k = 0; k < n_up && c < MAX_ENT; k++) {
        struct sbx_net n;

        if (sbx_net_get(w, (uint32_t)uidx[k], &n) || !nets_passes(&n, &f, today))
            continue;
        if (hdr_at < 0) {
            hdr_at = c;
            u.ent[c].is_hdr = 1;
            u.ent[c].hdr_id = STR_NETS_NEXT;
            c++;
        }
        u.ent[c].is_hdr = 0;
        u.ent[c].net = uidx[k];
        u.ent[c].start = ust[k];
        u.ent[c].on = 0;
        c++;
    }
    u.count = c;
}

static void daynote(char *o, int c, int delta)
{
    if (delta > 0)
        lv_snprintf(o, (uint32_t)c, " +1d");
    else if (delta < 0)
        lv_snprintf(o, (uint32_t)c, " -1d");
    else
        o[0] = 0;
}

static void render_row(int i)
{
    int idx = u.first + i;
    lv_obj_t *box = u.row[i], *a = u.row_a[i], *b = u.row_b[i];

    if (idx >= u.count) {
        lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(box, LV_OBJ_FLAG_HIDDEN);
    struct ent *e = &u.ent[idx];
    if (e->is_hdr) {
        lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
        lv_label_set_text(a, tr_id(e->hdr_id));
        lv_obj_set_style_text_color(a, ui_c(UI_DIM), 0);
        lv_label_set_text(b, "");
        return;
    }

    void *w = nets_card_work();
    struct sbx_net n;
    char ta[64], tb[80], f[16], loc[8], utc[8], dn[8];
    int off = nets_card_offset_min();

    if (!w || sbx_net_get(w, (uint32_t)e->net, &n))
        return;
    mhz(n.freq_hz, f, sizeof f);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, ui_c(e->on ? UI_SELECT : UI_PANEL), 0);
    if (e->start) {
        nets_loc_hhmm((uint32_t)e->start, off, loc, sizeof loc);
        nets_utc_hhmm((uint32_t)e->start, utc, sizeof utc);
        daynote(dn, sizeof dn, nets_loc_daydelta((uint32_t)e->start, off));
        lv_snprintf(ta, sizeof ta, "%s  %s", loc, n.name);
        lv_snprintf(tb, sizeof tb, "%s %s  %sZ%s", f, nets_mode_name(n.mode), utc, dn);
    } else {
        char days[40];

        nets_days_text(&n, u.wd, tr(STR_NETS_DAILY), tr(STR_NETS_LAST), days, sizeof days);
        lv_snprintf(ta, sizeof ta, "%s", n.name);
        lv_snprintf(tb, sizeof tb, "%s %s  %s", f, nets_mode_name(n.mode), days);
    }
    lv_label_set_text(a, ta);
    lv_obj_set_style_text_color(a, ui_c(e->on ? UI_GREEN : UI_FG), 0);
    lv_label_set_text(b, tb);
}

/* ---------------------------------------------------------- DETAILS */

static int det_line(char *o, int c, const char *label, const char *val)
{
    return lv_snprintf(o, (uint32_t)c, "%s: %s", label, val);
}

static void zone_text(const struct sbx_net *n, char *o, int c)
{
    switch (n->tz_kind) {
    case SBX_NET_TZ_UTC:
        lv_snprintf(o, (uint32_t)c, "UTC");
        break;
    case SBX_NET_TZ_FIXED: {
        int m = n->tz_value, s = m < 0 ? -1 : 1;

        if (m < 0)
            m = -m;
        lv_snprintf(o, (uint32_t)c, "UTC%c%02d:%02d", s < 0 ? '-' : '+', m / 60, m % 60);
        break;
    }
    case SBX_NET_TZ_NAMED:
        if (sbx_net_zone_name(n->tz_value, o, (uint32_t)c) != 0)
            lv_snprintf(o, (uint32_t)c, "?");
        break;
    case SBX_NET_TZ_RADIO:
    default:
        lv_snprintf(o, (uint32_t)c, "Local");
        break;
    }
}

static void render_details(void)
{
    void *w = nets_card_work();
    struct sbx_net n;
    char line[96], f[16], a[48], tmp[64];
    int off = nets_card_offset_min(), li = 0;
    int64_t start;

    if (!w || sbx_net_get(w, (uint32_t)u.sel, &n))
        return;
    lv_label_set_text(u.det_title, n.name);

    mhz(n.freq_hz, f, sizeof f);
    lv_snprintf(a, sizeof a, "%s MHz  %s", f, nets_mode_name(n.mode));
    det_line(line, sizeof line, tr(STR_NETS_FREQ), a);
    lv_label_set_text(u.det_body[li++], line);

    nets_days_text(&n, u.wd, tr(STR_NETS_DAILY), tr(STR_NETS_LAST), tmp, sizeof tmp);
    det_line(line, sizeof line, tr(STR_NETS_DAYS), tmp);
    lv_label_set_text(u.det_body[li++], line);

    /* the start, in its own zone's HH:MM, and the length */
    lv_snprintf(tmp, sizeof tmp, "%02d:%02d  %u %s", n.start_min / 60, n.start_min % 60,
                (unsigned)n.dur_min, tr(STR_NETS_MIN));
    det_line(line, sizeof line, tr(STR_NETS_TIME), tmp);
    lv_label_set_text(u.det_body[li++], line);

    zone_text(&n, tmp, sizeof tmp);
    det_line(line, sizeof line, tr(STR_NETS_ZONE), tmp);
    lv_label_set_text(u.det_body[li++], line);

    /* next start, local and UTC */
    if (nets_card_now_utc() && sbx_net_next_start(w, (uint32_t)u.sel, (int64_t)nets_card_now_utc(), &start) == 0) {
        char loc[8], utc[8], dn[8];

        nets_loc_hhmm((uint32_t)start, off, loc, sizeof loc);
        nets_utc_hhmm((uint32_t)start, utc, sizeof utc);
        daynote(dn, sizeof dn, nets_loc_daydelta((uint32_t)start, off));
        lv_snprintf(tmp, sizeof tmp, "%s %s  %sZ%s  (%s)", u.wd[nets_weekday_at((uint32_t)start, off)],
                    loc, utc, dn, nets_band_of(n.freq_hz) >= 0 ? nets_band_name(nets_band_of(n.freq_hz)) : "");
        det_line(line, sizeof line, tr(STR_NETS_NEXT_START), tmp);
        lv_label_set_text(u.det_body[li++], line);
    }

    if (n.offset_hz || n.tone_dhz) {
        char ot[48];
        int at = 0;

        if (n.offset_hz) {
            char om[16];

            mhz((uint32_t)(n.offset_hz < 0 ? -n.offset_hz : n.offset_hz), om, sizeof om);
            at += lv_snprintf(ot + at, sizeof ot - at, "%s%s %s", n.offset_hz < 0 ? "-" : "+", om, tr(STR_NETS_OFFSET));
        }
        if (n.tone_dhz)
            lv_snprintf(ot + at, sizeof ot - at, "%s%u.%u", at ? "  " : "", (unsigned)(n.tone_dhz / 10),
                        (unsigned)(n.tone_dhz % 10));
        lv_label_set_text(u.det_body[li++], ot);
    }

    if (n.net_control[0]) {
        det_line(line, sizeof line, tr(STR_NETS_CONTROL), n.net_control);
        lv_label_set_text(u.det_body[li++], line);
    }
    if (n.notes[0]) {
        det_line(line, sizeof line, tr(STR_NETS_NOTES), n.notes);
        lv_label_set_text(u.det_body[li++], line);
    }
    if (n.follow) {
        if (n.remind_min)
            lv_snprintf(line, sizeof line, "%s  (%s %u %s)", tr(STR_NETS_FOLLOWING),
                        tr(STR_NETS_REMIND), (unsigned)n.remind_min, tr(STR_NETS_MIN));
        else
            lv_snprintf(line, sizeof line, "%s", tr(STR_NETS_FOLLOWING));
        lv_label_set_text(u.det_body[li++], line);
    }
    lv_label_set_text(u.det_body[li++], tr(STR_NETS_RX_ONLY));
    for (; li < (int)(sizeof u.det_body / sizeof u.det_body[0]); li++)
        lv_label_set_text(u.det_body[li], "");
}

/* ---------------------------------------------------------- FILTER */

static void render_filter(void)
{
    char t[48];
    const char *dayname;

    if (u.f.day == NETS_DAY_ALL)
        dayname = tr(STR_NETS_ALL);
    else if (u.f.day == NETS_DAY_TODAY)
        dayname = tr(STR_NETS_TODAY);
    else
        dayname = u.wd[u.f.day];
    lv_snprintf(t, sizeof t, "%s: %s", tr(STR_NETS_DAY), dayname);
    lv_label_set_text(lv_obj_get_child(u.day_key, 0), t);
    lv_snprintf(t, sizeof t, "%s: %s", tr(STR_NETS_BAND),
                u.f.band == NETS_BAND_ALL ? tr(STR_NETS_ALL) : nets_band_name(u.f.band));
    lv_label_set_text(lv_obj_get_child(u.band_key, 0), t);
}

/* ---------------------------------------------------------- build */

static lv_obj_t *container(lv_obj_t *root)
{
    lv_obj_t *c = ui_box(root, 0, 0, LV_HOR_RES, LV_VER_RES);

    return c;
}

void nets_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 2;

    u.exit = exit;
    u.view = V_LIST;
    u.first = 0;
    u.sel = 0;
    u.f.day = NETS_DAY_ALL;
    u.f.band = NETS_BAND_ALL;
    split_wd();

    /* the return key, on every view */
    {
        lv_obj_t *k = ui_box(root, KEY_X, UI_PAGE_RETURN_Y, KEY_W, UI_POPUP_RETURN_H);

        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
        ui_return_icon(k);
    }

    /* ---- LIST view */
    u.list = container(root);
    u.hdr = ui_text(u.list, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(u.hdr, LIST_X, y);
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *box = ui_box(u.list, LIST_X, y + 20 + i * ROW_H, LIST_W, ROW_H - 2);

        lv_obj_set_style_bg_color(box, ui_c(UI_PANEL), 0);
        lv_obj_set_style_radius(box, UI_TILE_RADIUS, 0);
        lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(box, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = box;
        u.row_a[i] = ui_text(box, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(u.row_a[i], 6, 1);
        lv_obj_set_width(u.row_a[i], LIST_W - 12);
        lv_label_set_long_mode(u.row_a[i], LV_LABEL_LONG_CLIP);
        u.row_b[i] = ui_text(box, &ui_font_semi_12, UI_DIM, "");
        lv_obj_set_pos(u.row_b[i], 6, 19);
        lv_obj_set_width(u.row_b[i], LIST_W - 12);
        lv_label_set_long_mode(u.row_b[i], LV_LABEL_LONG_CLIP);
    }
    {
        lv_obj_t *k = key(u.list, KEY_X, y, KEY_W, 30, on_filter_key, 0);

        key_label(k, KEY_W, 30, tr(STR_NETS_FILTER));
    }

    /* ---- DETAILS view */
    u.det = container(root);
    lv_obj_add_flag(u.det, LV_OBJ_FLAG_HIDDEN);
    u.det_title = ui_text(u.det, &ui_font_bold_18, UI_CYAN, "");
    lv_obj_set_pos(u.det_title, LIST_X, y);
    lv_obj_set_width(u.det_title, KEY_X - LIST_X - 8);
    lv_label_set_long_mode(u.det_title, LV_LABEL_LONG_CLIP);
    for (int i = 0; i < (int)(sizeof u.det_body / sizeof u.det_body[0]); i++) {
        u.det_body[i] = ui_text(u.det, &ui_font_semi_12, UI_FG, "");
        lv_obj_set_pos(u.det_body[i], LIST_X, y + 28 + i * 18);
        lv_obj_set_width(u.det_body[i], LV_HOR_RES - LIST_X - 6);
        lv_label_set_long_mode(u.det_body[i], LV_LABEL_LONG_CLIP);
    }
    /* the first lines sit beside the TUNE key: keep them clear of it */
    lv_obj_set_width(u.det_body[0], KEY_X - LIST_X - 8);
    {
        u.tune_key = key(u.det, KEY_X, y, KEY_W, 34, on_tune, 0);
        key_label(u.tune_key, KEY_W, 34, tr(STR_NETS_TUNE));
    }

    /* ---- FILTER view */
    u.filt = container(root);
    lv_obj_add_flag(u.filt, LV_OBJ_FLAG_HIDDEN);
    u.day_key = key(u.filt, LIST_X, y + 10, 220, 36, on_day, 0);
    key_label(u.day_key, 220, 36, "");
    u.band_key = key(u.filt, LIST_X, y + 56, 220, 36, on_band, 0);
    key_label(u.band_key, 220, 36, "");
    u.filt_note = ui_text(u.filt, &ui_font_semi_12, UI_DIM, tr(STR_NETS_RX_ONLY));
    lv_obj_set_pos(u.filt_note, LIST_X, y + 104);

    show_view(V_LIST);
}

void nets_ui_update(void)
{
    char h[64];

    if (!nets_card_loaded()) {
        lv_label_set_text(u.hdr, "...");
        return;
    }
    nets_card_apply_zone();

    if (!nets_card_work()) {
        int fe = nets_card_file_error();

        lv_label_set_text(u.hdr, fe == NETS_FILE_NO_CARD ? tr(STR_NETS_NO_CARD)
                          : fe == NETS_FILE_NO_MEM ? tr(STR_NETS_NO_MEM) : tr(STR_NETS_NO_FILE));
        for (int i = 0; i < ROWS; i++)
            lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
        return;
    }

    build_entries();
    if (u.first > u.count - ROWS)
        u.first = u.count - ROWS;
    if (u.first < 0)
        u.first = 0;

    /* the header line: the clock and, when nothing is on, a word */
    if (nets_card_now_utc()) {
        char utc[8], loc[8];

        nets_utc_hhmm(nets_card_now_utc(), utc, sizeof utc);
        nets_loc_hhmm(nets_card_now_utc(), nets_card_offset_min(), loc, sizeof loc);
        lv_snprintf(h, sizeof h, "%s  /  %sZ", loc, utc);
    } else {
        lv_snprintf(h, sizeof h, "%s", tr(STR_NETS_WAIT_TIME));
    }
    lv_label_set_text(u.hdr, h);

    if (u.count == 0 && nets_card_file_error() == NETS_FILE_OK) {
        lv_label_set_text(u.hdr, tr(STR_NETS_NONE));
    }
    for (int i = 0; i < ROWS; i++)
        render_row(i);

    if (u.view == V_DETAILS)
        render_details();
    else if (u.view == V_FILTER)
        render_filter();
}

void nets_ui_closed(void)
{
}

void nets_ui_multi(int steps)
{
    if (u.view != V_LIST)
        return;
    u.first += steps;
    if (u.first > u.count - ROWS)
        u.first = u.count - ROWS;
    if (u.first < 0)
        u.first = 0;
}

int nets_ui_back(void)
{
    if (u.view != V_LIST) {
        show_view(V_LIST);
        return 1;
    }
    return 0;
}
