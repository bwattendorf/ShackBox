/* MENU > DV > NET VOICE: see net_voice_ui.h. A front door over
 * app/hotspot.c and app/nt.c; it adds no network, opens no socket, and has
 * no transmit key. */
#include "net_voice_ui.h"
#include "as_ui.h"
#include "el_ui.h"

#include "cfg_file.h"
#include "hotspot.h"
#include "hs_core.h"
#include "hs_live.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "net_voice.h"
#include "nt.h"
#include "popup.h"
#include "sd_paths.h"
#include "settings.h"
#include "stn_touch.h"
#include "theme.h"

#define ROW_H    25
#define ROW_Y    101                    /* the rooms and the side keys, clear of the return key */
#define ROW_STEP (ROW_H + 2)
#define NET_W    113
#define NET_H    24
#define NET_FIT  14                     /* characters that fit a tile (name + "  " + mark) */
#define NET_X0   10
#define NET_GAP  4
#define ROOM_W   296
#define ROOM_ROWS 3
#define BTN_X    314
#define BTN_W    (LV_HOR_RES - BTN_X - 10)
#define FAV_CAP  3072
#define REDRAW   0xFFFFFFFFu            /* p.shown: draw at the next update */

enum room_src { RS_NONE, RS_FAV, RS_RECENT, RS_CODEPLUG };

static struct {
    lv_obj_t *root;
    int top;
    void (*exit)(void);

    lv_obj_t *status, *talk, *heard;
    lv_obj_t *net_tile[NV_N], *net_txt[NV_N];
    lv_obj_t *room[ROOM_ROWS], *room_txt[ROOM_ROWS];
    lv_obj_t *k_listen, *k_listen_t, *k_save, *k_talk;
    lv_obj_t *help;

    int sel;                            /* the network chosen (nv_net), -1 none */
    struct nv_favs favs;
    struct nv_recent recent;
    int loaded;                         /* FAVORITES read from the card */

    struct nv_dest rows[ROOM_ROWS];     /* what each room button links to */
    uint8_t row_src[ROOM_ROWS];         /* room_src */
    int n_rows;

    char buf[FAV_CAP];
    uint32_t shown;                     /* hs_status.changes drawn */
    struct nv_inputs was;               /* and the readiness facts */
    int air_was;                        /* and RF TX */
    char heard_call[12];                /* the call the heard line shows ("" none) */
} p;

/* ---- reading the radio ---- */

static void inputs(struct nv_inputs *in, struct settings *s, struct hs_status *hs)
{
    settings_get(s);
    hotspot_status(hs);
    in->have_call = s->ft8_call[0] != 0;
    in->have_dmr_id = hs_dmr_id_ok(s->dmr_id);
    in->wifi_joined = hs->my_ip != 0;
}

/* ---- the room list for the chosen network ---- */

static int fill_rows(void)
{
    int n = 0, i;

    p.n_rows = 0;
    if (p.sel < 0)
        return 0;
    for (i = 0; i < p.favs.n && n < ROOM_ROWS; i++)
        if (p.favs.v[i].net == p.sel) {
            p.rows[n] = p.favs.v[i];
            p.row_src[n] = RS_FAV;
            n++;
        }
    for (i = 0; i < p.recent.n && n < ROOM_ROWS; i++)
        if (p.recent.v[i].net == p.sel && nv_fav_find(&p.favs, &p.recent.v[i]) < 0) {
            p.rows[n] = p.recent.v[i];
            p.row_src[n] = RS_RECENT;
            n++;
        }
    p.n_rows = n;
    return n;
}

/* ---- events ---- */

static void on_return(lv_event_t *e)
{
    (void)e;
    if (p.exit)
        p.exit();
}

static void on_net(lv_event_t *e)
{
    int net = (int)(intptr_t)lv_event_get_user_data(e);
    struct nv_inputs in;
    struct settings s;
    struct hs_status hs;
    char t[80];

    if (net == NV_ALLSTAR) {            /* its own view: its own server, login and audio */
        cfg_file_cancel();
        as_ui_open(p.root, p.top);
        return;
    }
    if (net == NV_ECHOLINK) {
        cfg_file_cancel();
        el_ui_open(p.root, p.top);
        return;
    }
    inputs(&in, &s, &hs);
    switch (nv_ready_of(0, &in, net)) {
    case NV_NOT_BUILT:
        lv_snprintf(t, sizeof t, tr(STR_NETVOICE_NOT_BUILT), nv_net_name(net));
        menu_ui_note(t);
        return;
    case NV_NEED_WIFI:  menu_ui_note(tr(STR_NETVOICE_NEED_WIFI)); return;
    case NV_NEED_CALL:  menu_ui_note(tr(STR_NETVOICE_NEED_CALL)); return;
    case NV_NEED_DMR_ID: menu_ui_note(tr(STR_NETVOICE_NEED_DMR_ID)); return;
    case NV_READY: break;
    }
    p.sel = net;
    fill_rows();
    p.shown = REDRAW;
}

/* a saved room into the hotspot's own settings and its link on (no second
 * engine; with the hotspot's RF TX on, its calls go on the air); a change while linked is the hotspot task's to do
 * (hotspot.c leave_net) */
static void link_dest(const struct nv_dest *d)
{
    struct settings s;

    settings_get(&s);
    if (nv_dest_set(&s, d)) {
        menu_ui_note(tr(STR_NETVOICE_BAD_ROOM));
        return;
    }
    settings_set(&s);
    settings_save();
    nv_recent_add(&p.recent, d);
    fill_rows();
    hotspot_link(1);                    /* start listening, as DV GW's LINK does; RF TX as it is */
    p.shown = REDRAW;
}

static void on_room(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (i >= 0 && i < p.n_rows)
        link_dest(&p.rows[i]);
}

static void on_listen(lv_event_t *e)
{
    struct hs_status hs;

    (void)e;
    hotspot_status(&hs);
    if (!hs.link_on) {                  /* the room SETUP has: only if it is the chosen network's */
        struct settings s;
        struct nv_dest d;

        settings_get(&s);
        nv_dest_of(&s, &d);
        if (p.sel >= 0 && p.sel != d.net) {
            menu_ui_note(p.n_rows ? tr(STR_NETVOICE_PICK_ROOM) : tr(STR_NETVOICE_NO_ROOMS));
            return;
        }
        nv_recent_add(&p.recent, &d);
        fill_rows();
    }
    hotspot_link(!hs.link_on);          /* the hotspot's own link */
    p.shown = REDRAW;
}

static void on_save(lv_event_t *e)
{
    struct hs_status hs;
    struct settings s;
    struct nv_dest d;

    (void)e;
    hotspot_status(&hs);
    if (!hs.link_on) {
        menu_ui_note(tr(STR_NETVOICE_SAVE_HINT));
        return;
    }
    settings_get(&s);
    nv_dest_of(&s, &d);                 /* the room linked, whatever tile is chosen */
    format(d.label, sizeof d.label, "%s", hs.ref[0] && d.net == NV_YSF ? hs.ref : d.room[0] ? d.room : d.host);
    p.sel = d.net;
    if (nv_fav_add(&p.favs, &d) == 0) {
        int n = nv_favs_write(&p.favs, p.buf, sizeof p.buf);
        if (n >= 0)
            cfg_file_write(SDF_NETVOICE, p.buf, n);
        menu_ui_note(tr(STR_NETVOICE_SAVED));
        fill_rows();
        p.shown = REDRAW;
    } else {
        menu_ui_note(tr(STR_NETVOICE_SAVE_HINT));
    }
}

static void on_talk(lv_event_t *e)
{
    (void)e;
    menu_ui_note(tr(STR_NETVOICE_TALK_HELP));   /* shows the state; never unlocks, never keys */
}

static void on_heard(lv_event_t *e)
{
    (void)e;
    if (p.heard_call[0])
        stn_open_call(p.heard_call);            /* the station page (issue #130), the kit's path */
}

/* ---- build ---- */

static lv_obj_t *button(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t arg, lv_obj_t **txt)
{
    lv_obj_t *b = ui_box(p.root, x, y, w, h);

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)arg);
    if (txt) {
        *txt = ui_text(b, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(*txt, 6, (h - 16) / 2);
    }
    return b;
}

void net_voice_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *key, *t;
    int y, i;

    memset(&p, 0, sizeof p);
    p.root = root;
    p.top = top;
    p.exit = exit;
    p.sel = -1;
    p.shown = REDRAW;

    p.status = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(p.status, NET_X0, top + 4);
    p.talk = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(p.talk, NET_X0, top + 24);
    p.heard = ui_text(root, &ui_font_semi_14, UI_CYAN, "");
    lv_obj_set_pos(p.heard, 220, top + 24);
    lv_obj_add_flag(p.heard, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p.heard, on_heard, LV_EVENT_CLICKED, 0);

    /* the eight network tiles, two rows of four */
    for (i = 0; i < NV_N; i++) {
        int col = i % 4, rowi = i / 4;
        int x = NET_X0 + col * (NET_W + NET_GAP);
        y = top + 46 + rowi * (NET_H + NET_GAP);

        p.net_tile[i] = button(x, y, NET_W, NET_H, on_net, i, &p.net_txt[i]);
    }

    /* the room rows */
    for (i = 0; i < ROOM_ROWS; i++) {
        y = top + ROW_Y + i * ROW_STEP;
        p.room[i] = button(NET_X0, y, ROOM_W, ROW_H, on_room, i, &p.room_txt[i]);
    }

    /* the side buttons */
    p.k_listen = button(BTN_X, top + ROW_Y, BTN_W, ROW_H, on_listen, 0, &p.k_listen_t);
    p.k_save = button(BTN_X, top + ROW_Y + ROW_STEP, BTN_W, ROW_H, on_save, 0, &t);
    lv_label_set_text(t, tr(STR_NETVOICE_SAVE_FAV));
    p.k_talk = button(BTN_X, top + ROW_Y + 2 * ROW_STEP, BTN_W, ROW_H, on_talk, 0, &t);
    lv_label_set_text(t, tr(STR_NETVOICE_TALK));

    p.help = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(p.help, NET_X0, top + ROW_Y + 3 * ROW_STEP + 1);
    lv_obj_set_width(p.help, 300);              /* left of the side keys and the return key */
    lv_label_set_long_mode(p.help, LV_LABEL_LONG_WRAP);

    key = ui_box(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, UI_PAGE_RETURN_Y, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(key, UI_TILE_NORMAL);
    lv_obj_add_flag(key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(key, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(key);

    hotspot_open();                     /* the link's task, as DV GW's page: without it no link and no address */
    cfg_file_read(SDF_NETVOICE, p.buf, sizeof p.buf);    /* FAVORITES, async */
}

void net_voice_ui_setup(int echolink)
{
    if (!p.root)
        return;
    cfg_file_cancel();                  /* as on_net: the card's file is the view's now */
    if (echolink) {
        el_ui_open(p.root, p.top);
        el_ui_setup();
    } else {
        as_ui_open(p.root, p.top);
        as_ui_setup();
    }
}

int net_voice_ui_in_setup(void)
{
    return as_ui_in_setup() || el_ui_in_setup();
}

/* ---- update ---- */

/* its own server, login and audio, in a view of its own that says what it needs */
static int own_view(int net)
{
    return net == NV_ALLSTAR || net == NV_ECHOLINK;
}

/* the network SETUP has (0 in the settings: D-STAR) */
static const char *net_now(const struct settings *s)
{
    struct nv_dest d;

    nv_dest_of(s, &d);
    return nv_net_name(d.net);
}

static const char *ready_short(enum nv_ready r)
{
    switch (r) {
    case NV_READY:       return "";
    case NV_NEED_WIFI:   return tr(STR_NETVOICE_T_WIFI);
    case NV_NEED_CALL:   return tr(STR_NETVOICE_T_CALL);
    case NV_NEED_DMR_ID: return tr(STR_NETVOICE_T_DMR);
    case NV_NOT_BUILT:   return tr(STR_NETVOICE_T_NOTYET);
    }
    return "";
}

static void load_poll(void)
{
    int st;

    if (p.loaded)
        return;
    st = cfg_file_state();
    if (st == CFG_F_READ) {
        nv_favs_parse(&p.favs, p.buf, cfg_file_len());
        p.loaded = 1;
        fill_rows();
        p.shown = REDRAW;
    } else if (st == CFG_F_NOFILE || st == CFG_F_SAVED || st == CFG_F_NONE) {
        p.loaded = 1;                   /* no file yet: an empty list */
        p.shown = REDRAW;
    } else if (st == CFG_F_BIG || st == CFG_F_NOCARD || st == CFG_F_FAILED) {
        p.loaded = 1;                   /* leave the list empty; the help line says to use DV GW */
        p.shown = REDRAW;
    }
}

void net_voice_ui_update(void)
{
    struct nv_inputs in;
    struct settings s;
    struct hs_status hs;
    struct nt_status nt;
    char t[96];
    int i, on_air;
    static int over;

    if (as_ui_is_open() || as_ui_saving()) {
        over = 1;
        as_ui_update();
        return;
    }
    if (el_ui_is_open() || el_ui_saving()) {
        over = 1;
        el_ui_update();
        return;
    }
    if (over) {                         /* back from AllStar's or EchoLink's view: our file, if it was not read yet */
        over = 0;
        p.shown = REDRAW;
        if (!p.loaded)
            cfg_file_read(SDF_NETVOICE, p.buf, sizeof p.buf);
    }
    load_poll();
    inputs(&in, &s, &hs);
    nt_status(&nt);
    on_air = hsl_on(&s, hotspot_live_on(), HS_LIVE_RF_TX);
    if (hs.changes == p.shown && !memcmp(&in, &p.was, sizeof in) && on_air == p.air_was)
        return;
    p.shown = hs.changes;
    p.was = in;
    p.air_was = on_air;

    /* the network tiles: ready, dimmed, or chosen. The short mark is shown
     * only when the name and it fit the tile; a dimmed tile shows the rest
     * (and a tap on it says why in plain words). */
    for (i = 0; i < NV_N; i++) {
        enum nv_ready r = own_view(i) ? NV_READY : nv_ready_of(0, &in, i);
        const char *name = nv_net_name(i);
        const char *mark = r == NV_READY && !own_view(i) && !nv_net_has_sound(i) ? tr(STR_NETVOICE_T_IDS) : ready_short(r);

        if (mark[0] && (int)strlen(name) + 2 + (int)strlen(mark) <= NET_FIT)
            lv_snprintf(t, sizeof t, "%s  %s", name, mark);
        else
            lv_snprintf(t, sizeof t, "%s", name);
        lv_label_set_text(p.net_txt[i], t);
        ui_tile_style(p.net_tile[i], i == p.sel ? UI_TILE_CYAN :
                      r == NV_READY ? UI_TILE_NORMAL : UI_TILE_OFF);
    }

    /* the status line */
    if (!hs.link_on)
        lv_snprintf(t, sizeof t, "%s", tr(STR_NETVOICE_NOT_LINKED));
    else if (hs.link == HS_LINKED)
        lv_snprintf(t, sizeof t, "%s: %s %s", net_now(&s), tr(STR_NETVOICE_LINKED), hs.ref);
    else
        lv_snprintf(t, sizeof t, "%s: %s", net_now(&s), tr(STR_NETVOICE_LINKING));
    lv_label_set_text(p.status, t);

    /* listening / talking (talk is DV GW's, with its lock) */
    if (nt.talking)
        lv_label_set_text(p.talk, tr(STR_NETVOICE_TALKING));
    else if (hs.link_on && hs_net_voice(s.hsx_net, HS_FROM_NET) < 0 && s.hsx_net == HSN_NXDN)
        lv_label_set_text(p.talk, tr(STR_NETVOICE_IDS_ONLY));
    else if (hs.link_on && hs.link == HS_LINKED)
        lv_label_set_text(p.talk, tr(STR_NETVOICE_LISTENING));
    else if (hs.link_on && !on_air)
        lv_label_set_text(p.talk, tr(STR_NETVOICE_RX_ONLY));
    else
        lv_label_set_text(p.talk, "");

    /* the last call heard (a tap opens the station page) */
    p.heard_call[0] = 0;
    if (hs.have_last && hs.last.my[0]) {
        for (i = 0; i < 11 && hs.last.my[i]; i++)
            p.heard_call[i] = hs.last.my[i];
        p.heard_call[i] = 0;
        lv_snprintf(t, sizeof t, "%s %s", tr(STR_NETVOICE_HEARD), p.heard_call);
        lv_label_set_text(p.heard, t);
    } else {
        lv_label_set_text(p.heard, "");
    }

    /* the room rows */
    for (i = 0; i < ROOM_ROWS; i++) {
        if (i < p.n_rows) {
            const char *tag = p.row_src[i] == RS_FAV ? tr(STR_NETVOICE_FAV_TAG) : tr(STR_NETVOICE_RECENT_TAG);
            const struct nv_dest *d = &p.rows[i];
            lv_snprintf(t, sizeof t, "%s  %s  %s", tag,
                        d->label[0] ? d->label : (d->room[0] ? d->room : d->host),
                        d->host[0] ? d->host : "");
            lv_label_set_text(p.room_txt[i], t);
            lv_obj_clear_flag(p.room[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(p.room[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* LISTEN / STOP */
    lv_label_set_text(p.k_listen_t, hs.link_on ? tr(STR_NETVOICE_STOP) : tr(STR_NETVOICE_LISTEN));

    /* the help line: first, that a room touched goes on the air as well */
    if (on_air)
        lv_label_set_text(p.help, tr(STR_HOTSPOT_RF_TX_ON));
    else if (!in.have_call || !in.wifi_joined)
        lv_label_set_text(p.help, tr(STR_NETVOICE_FIRST_USE));
    else if (p.sel < 0)
        lv_label_set_text(p.help, tr(STR_NETVOICE_PICK_NET));
    else if (p.n_rows == 0)
        lv_label_set_text(p.help, tr(STR_NETVOICE_NO_ROOMS));
    else
        lv_label_set_text(p.help, tr(STR_NETVOICE_PICK_ROOM));
}

void net_voice_ui_closed(void)
{
    as_ui_closed();
    el_ui_closed();
    if (!as_ui_saving() && !el_ui_saving())
        cfg_file_cancel();              /* the card buffer no longer lent */
}

int net_voice_ui_back(void)
{
    return as_ui_back() || el_ui_back();        /* AllStar's or EchoLink's view over it */
}
