/* PACKET > MESHCORE: see mesh_ui.h */
#include "FreeRTOS.h"
#include "task.h"
#include "cfg_file.h"
#include "dig_ui.h"
#include "gps.h"
#include "kit_guard.h"
#include "kit_page.h"
#include "kit_wifi.h"
#include "lang.h"
#include "lib.h"
#include "maiden.h"
#include "mesh_card.h"
#include "mesh_net.h"
#include "mesh_ui.h"
#include "popup.h"
#include "sd_paths.h"
#include "settings.h"
#include "theme.h"

#define INFO_X 6
#define LINE_H 20
#define LIST_Y 46
#define ROW_H  26
#define KEYS   5
#define LIST_W (DIG_UI_KEYS_X - 8)
#define KEY_NAME(k) (k)[0], (k)[1], (k)[2], (k)[3], (k)[4], (k)[5]

enum { V_MSGS, V_TO, V_SETUP };
enum { FILE_CFG, FILE_MSGS, FILE_READY };       /* the card's files read, one after the other */
enum { SAVE_CFG = 1, SAVE_MSGS = 2 };
enum { KBD_ADDRESS, KBD_TEXT };

static struct {
    lv_obj_t *root, *line[2], *list, *key_l[KEYS], *kbd_panel, *kbd_ta;
    void (*exit)(void);
    int top, built, view, dirty, kbd, file, save, only, tried_auto, not_ours;
    uint32_t minute, saved_changes;
    struct mesh_cfg cfg;
    char cfgbuf[MESH_CFG_MAX];
    struct sbx_mesh_status s;
    enum mesh_state state;
    /* where WRITE goes: a channel, or SBX_MESH_DIRECT and a node */
    int have_to;
    uint8_t to, to_key[6];
    struct sbx_mesh_message m[SBX_MESH_MESSAGES];
    int rows;
} u;
static char msgbuf[MESH_FILE_MAX];

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static int wifi_joined(void)
{
    struct kit_net n;

    kit_net_get(&n);
    return n.joined;
}

/* ------------------------------------------------------------ names */

static void channel_name(int c, char *out, int size)
{
    char n[33] = "";

    sbx_mesh_channel(mesh_net_work(), c, n);
    if (n[0])
        lv_snprintf(out, size, "%s%s", n[0] == '#' ? "" : "#", n);
    else
        lv_snprintf(out, size, tr(STR_MESH_CHANNEL_N), c);
}

static void node_name(const uint8_t key[6], char *out, int size)
{
    struct sbx_mesh_node n;

    for (int i = 0; !sbx_mesh_node(mesh_net_work(), i, &n); i++)
        if (!memcmp(n.key, key, 6) && n.name[0]) {
            lv_snprintf(out, size, "%s", n.name);
            return;
        }
    lv_snprintf(out, size, "%02x%02x%02x%02x%02x%02x", KEY_NAME(key));
}

static void place_name(uint8_t to, const uint8_t key[6], char *out, int size)
{
    if (to == SBX_MESH_DIRECT)
        node_name(key, out, size);
    else
        channel_name(to, out, size);
}

static void age(char *t, int size, uint32_t when, uint32_t now)
{
    uint32_t s = now > when ? now - when : 0;

    if (!now || !when)
        t[0] = 0;
    else if (s < 3600)
        lv_snprintf(t, size, "%lu min", (unsigned long)(s / 60));
    else if (s < 86400)
        lv_snprintf(t, size, "%lu h", (unsigned long)(s / 3600));
    else
        lv_snprintf(t, size, "%lu d", (unsigned long)(s / 86400));
}

/* ------------------------------------------------------------ the keyboard */

static void close_kbd(void)
{
    if (u.kbd_panel)
        lv_obj_delete_async(u.kbd_panel);
    u.kbd_panel = u.kbd_ta = 0;
}

int meshcore_ui_address(const char *typed)
{
    if (u.file != FILE_READY || !mesh_cfg_address(&u.cfg, typed))
        return 0;
    u.save |= SAVE_CFG;
    u.dirty = 1;
    return 1;
}

int meshcore_ui_say(const char *text)
{
    int r;

    if (!u.have_to || !mesh_net_work())
        return 0;
    r = sbx_mesh_send(mesh_net_work(), u.to, u.to_key, text, (int)strlen(text), kit_utc());
    u.dirty = 1;
    return r == 1;
}

static void on_kbd(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY && u.kbd_ta) {
        const char *t = lv_textarea_get_text(u.kbd_ta);

        if (u.kbd == KBD_ADDRESS) {
            kit_note(meshcore_ui_address(t) ? tr(STR_MESH_ADDRESS_SAVED) : tr(STR_MESH_BAD_ADDRESS));
        } else if (t[0] && !meshcore_ui_say(t)) {
            kit_note(!kit_utc()                             ? tr(STR_MESH_NO_TIME)
                     : strlen(t) > SBX_MESH_TEXT_MAX        ? tr(STR_MESH_TOO_LONG)
                     : u.s.send == SBX_MESH_SEND_QUEUED     ? tr(STR_MESH_ONE_AT_A_TIME)
                                                            : tr(STR_MESH_NOT_SENT));
            return;                     /* what was typed stays */
        }
    }
    close_kbd();
    u.dirty = 1;
}

static void open_kbd(int what)
{
    lv_obj_t *kb;
    int ph = lv_obj_get_height(u.root) - u.top - 4;
    char t[96], name[40];

    close_kbd();
    u.kbd = what;
    u.kbd_panel = ui_box(u.root, 0, u.top, LV_HOR_RES, ph);
    ui_panel_style(u.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.kbd_panel, LV_OBJ_FLAG_CLICKABLE);
    if (what == KBD_TEXT) {
        place_name(u.to, u.to_key, name, sizeof name);
        lv_snprintf(t, sizeof t, tr(STR_MESH_KBD_TEXT), name);
    } else {
        lv_snprintf(t, sizeof t, "%s", tr(STR_MESH_KBD_ADDRESS));
    }
    lv_obj_set_pos(ui_text(u.kbd_panel, &ui_font_semi_14, UI_DIM, t), 10, 4);
    u.kbd_ta = lv_textarea_create(u.kbd_panel);
    lv_textarea_set_one_line(u.kbd_ta, true);
    lv_textarea_set_max_length(u.kbd_ta, what == KBD_TEXT ? SBX_MESH_TEXT_MAX : MESH_HOST_MAX);
    if (what == KBD_ADDRESS && u.cfg.host[0]) {
        lv_snprintf(t, sizeof t, "%s:%d", u.cfg.host, u.cfg.port);
        lv_textarea_set_text(u.kbd_ta, t);
    }
    lv_obj_set_size(u.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(u.kbd_ta, 10, 24);
    kb = lv_keyboard_create(u.kbd_panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, u.kbd_ta);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

/* ------------------------------------------------------------ keys, rows */

static int linked(void)
{
    return u.state == MESH_OPENING || u.state == MESH_UP;
}

void meshcore_ui_connect(int on)
{
    if (!on) {
        mesh_net_disconnect();
    } else if (!u.cfg.host[0]) {
        u.view = V_SETUP;
        kit_note(tr(STR_MESH_NO_ADDRESS));
    } else if (!wifi_joined()) {
        kit_note(tr(STR_MESH_NO_WIFI));
    } else if (u.file == FILE_READY) {  /* the kept messages first: they are older */
        mesh_net_connect(u.cfg.host, u.cfg.port);
    }
    u.dirty = 1;
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    u.dirty = 1;
    if (u.view == V_SETUP) {
        switch (k) {
        case 0:
            open_kbd(KBD_ADDRESS);
            break;
        case 1:
            if (u.file == FILE_READY) {
                u.cfg.on_open = !u.cfg.on_open;
                u.save |= SAVE_CFG;
            }
            break;
        case 2:                         /* the kept messages */
            if (u.file == FILE_READY)
                sbx_mesh_clear(mesh_net_work());
            break;
        case 3:                         /* the address */
            if (u.file != FILE_READY)
                break;
            mesh_net_disconnect();
            mesh_cfg_default(&u.cfg);
            u.save |= SAVE_CFG;
            break;
        default:
            u.view = V_MSGS;
            break;
        }
        return;
    }
    switch (k) {
    case 0:
        u.view = u.view == V_TO ? V_MSGS : V_TO;
        break;
    case 1:
        if (u.state != MESH_UP)
            kit_note(tr(STR_MESH_CONNECT_FIRST));
        else if (!u.have_to)
            u.view = V_TO;
        else
            open_kbd(KBD_TEXT);
        break;
    case 2:
        u.only = !u.only;
        break;
    case 3:
        meshcore_ui_connect(!linked());
        break;
    default:
        u.view = V_SETUP;
        break;
    }
}

static void choose(uint8_t to, const uint8_t key[6])
{
    u.have_to = 1;
    u.to = to;
    if (to == SBX_MESH_DIRECT)
        memcpy(u.to_key, key, 6);
    u.view = V_MSGS;
    u.dirty = 1;
}

/* a message touched: its answer goes where it came from */
static void on_msg(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (i >= 0 && i < u.rows)
        choose(u.m[i].channel, u.m[i].key);
}

static void on_channel(lv_event_t *e)
{
    choose((uint8_t)(intptr_t)lv_event_get_user_data(e), 0);
}

static void on_node(lv_event_t *e)
{
    struct sbx_mesh_node n;

    if (sbx_mesh_node(mesh_net_work(), (int)(intptr_t)lv_event_get_user_data(e), &n))
        return;
    if (n.kind == SBX_MESH_REPEATER || n.kind == SBX_MESH_SENSOR)
        kit_note(tr(STR_MESH_NOT_A_PERSON));
    else
        choose(SBX_MESH_DIRECT, n.key);
}

int meshcore_ui_back(void)
{
    if (u.kbd_panel) {
        close_kbd();
    } else if (u.view != V_MSGS) {
        u.view = V_MSGS;
    } else {
        return 0;
    }
    u.dirty = 1;
    return 1;
}

void meshcore_ui_setup(void)
{
    if (!u.built)
        return;
    u.view = V_SETUP;
    u.dirty = 1;
}

int meshcore_ui_in_setup(void)
{
    return u.built && u.view == V_SETUP;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (!meshcore_ui_back() && u.exit)
        u.exit();
}

/* ------------------------------------------------------------ building */

static lv_obj_t *press_box(lv_obj_t *on, int x, int y, int w, int h, lv_event_cb_t cb, int arg)
{
    lv_obj_t *k = ui_box(on, x, y, w, h);

    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(k, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)(intptr_t)arg);
    return k;
}

void meshcore_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *r;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;
    mesh_cfg_default(&u.cfg);
    mesh_net_build();
    for (int i = 0; i < 2; i++) {
        u.line[i] = ui_text(root, i ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(u.line[i], INFO_X, top + 2 + i * LINE_H);
        lv_obj_set_width(u.line[i], DIG_UI_KEYS_X - 12);
        lv_label_set_long_mode(u.line[i], LV_LABEL_LONG_CLIP);
    }
    u.list = ui_box(root, 2, top + LIST_Y, LIST_W, LV_VER_RES - UI_PAGE_TOP - top - LIST_Y - 4);
    lv_obj_add_flag(u.list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(u.list, LV_DIR_VER);
    for (int i = 0; i < KEYS; i++) {
        lv_obj_t *k = press_box(root, DIG_UI_KEYS_X, top + 4 + i * 36, DIG_UI_KEY_W, 33, on_key, i);

        ui_tile_style(k, UI_TILE_NORMAL);
        u.key_l[i] = ui_text(k, &ui_font_semi_12, UI_FG, "");
        lv_obj_align(u.key_l[i], LV_ALIGN_CENTER, 0, 0);
    }
    r = ui_box(root, DIG_UI_KEYS_X, UI_PAGE_RETURN_Y, DIG_UI_KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(r, UI_TILE_NORMAL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(r);
    cfg_file_read(SDF_MESH, u.cfgbuf, (int)sizeof u.cfgbuf);
    u.built = 1;
    u.dirty = 1;
    meshcore_ui_update();
}

/* ------------------------------------------------------------ drawing */

static lv_obj_t *row_text(lv_obj_t *row, const lv_font_t *f, uint32_t colour, int x, int w, const char *t)
{
    lv_obj_t *l = ui_text(row, f, colour, t);

    lv_obj_set_pos(l, x, 3);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static void nothing(const char *why)
{
    lv_obj_t *l = ui_text(u.list, &ui_font_semi_14, UI_DIM, why);

    lv_obj_set_width(l, LIST_W - 12);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 4, 4);
}

static void draw_msgs(void)
{
    uint32_t now = kit_utc();
    int y = 0, n = 0;
    char t[96], name[40], when[16];

    for (int i = 0; n < SBX_MESH_MESSAGES && !sbx_mesh_message(mesh_net_work(), i, &u.m[n]); i++) {
        const struct sbx_mesh_message *m = &u.m[n];
        lv_obj_t *row, *l;
        int k;

        if (u.only && u.have_to &&
            (m->channel != u.to || (u.to == SBX_MESH_DIRECT && memcmp(m->key, u.to_key, 6))))
            continue;
        row = press_box(u.list, 0, y, LIST_W - 8, ROW_H, on_msg, n);
        place_name(m->channel, m->key, name, sizeof name);
        age(when, sizeof when, m->time, now);
        k = lv_snprintf(t, sizeof t, "%s%s  %s", m->mine ? "> " : "", name, when);
        if (m->has_snr && k > 0 && k < (int)sizeof t)
            lv_snprintf(t + k, sizeof t - (size_t)k, "  %d dB", m->snr4 / 4);
        l = ui_text(row, &ui_font_semi_12, m->mine ? UI_GREEN : UI_CYAN, t);
        lv_obj_set_pos(l, 4, 1);
        l = ui_text(row, &ui_font_semi_14, UI_FG, m->text);
        lv_obj_set_width(l, LIST_W - 16);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_pos(l, 4, 15);
        lv_obj_update_layout(l);
        k = 15 + lv_obj_get_height(l) + 5;
        lv_obj_set_height(row, k);
        y += k;
        n++;
    }
    u.rows = n;
    if (!n)
        nothing(u.file != FILE_READY ? "" : u.cfg.host[0] ? tr(STR_MESH_NO_MESSAGES) : tr(STR_MESH_WHAT));
}

static int own_place(int32_t *lat, int32_t *lon)
{
    struct settings s;
    char g[5];

    if (gps.on && gps.fix) {
        *lat = gps.lat_e6;
        *lon = gps.lon_e6;
        return 1;
    }
    settings_get(&s);
    memcpy(g, s.ft8_grid, 4);
    g[4] = 0;
    return !maiden_pos(g, lat, lon);
}

static void draw_to(void)
{
    static const uint16_t kinds[] = { STR_MESH_NODE, STR_MESH_PERSON, STR_MESH_REPEATER, STR_MESH_ROOM, STR_MESH_SENSOR };
    struct sbx_mesh_node nd;
    uint32_t now = kit_utc();
    int32_t lat = 0, lon = 0;
    int y = 0, own = own_place(&lat, &lon);
    char t[48];

    for (int c = 0; !sbx_mesh_channel(mesh_net_work(), c, t); c++) {
        lv_obj_t *row;

        if (!t[0])
            continue;
        row = press_box(u.list, 0, y, LIST_W - 8, ROW_H, on_channel, c);
        channel_name(c, t, sizeof t);
        row_text(row, &ui_font_semi_14, UI_CYAN, 4, 240, t);
        row_text(row, &ui_font_semi_12, UI_DIM, 250, 140, tr(STR_MESH_CHANNEL));
        y += ROW_H;
    }
    for (int i = 0; !sbx_mesh_node(mesh_net_work(), i, &nd); i++) {
        lv_obj_t *row = press_box(u.list, 0, y, LIST_W - 8, ROW_H, on_node, i);
        int person = nd.kind == SBX_MESH_PERSON || nd.kind == SBX_MESH_ROOM;

        node_name(nd.key, t, sizeof t);
        row_text(row, &ui_font_semi_14, person ? UI_FG : UI_DIM, 4, 184, t);
        row_text(row, &ui_font_semi_12, UI_DIM, 200, 74, tr_id(kinds[nd.kind <= SBX_MESH_SENSOR ? nd.kind : 0]));
        if (own && nd.has_pos) {
            lv_snprintf(t, sizeof t, "%lu km", (unsigned long)maiden_geo_km(lat, lon, nd.lat_e6, nd.lon_e6));
            row_text(row, &ui_font_semi_12, UI_DIM, 278, 58, t);
        }
        age(t, sizeof t, nd.advert, now);
        row_text(row, &ui_font_semi_12, UI_DIM, 338, 58, t);
        y += ROW_H;
    }
    if (!y)
        nothing(tr(STR_MESH_CONNECT_FIRST));
}

static void draw_setup(void)
{
    nothing(tr(STR_MESH_SETUP_NOTE));
}

static void draw_lines(void)
{
    char t[128], name[40];
    uint32_t col = UI_FG;

    if (u.view == V_SETUP) {
        if (u.cfg.host[0])
            lv_snprintf(t, sizeof t, tr(STR_MESH_BOARD_AT), u.cfg.host, u.cfg.port);
        else
            lv_snprintf(t, sizeof t, "%s", tr(STR_MESH_NO_ADDRESS));
        lv_label_set_text(u.line[0], t);
        lv_obj_set_style_text_color(u.line[0], ui_c(UI_FG), 0);
        lv_label_set_text(u.line[1], "");
        return;
    }
    switch (u.state) {
    case MESH_OPENING:
        lv_snprintf(t, sizeof t, tr(STR_MESH_CONNECTING), u.cfg.host);
        break;
    case MESH_UP:
        lv_snprintf(t, sizeof t, "%s  %lu.%03lu MHz", u.s.name, (unsigned long)(u.s.khz / 1000),
                    (unsigned long)(u.s.khz % 1000));
        col = UI_GREEN;
        break;
    case MESH_CLOSED:
        lv_snprintf(t, sizeof t, "%s", tr(STR_MESH_CLOSED));
        col = UI_AMBER;
        break;
    case MESH_ERR:
        lv_snprintf(t, sizeof t, tr(STR_MESH_ERR), mesh_net_err());
        col = UI_AMBER;
        break;
    case MESH_NO_ANSWER:
        lv_snprintf(t, sizeof t, "%s", tr(STR_MESH_NO_ANSWER));
        col = UI_AMBER;
        break;
    case MESH_NOT_IT:
        lv_snprintf(t, sizeof t, "%s", tr(STR_MESH_NOT_IT));
        col = UI_AMBER;
        break;
    case MESH_NO_WORK:
        lv_snprintf(t, sizeof t, "%s", tr(STR_MESH_NO_WORK));
        col = UI_AMBER;
        break;
    default:
        lv_snprintf(t, sizeof t, "%s", !u.cfg.host[0]   ? tr(STR_MESH_NO_ADDRESS)
                                       : !wifi_joined() ? tr(STR_MESH_NO_WIFI)
                                                        : tr(STR_MESH_READY));
        break;
    }
    lv_label_set_text(u.line[0], t);
    lv_obj_set_style_text_color(u.line[0], ui_c(col), 0);
    col = UI_DIM;
    if (!u.have_to) {
        lv_snprintf(t, sizeof t, "%s", tr(STR_MESH_TO_NONE));
    } else {
        int n;

        place_name(u.to, u.to_key, name, sizeof name);
        n = lv_snprintf(t, sizeof t, tr(STR_MESH_TO_LINE), name);
        if (n > 0 && n < (int)sizeof t) {
            char *end = t + n;
            size_t left = sizeof t - (size_t)n;

            switch (u.s.send) {
            case SBX_MESH_SEND_QUEUED:
                lv_snprintf(end, left, "  %s", tr(STR_MESH_S_QUEUED));
                break;
            case SBX_MESH_SEND_SENT:
                lv_snprintf(end, left, "  %s", tr(STR_MESH_S_SENT));
                break;
            case SBX_MESH_SEND_CONFIRMED:
                lv_snprintf(end, left, "  %s", tr(STR_MESH_S_CONFIRMED));
                col = UI_GREEN;
                break;
            case SBX_MESH_SEND_REFUSED:
                lv_snprintf(end, left, tr(STR_MESH_S_REFUSED), u.s.send_err);
                col = UI_AMBER;
                break;
            case SBX_MESH_SEND_UNSURE:
                lv_snprintf(end, left, "  %s", tr(STR_MESH_S_UNSURE));
                col = UI_AMBER;
                break;
            }
        }
    }
    lv_label_set_text(u.line[1], t);
    lv_obj_set_style_text_color(u.line[1], ui_c(col), 0);
}

static void draw_keys(void)
{
    if (u.view == V_SETUP) {
        lv_label_set_text(u.key_l[0], tr(STR_MESH_K_ADDRESS));
        lv_label_set_text(u.key_l[1], u.cfg.on_open ? tr(STR_MESH_K_AUTO_ON) : tr(STR_MESH_K_AUTO_OFF));
        lv_label_set_text(u.key_l[2], tr(STR_MESH_K_CLEAR));
        lv_label_set_text(u.key_l[3], tr(STR_MESH_K_FORGET));
        lv_label_set_text(u.key_l[4], tr(STR_MESH_K_DONE));
        return;
    }
    lv_label_set_text(u.key_l[0], u.view == V_TO ? tr(STR_MESH_K_MSGS) : tr(STR_MESH_K_TO));
    lv_label_set_text(u.key_l[1], tr(STR_MESH_K_WRITE));
    lv_label_set_text(u.key_l[2], u.only ? tr(STR_MESH_K_ONE) : tr(STR_MESH_K_ALL));
    lv_label_set_text(u.key_l[3], linked() ? tr(STR_MESH_K_STOP) : tr(STR_MESH_K_CONNECT));
    lv_label_set_text(u.key_l[4], tr(STR_MESH_K_SETUP));
}

/* ------------------------------------------------------------ the files */

static void files(void)
{
    int st = cfg_file_state(), n;

    if (st == CFG_F_BUSY)
        return;
    if (u.file == FILE_CFG) {
        if (st == CFG_F_READ)
            mesh_cfg_parse(u.cfgbuf, cfg_file_len(), &u.cfg);
        cfg_file_read(SDF_MESHMSG, msgbuf, (int)sizeof msgbuf);
        u.file = FILE_MSGS;
        u.dirty = 1;
        return;
    }
    if (u.file == FILE_MSGS) {
        if (st == CFG_F_READ && mesh_net_work())
            mesh_msgs_parse(mesh_net_work(), msgbuf, cfg_file_len());
        u.not_ours = st == CFG_F_BIG;   /* more than this app writes, or not read: never written over */
        if (u.not_ours)
            kit_note(tr(STR_MESH_NOT_KEPT));
        u.file = FILE_READY;
        if (mesh_net_work())
            sbx_mesh_status(mesh_net_work(), &u.s);
        u.saved_changes = u.s.changes;
        u.dirty = 1;
        return;
    }
    if (st == CFG_F_FAILED)
        kit_note(tr(STR_MESH_NOT_KEPT));
    if (st == CFG_F_SAVED || st == CFG_F_FAILED)
        cfg_file_cancel();              /* told once */
    if (u.save & SAVE_CFG) {
        u.save &= ~SAVE_CFG;
        n = mesh_cfg_format(&u.cfg, u.cfgbuf, (int)sizeof u.cfgbuf);
        if (n)
            cfg_file_write(SDF_MESH, u.cfgbuf, n);
    } else if ((u.save & SAVE_MSGS) && !u.not_ours) {
        u.save &= ~SAVE_MSGS;
        n = mesh_msgs_format(mesh_net_work(), msgbuf, (int)sizeof msgbuf);
        if (n)
            cfg_file_write(SDF_MESHMSG, msgbuf, n);
    }
}

/* what the file must follow: the messages, not the nodes' coming and going */
static uint32_t msgs_mark(void)
{
    static struct sbx_mesh_message m;
    uint32_t h = u.s.messages;

    if (mesh_net_work() && !sbx_mesh_message(mesh_net_work(), 0, &m))
        for (unsigned i = 0; i < sizeof m; i++)
            h = h * 31 + ((const uint8_t *)&m)[i];
    return h;
}

void meshcore_ui_update(void)
{
    static uint32_t mark;
    struct sbx_mesh_status s;
    enum mesh_state st;
    uint32_t now = kit_utc();

    if (!u.built)
        return;
    if (u.file != FILE_READY)
        mark = 0;
    files();
    if (u.file == FILE_READY && u.cfg.on_open && !u.tried_auto && u.cfg.host[0] && wifi_joined()) {
        u.tried_auto = 1;               /* once, at the opening */
        if (!linked())
            mesh_net_connect(u.cfg.host, u.cfg.port);
    }
    mesh_net_step(now_ms(), now);
    st = mesh_net_state();
    memset(&s, 0, sizeof s);
    if (mesh_net_work())
        sbx_mesh_status(mesh_net_work(), &s);
    if (st != u.state || memcmp(&s, &u.s, sizeof s) || now / 60 != u.minute) {
        u.dirty = 1;
        u.s = s;
        u.state = st;
        u.minute = now / 60;
    }
    if (u.file == FILE_READY && s.changes != u.saved_changes) {
        uint32_t h = msgs_mark();

        u.saved_changes = s.changes;
        if (h != mark)
            u.save |= SAVE_MSGS;
        mark = h;
    }
    if (!u.dirty || u.kbd_panel)
        return;
    u.dirty = 0;
    {
        int y = lv_obj_get_scroll_y(u.list);

        lv_obj_clean(u.list);
        u.rows = 0;
        if (u.view == V_MSGS)
            draw_msgs();
        else if (u.view == V_TO)
            draw_to();
        else
            draw_setup();
        lv_obj_update_layout(u.list);
        lv_obj_scroll_to_y(u.list, y, LV_ANIM_OFF);
    }
    draw_lines();
    draw_keys();
}

void meshcore_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    close_kbd();
    if (u.file == FILE_READY && (u.save & SAVE_MSGS) && !u.not_ours) { /* the last ones: the board has them no more */
        int n = mesh_msgs_format(mesh_net_work(), msgbuf, (int)sizeof msgbuf);

        if (n)
            cfg_file_write(SDF_MESHMSG, msgbuf, n);     /* msgbuf stays: it is static */
    } else if (u.file != FILE_READY) {
        cfg_file_cancel();              /* a write under way goes on (mesh_app.c leaving) */
    }
    mesh_net_free();
    u.root = 0;
}

const char *meshcore_ui_page_name(void)
{
    return u.view == V_SETUP ? "MESHCORE SETUP" : u.view == V_TO ? "MESHCORE TO" : "MESHCORE";
}
