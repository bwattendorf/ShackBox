/* MENU > MAPS > DX CLUSTER: see dxc_ui.h. Receive only: a row TUNEs
 * the receiver (kit_rx_tune); sent: the login line (dxc_net.c), which
 * this page tells the operator about, and SPOT ME's line, when the operator
 * turned it on in SETUP, touched it, read the line and touched SEND. */
#include "FreeRTOS.h"
#include "task.h"
#include "cfg_file.h"
#include "dig_ui.h"
#include "dxc_act.h"
#include "dxc_cfg.h"
#include "dxc_net.h"
#include "dxc_ui.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "kit_wifi.h"
#include "lang.h"
#include "lib.h"
#include "popup.h"
#include "sd_paths.h"
#include "settings.h"
#include "theme.h"

#define INFO_X  6
#define LINE_H  20
#define LIST_Y  46
#define ROW_H   20
#define KEYS    5
#define CFG_BUF 256
#define CALL_MAX 16
#define TUNE_SPLIT 10000000u            /* below here PHONE is LSB, above USB */

enum { V_LIST, V_SETUP };

/* the band filter: name shown, and the library band index (-1 = all) */
static const struct { const char *name; int idx; } bands[] = {
    { 0, -1 },                          /* all (its label is DXC_ALL) */
    { "160", 0 }, { "80", 1 }, { "40", 3 }, { "30", 4 }, { "20", 5 },
    { "17", 6 }, { "15", 7 }, { "12", 8 }, { "10", 9 }, { "6", 10 },
    { "2", 12 }, { "70cm", 14 },
};
/* the mode filter: name, and the SBX_DXC_MODE_* bit (0 = all) */
static const struct { const char *name; int mode; } modes[] = {
    { 0, -1 },
    { "CW", SBX_DXC_MODE_CW }, { "PH", SBX_DXC_MODE_PHONE }, { "FT8", SBX_DXC_MODE_FT8 },
    { "FT4", SBX_DXC_MODE_FT4 }, { "RTTY", SBX_DXC_MODE_RTTY }, { "PSK", SBX_DXC_MODE_PSK },
    { "DIGI", SBX_DXC_MODE_DIGI }, { "PARK", -1 },      /* POTA, SOTA and WWFF only, any mode */
};
/* the continent filter: name, and the SBX_DXC_CONT_* bit (0 = all) */
static const struct { const char *name; int cont; } conts[] = {
    { 0, -1 },
    { "NA", SBX_DXC_CONT_NA }, { "SA", SBX_DXC_CONT_SA }, { "EU", SBX_DXC_CONT_EU },
    { "AF", SBX_DXC_CONT_AF }, { "AS", SBX_DXC_CONT_AS }, { "OC", SBX_DXC_CONT_OC },
    { "AN", SBX_DXC_CONT_AN },
};
#define NBANDS ((int)(sizeof bands / sizeof bands[0]))
#define NMODES ((int)(sizeof modes / sizeof modes[0]))
#define M_PARK (NMODES - 1)
#define NCONTS ((int)(sizeof conts / sizeof conts[0]))

static struct {
    lv_obj_t *root, *line[2], *list, *key_l[KEYS], *kbd_panel, *kbd_ta, *me_key, *ask;
    void (*exit)(void);
    int top, built, view, dirty, loading, loaded, rows;
    uint32_t last_prune;
    struct dxc_cfg cfg;
    char cfgbuf[CFG_BUF];
    char savebuf[CFG_BUF];
    struct dxc_status shown;
    struct sbx_dxc_spot r[64];
    char call[CALL_MAX];
    char me_line[DXC_LINE_MAX];         /* the line the question shows, and SEND sends */
} u;
static uint32_t me_ms;                  /* our last spot, 0 none: kept while the page is closed */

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

/* the filter masks from the saved indices */
static void apply_filter(void)
{
    uint32_t bm = 0, mm = 0, cm = 0;

    if (u.cfg.band_i > 0 && u.cfg.band_i < NBANDS && bands[u.cfg.band_i].idx >= 0)
        bm = sbx_dxc_band_bit((uint8_t)bands[u.cfg.band_i].idx);
    if (u.cfg.mode_i > 0 && u.cfg.mode_i < NMODES && modes[u.cfg.mode_i].mode >= 0)
        mm = 1u << modes[u.cfg.mode_i].mode;
    if (u.cfg.cont_i > 0 && u.cfg.cont_i < NCONTS)
        cm = 1u << conts[u.cfg.cont_i].cont;
    dxc_net_set_filter(bm, mm, cm);
}

static void save_cfg(void)
{
    int n;

    if (!u.loaded || cfg_file_state() == CFG_F_BUSY)
        return;
    n = dxc_cfg_format(&u.cfg, u.savebuf, (int)sizeof u.savebuf);
    if (n > 0)
        cfg_file_write(SDF_DXC, u.savebuf, n);
}

/* ------------------------------------------------------------ the keyboard */

static void close_kbd(void)
{
    if (u.kbd_panel)
        lv_obj_delete_async(u.kbd_panel);
    u.kbd_panel = u.kbd_ta = 0;
}

/* "host" or "host:port" the operator typed -> the server (validated) */
static void set_server_text(const char *t)
{
    char host[DXC_HOST_MAX + 1];
    int i = 0, port = u.cfg.port, colon = -1;

    for (int j = 0; t[j]; j++)
        if (t[j] == ':')
            colon = j;
    for (; t[i] && i < DXC_HOST_MAX && i != colon; i++)
        host[i] = t[i];
    host[i] = 0;
    if (colon >= 0) {
        long p = 0;

        for (int j = colon + 1; t[j] >= '0' && t[j] <= '9'; j++)
            p = p * 10 + (t[j] - '0');
        if (p >= 1 && p <= 65535)
            port = (int)p;
    }
    if (!dxc_cfg_host_ok(host)) {
        kit_note(tr(STR_DXC_BAD_HOST));
        return;
    }
    for (i = 0; host[i] && i < DXC_HOST_MAX; i++)
        u.cfg.host[i] = host[i];
    u.cfg.host[i] = 0;
    u.cfg.port = port;
    dxc_net_set_server(u.cfg.host, u.cfg.port);
    save_cfg();
    kit_note(tr(STR_DXC_SERVER_SAVED));
}

static void on_kbd(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY && u.kbd_ta)
        set_server_text(lv_textarea_get_text(u.kbd_ta));
    close_kbd();
    u.dirty = 1;
}

static void open_server_kbd(void)
{
    lv_obj_t *kb;
    int ph = lv_obj_get_height(u.root) - u.top - 4;

    close_kbd();
    u.kbd_panel = ui_box(u.root, 0, u.top, LV_HOR_RES, ph);
    ui_panel_style(u.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.kbd_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(ui_text(u.kbd_panel, &ui_font_semi_14, UI_DIM, tr(STR_DXC_KBD_LINE)), 10, 4);
    u.kbd_ta = lv_textarea_create(u.kbd_panel);
    lv_textarea_set_one_line(u.kbd_ta, true);
    lv_textarea_set_max_length(u.kbd_ta, DXC_HOST_MAX);
    if (u.cfg.host[0])
        lv_textarea_set_text(u.kbd_ta, u.cfg.host);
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

/* ------------------------------------------------------------ a row TUNEs */

static int tune_mode(const struct sbx_dxc_spot *sp)
{
    switch (sp->mode) {
    case SBX_DXC_MODE_CW:
        return KIT_CW;
    case SBX_DXC_MODE_PHONE:
        return sp->freq_hz < TUNE_SPLIT ? KIT_LSB : KIT_USB;
    default:
        return KIT_USB;                 /* data modes sit on USB */
    }
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e), mode;
    const struct sbx_dxc_spot *sp;
    char t[80];

    if (i < 0 || i >= u.rows)
        return;
    sp = &u.r[i];
    mode = tune_mode(sp);
    if (!sp->freq_hz || kit_rx_tune(KIT_RX_MAIN, sp->freq_hz, mode)) {
        kit_note(tr(STR_DXC_CANNOT_TUNE));
        return;
    }
    lv_snprintf(t, sizeof t, tr(STR_DXC_TUNED), sp->dx, (unsigned)(sp->freq_hz / 1000),
                (unsigned)(sp->freq_hz % 1000), kit_mode_name(mode));
    kit_note(t);
}

/* ------------------------------------------------------------ SPOT ME */

static void ask_close(void)
{
    if (u.ask)
        lv_obj_delete_async(u.ask);
    u.ask = 0;
}

static void on_ask(lv_event_t *e)
{
    int send = (int)(intptr_t)lv_event_get_user_data(e);

    if (!u.ask)
        return;
    if (send) {
        if (dxc_net_send_line(u.me_line)) {
            kit_note(tr(STR_DXC_ME_NOT_SENT));
        } else {
            me_ms = now_ms() | 1;
            kit_note(tr(STR_DXC_ME_SENT));
        }
    }
    ask_close();
}

static const char *log_mode(int kit)
{
    switch (kit) {
    case KIT_LSB: case KIT_USB: return "SSB";
    case KIT_CW: case KIT_CWR:  return "CW";
    case KIT_AM:                return "AM";
    case KIT_FM:                return "FM";
    default:                    return "";
    }
}

static void ask_key(int x, int w, int send, const char *name)
{
    lv_obj_t *k = ui_box(u.ask, x, 88, w, 44);

    ui_tile_style(k, send ? UI_TILE_AMBER : UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_ask, LV_EVENT_CLICKED, (void *)(intptr_t)send);
    lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, name));
}

/* the line built from the radio and the POTA page's settings, and asked */
static void on_me(lv_event_t *e)
{
    struct settings s;
    struct kit_rx r;
    char ref[POTA_REF_MAX + 1] = "";
    lv_obj_t *l;
    int prog;

    (void)e;
    if (u.ask || !u.cfg.spotme || u.shown.state != DXC_UP)
        return;
    if (me_ms && now_ms() - me_ms < DXC_SPOT_GAP_S * 1000u) {
        kit_note(tr(STR_DXC_ME_WAIT));
        return;
    }
    settings_get(&s);
    prog = s.pota_prog == 2 ? POTA_PROG_SOTA : s.pota_prog == 3 ? POTA_PROG_WWFF : POTA_PROG_POTA;
    if (prog == POTA_PROG_WWFF) {
        pota_wwff_unpack(s.wwff_ref, ref);
    } else {
        const char *from = prog == POTA_PROG_SOTA ? s.pota_summit : s.pota_park;

        for (int i = 0; i < POTA_REF_MAX && from[i] && from[i] != ','; i++)     /* a two-fer: its first */
            ref[i] = from[i], ref[i + 1] = 0;
    }
    if (!u.call[0] || !ref[0]) {
        kit_note(tr(STR_DXC_ME_FIRST));
        return;
    }
    if (kit_rx_get(KIT_RX_MAIN, &r) ||
        dxc_act_line(u.me_line, sizeof u.me_line, r.hz, u.call, log_mode(r.mode), prog, ref) < 0) {
        kit_note(tr(STR_DXC_ME_CANNOT));
        return;
    }
    u.ask = ui_box(u.root, 30, u.top + 30, LV_HOR_RES - 60, 142);
    ui_panel_style(u.ask, 6, UI_PANEL, UI_PANEL_HI, UI_AMBER);
    lv_obj_add_flag(u.ask, LV_OBJ_FLAG_CLICKABLE);
    l = ui_text(u.ask, &ui_font_semi_14, UI_FG, tr(STR_DXC_ME_ASK));
    lv_obj_set_width(l, LV_HOR_RES - 80);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 10, 8);
    lv_obj_set_pos(ui_text(u.ask, &ui_font_bold_16, UI_CYAN, u.me_line), 10, 58);
    ask_key(10, 190, 1, tr(STR_DXC_ME_SEND));
    ask_key(210, 200, 0, tr(STR_DXC_ME_CANCEL));
}

/* ------------------------------------------------------------ keys */

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (u.view == V_LIST) {
        switch (k) {
        case 0:
            u.cfg.band_i = (u.cfg.band_i + 1) % NBANDS;
            apply_filter();
            save_cfg();
            break;
        case 1:
            u.cfg.mode_i = (u.cfg.mode_i + 1) % NMODES;
            apply_filter();
            save_cfg();
            break;
        case 2:
            u.cfg.cont_i = (u.cfg.cont_i + 1) % NCONTS;
            apply_filter();
            save_cfg();
            break;
        case 3:                         /* CONNECT / STOP */
            if (u.shown.state == DXC_OPENING || u.shown.state == DXC_UP) {
                dxc_net_disconnect();
            } else if (!dxc_net_has_server()) {
                u.view = V_SETUP;
            } else if (!dxc_net_has_login()) {
                kit_note(tr(STR_DXC_NO_CALL));
            } else if (!wifi_joined()) {
                kit_note(tr(STR_DXC_NO_WIFI));
            } else {
                dxc_net_connect();
            }
            break;
        case 4:
            u.view = V_SETUP;
            break;
        }
    } else {
        switch (k) {
        case 0:
            open_server_kbd();
            break;
        case 1:                         /* NEED on/off */
            u.cfg.need = !u.cfg.need;
            save_cfg();
            break;
        case 2:                         /* FORGET the server */
            u.cfg.host[0] = 0;
            dxc_net_set_server("", u.cfg.port);
            dxc_net_disconnect();
            save_cfg();
            break;
        case 3:                         /* SPOT ME allowed or not */
            if (!u.loaded)
                break;
            u.cfg.spotme = !u.cfg.spotme;
            save_cfg();
            break;
        case 4:
            u.view = V_LIST;
            break;
        }
    }
    u.dirty = 1;
}

int dxc_ui_back(void)
{
    if (u.ask) {                        /* the question: not sent */
        ask_close();
        return 1;
    }
    if (u.kbd_panel) {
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

void dxc_ui_setup(void)
{
    if (!u.built)
        return;
    u.view = V_SETUP;
    u.dirty = 1;
}

int dxc_ui_in_setup(void)
{
    return u.built && u.view == V_SETUP;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (dxc_ui_back())
        return;
    if (u.exit)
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

void dxc_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *r;
    struct settings s;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;
    dxc_cfg_default(&u.cfg);
    dxc_net_build();
    settings_get(&s);
    {
        int n = (int)sizeof s.ft8_call < CALL_MAX ? (int)sizeof s.ft8_call : CALL_MAX;

        memcpy(u.call, s.ft8_call, (unsigned)(n - 1));
        u.call[n - 1] = 0;
        dxc_net_set_login(u.call);
    }
    for (int i = 0; i < 2; i++) {
        u.line[i] = ui_text(root, i ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(u.line[i], INFO_X, top + 2 + i * LINE_H);
        lv_obj_set_width(u.line[i], DIG_UI_KEYS_X - 12);
        lv_label_set_long_mode(u.line[i], LV_LABEL_LONG_CLIP);
    }
    u.me_key = ui_box(root, DIG_UI_KEYS_X - 88, top + 4, 80, 36);
    ui_tile_style(u.me_key, UI_TILE_AMBER);
    lv_obj_add_flag(u.me_key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(u.me_key, on_me, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(u.me_key, &ui_font_bold_16, UI_FG, tr(STR_DXC_ME)));
    lv_obj_add_flag(u.me_key, LV_OBJ_FLAG_HIDDEN);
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
    /* read the app's own file (the server and the filters) */
    cfg_file_read(SDF_DXC, u.cfgbuf, (int)sizeof u.cfgbuf);
    u.loading = 1;
    u.built = 1;
    u.dirty = 1;
    dxc_ui_update();
}

/* ------------------------------------------------------------ drawing */

static const char *mode_name(int m)
{
    for (int i = 1; i < NMODES; i++)
        if (modes[i].mode == m)
            return modes[i].name;
    return "";
}

static void rows_draw(void)
{
    char t[112];
    int n = 0, need_only = u.cfg.need && u.shown.worked_loaded;

    lv_obj_clean(u.list);
    for (int i = 0; i < 64 && !dxc_net_get(i, &u.r[n]); i++) {
        const struct sbx_dxc_spot *sp = &u.r[n];
        lv_obj_t *row, *l;
        char ref[POTA_REF_MAX + 1];
        int prog = dxc_act_find((const char *)sp->comment, ref);
        /* a "needed" mark means something only once a worked list is loaded
         * (else every resolved spot would look needed) */
        int need = u.shown.worked_loaded &&
                   (sp->needed == SBX_DXC_NEEDED_NEWSLOT || sp->needed == SBX_DXC_NEEDED_NEWENTITY);
        uint32_t age = 0;
        uint32_t now_s = now_ms() / 1000u;

        if (need_only && !need)
            continue;
        if (u.cfg.mode_i == M_PARK && !prog)
            continue;
        if (sp->last > 0 && now_s >= (uint32_t)sp->last)
            age = (now_s - (uint32_t)sp->last) / 60u;        /* minutes */
        row = ui_box(u.list, 0, n * ROW_H, DIG_UI_KEYS_X - 14, ROW_H);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, ui_c(0x34445C), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)n);
        if (prog)                       /* a park or a summit: which, in place of the comment */
            lv_snprintf(t, sizeof t, "%s%-9s %5u.%01u %s %s  %-4s %2um", need ? "*" : " ", sp->dx,
                        (unsigned)(sp->freq_hz / 1000), (unsigned)(sp->freq_hz % 1000 / 100), pota_prog_name(prog),
                        ref, mode_name(sp->mode), (unsigned)age);
        else
            lv_snprintf(t, sizeof t, "%s%-9s %5u.%01u %-9s %-4s %-2s %2um", need ? "*" : " ",
                        sp->dx, (unsigned)(sp->freq_hz / 1000), (unsigned)(sp->freq_hz % 1000 / 100),
                        sp->comment, mode_name(sp->mode), sp->continent, (unsigned)age);
        l = ui_text(row, &ui_font_semi_14, need ? UI_GREEN : prog ? UI_CYAN : UI_FG, t);
        lv_obj_set_width(l, DIG_UI_KEYS_X - 18);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
        lv_obj_set_pos(l, 2, 1);
        n++;
    }
    u.rows = n;
    if (!n)
        lv_obj_set_pos(ui_text(u.list, &ui_font_semi_14, UI_DIM, u.loading ? "" : tr(STR_DXC_NO_SPOTS)),
                       2, 2);
}

static void lines_draw(void)
{
    const struct dxc_status *s = &u.shown;
    char t[128];
    uint32_t col = UI_FG;

    if (u.view == V_SETUP) {
        if (u.cfg.host[0])
            lv_snprintf(t, sizeof t, tr(STR_DXC_SETUP_SERVER), u.cfg.host, u.cfg.port);
        else
            lv_snprintf(t, sizeof t, "%s", tr(STR_DXC_SETUP_NONE));
        lv_label_set_text(u.line[0], t);
        if (dxc_net_has_login())
            lv_snprintf(t, sizeof t, tr(STR_DXC_LOGIN_NOTE), u.call);
        else
            lv_snprintf(t, sizeof t, "%s", tr(STR_DXC_NO_CALL));
        lv_label_set_text(u.line[1], t);
        lv_obj_set_style_text_color(u.line[0], ui_c(UI_FG), 0);
        lv_obj_set_style_text_color(u.line[1], ui_c(UI_DIM), 0);
        return;
    }
    switch (s->state) {
    case DXC_NOWORK:
        lv_snprintf(t, sizeof t, "%s", tr(STR_DXC_NOWORK));
        col = UI_AMBER;
        break;
    case DXC_OPENING:
        lv_snprintf(t, sizeof t, tr(STR_DXC_CONNECTING), u.cfg.host);
        break;
    case DXC_UP:
        lv_snprintf(t, sizeof t, tr(STR_DXC_CONNECTED), u.cfg.host, (unsigned)s->shown,
                    (unsigned)(s->rx_bytes / 1024u));
        col = UI_GREEN;
        break;
    case DXC_CLOSED:
        lv_snprintf(t, sizeof t, tr(STR_DXC_LINK_CLOSED), u.cfg.host);
        col = UI_AMBER;
        break;
    case DXC_ERR:
        lv_snprintf(t, sizeof t, tr(STR_DXC_CONN_ERR), s->err);
        col = UI_AMBER;
        break;
    default:
        if (!dxc_net_has_server())
            lv_snprintf(t, sizeof t, "%s", tr(STR_DXC_NO_SERVER));
        else if (!wifi_joined())
            lv_snprintf(t, sizeof t, "%s", tr(STR_DXC_NO_WIFI));
        else
            lv_snprintf(t, sizeof t, tr(STR_DXC_READY), u.cfg.host, u.cfg.port);
        break;
    }
    lv_label_set_text(u.line[0], t);
    lv_obj_set_style_text_color(u.line[0], ui_c(col), 0);
    if (s->solar_valid)
        lv_snprintf(t, sizeof t, tr(STR_DXC_SOLAR), (int)s->solar.sfi, (int)s->solar.a,
                    (int)s->solar.k);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_DXC_NO_SOLAR));
    lv_label_set_text(u.line[1], t);
    lv_obj_set_style_text_color(u.line[1], ui_c(UI_DIM), 0);
}

static void keys_draw(void)
{
    int me = u.view == V_LIST && u.cfg.spotme && u.shown.state == DXC_UP;

    if (me)
        lv_obj_clear_flag(u.me_key, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(u.me_key, LV_OBJ_FLAG_HIDDEN);
    if (!me && u.ask)                   /* the link went: nothing to send it to */
        ask_close();
    for (int i = 0; i < 2; i++)
        lv_obj_set_width(u.line[i], DIG_UI_KEYS_X - 12 - (me ? 88 : 0));
    lv_obj_set_style_text_font(u.key_l[3], &ui_font_semi_14, 0);
    if (u.view == V_LIST) {
        lv_label_set_text(u.key_l[0], u.cfg.band_i > 0 ? bands[u.cfg.band_i].name : tr(STR_DXC_BAND));
        lv_label_set_text(u.key_l[1], u.cfg.mode_i > 0 ? modes[u.cfg.mode_i].name : tr(STR_DXC_MODE));
        lv_label_set_text(u.key_l[2], u.cfg.cont_i > 0 ? conts[u.cfg.cont_i].name : tr(STR_DXC_CONT));
        lv_label_set_text(u.key_l[3], u.shown.state == DXC_OPENING || u.shown.state == DXC_UP ?
                          tr(STR_DXC_STOP) : tr(STR_DXC_CONNECT));
        lv_label_set_text(u.key_l[4], tr(STR_DXC_SETUP));
        return;
    }
    lv_label_set_text(u.key_l[0], tr(STR_DXC_SERVER));
    lv_obj_set_style_text_font(u.key_l[1], &ui_font_semi_12, 0);
    lv_label_set_text(u.key_l[1], u.cfg.need ? tr(STR_DXC_NEED_ON) : tr(STR_DXC_NEED_OFF));
    lv_label_set_text(u.key_l[2], tr(STR_DXC_FORGET));
    lv_obj_set_style_text_font(u.key_l[3], &ui_font_semi_12, 0);
    lv_label_set_text(u.key_l[3], u.cfg.spotme ? tr(STR_DXC_ME_ON) : tr(STR_DXC_ME_OFF));
    lv_label_set_text(u.key_l[4], tr(STR_DXC_DONE));
}

void dxc_ui_update(void)
{
    struct dxc_status s;
    uint32_t ms = now_ms();

    if (!u.built)
        return;
    /* the settings file read: once, at open */
    if (u.loading) {
        int st = cfg_file_state();

        if (st != CFG_F_BUSY) {
            if (st == CFG_F_READ)
                dxc_cfg_parse(u.cfgbuf, cfg_file_len(), &u.cfg);
            /* NOFILE/NOCARD/BIG: keep the defaults */
            u.loading = 0;
            u.loaded = 1;
            if (u.cfg.host[0])
                dxc_net_set_server(u.cfg.host, u.cfg.port);
            apply_filter();
            u.dirty = 1;
        }
    }
    dxc_net_step(ms, wifi_joined());
    if (ms - u.last_prune > 15000) {
        u.last_prune = ms;
        dxc_net_prune(ms);
    }
    dxc_net_status(&s);
    if (u.dirty || memcmp(&s, &u.shown, sizeof s)) {
        u.dirty = 0;
        u.shown = s;
        rows_draw();
        lines_draw();
        keys_draw();
    }
}

void dxc_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    close_kbd();
    cfg_file_cancel();
    dxc_net_free();
    u.root = 0;
}

const char *dxc_ui_page_name(void)
{
    return u.view == V_SETUP ? "DXC SETUP" : "DXC";
}
