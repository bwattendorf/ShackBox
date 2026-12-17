/* SCAN > SCANNER and the scanner while it runs: see scanner_ui.h.
 * Receive only: it tunes and listens; nothing here keys or transmits. */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "call_rx.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "lib.h"
#include "memory.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "recfile.h"
#include "scanner.h"
#include "scanner_file.h"
#include "scanner_ui.h"
#include "settings.h"
#include "theme.h"

#define CRYPT_SHOW_MS 3000              /* "ENCRYPTED" shown that long after a skip */

static struct {
    struct scanner_mem *m;              /* the block: 0 none */
    int started;                        /* the scan began on it */
    struct scanner_heard rx;            /* the reception now, for the log */
    int in_rx;                          /* rx is one */
    uint32_t rx_ms;                     /* when it began */
    uint32_t crypt_until;
    lv_obj_t *chip, *chip_text;
    int chip_rx;                        /* what the chip shows: -1 nothing yet */
    const struct scanner_ch *chip_ch;
} s = { .chip_rx = -1 };

static struct {
    lv_obj_t *root, *status, *source, *name, *detail, *ids, *heard_head;
    lv_obj_t *group[SCNR_GROUPS], *group_text[SCNR_GROUPS];
    lv_obj_t *heard[SCNR_RECENT];
    lv_obj_t *run_text, *hold_key, *unlock_text;
    int8_t look[SCNR_GROUPS + 1];        /* the tiles' looks now (the last: HOLD); -1 not set */
    uint32_t colour[SCNR_GROUPS + 1];   /* the groups' and the status' text colours now */
    void (*exit)(void);
    int no_channels;                    /* nothing to scan was found */
} v;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the log */

static void heard_begin(uint32_t now)
{
    const struct scanner_ch *c = scanner_cur(&s.m->sc);

    if (!c)
        return;
    memset(&s.rx, 0, sizeof s.rx);
    s.rx.hz = c->hz;
    s.rx.mode = c->mode;
    memcpy(s.rx.name, c->name, sizeof s.rx.name);
    memcpy(s.rx.group, s.m->list.group[c->group], sizeof s.rx.group);
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        s.rx.date = rec_fat_date(gps.year, gps.month, gps.day);
        s.rx.sod = (uint32_t)(gps.hh * 3600 + gps.mm * 60 + gps.ss);
    }
    s.rx.up_s = now / 1000;
    s.in_rx = 1;
    s.rx_ms = now;
}

static void heard_end(uint32_t len_ms)
{
    char t[SCNR_LOG_LINE];
    struct scanner_mem *m = s.m;

    if (!s.in_rx)
        return;
    s.in_rx = 0;
    s.rx.len_s = len_ms / 1000;
    scanner_file_line(m, t, scanner_log_line(t, &s.rx, memory_mode_name(s.rx.mode)));
    memmove(&m->recent[1], &m->recent[0], sizeof m->recent[0] * (SCNR_RECENT - 1));
    m->recent[0] = s.rx;
    if (m->n_recent < SCNR_RECENT)
        m->n_recent++;
}

/* a digital channel being received: the decoder's IDs, and encryption */
static void heard_call(uint32_t now)
{
    struct call c;

    if (!s.in_rx || !RADIO_MODE_DV(s.rx.mode) || s.m->sc.state != SCNR_RECEIVING)
        return;
    if (!call_rx_get(&c) || !c.active || (int32_t)(c.last_ms - s.rx_ms) < 0)
        return;                         /* changing, or not a call of this reception */
    if (c.have_ids) {
        s.rx.ids = 1;
        s.rx.src = c.src;
        s.rx.dst = c.dst;
        s.rx.to_group = (c.flags & CALL_GROUP) != 0;
    }
    if (c.flags & CALL_CRYPT) {         /* never decoded: said, and on */
        s.rx.crypt = 1;
        s.crypt_until = now + CRYPT_SHOW_MS;
        scanner_skip(&s.m->sc, now, SCNR_SKIP_MS);
    }
}

/* ------------------------------------------------------------ the chip */

static void chip_click(lv_event_t *e)
{
    (void)e;
    scanner_ui_stop();
}

static void chip_show(int on)
{
    if (on && !s.chip) {
        s.chip = ui_box(lv_layer_top(), (LV_HOR_RES - 160) / 2, 1, 160, 21);
        lv_obj_set_style_bg_opa(s.chip, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s.chip, 4, 0);
        lv_obj_add_flag(s.chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s.chip, 8);
        lv_obj_add_event_cb(s.chip, chip_click, LV_EVENT_CLICKED, 0);
        s.chip_text = ui_text(s.chip, &ui_font_bold_16, UI_BG0, "");
        lv_obj_center(s.chip_text);
        s.chip_rx = -1;
    } else if (!on && s.chip) {
        lv_obj_delete(s.chip);
        s.chip = 0;
    }
}

static void chip_update(void)
{
    const struct scanner_ch *c = scanner_cur(&s.m->sc);
    int rx = s.m->sc.state == SCNR_RECEIVING && c;

    chip_show(!v.root);                 /* not over the page's own title */
    if (!s.chip)
        return;
    if (rx == s.chip_rx && (!rx || c == s.chip_ch))
        return;
    s.chip_rx = rx;
    s.chip_ch = c;
    lv_label_set_text(s.chip_text, rx ? c->name : tr(STR_SCANNER_SCANNER));
    lv_obj_set_style_bg_color(s.chip, ui_c(rx ? UI_GREEN : UI_AMBER), 0);
}

/* ------------------------------------------------------------ the scanner */

int scanner_ui_running(void)
{
    return s.m != 0;
}

void scanner_ui_stop(void)
{
    if (!s.m)
        return;
    if (s.started && s.in_rx)
        heard_end(s.m->sc.last_open - s.m->sc.rx_start);
    scanner_stop(&s.m->sc);
    scanner_file_close(s.m);
    s.m = 0;
    s.started = 0;
    s.in_rx = 0;
    chip_show(0);
}

static void begin(void)
{
    int wait;

    v.no_channels = 0;
    if (s.m)
        return;
    s.m = scanner_file_open(&wait);
    s.started = 0;
    s.in_rx = 0;
    if (!s.m)
        menu_ui_note(wait ? tr(STR_SCANNER_WAIT) : HEAP_NO_ROOM);
}

/* the groups turned off and the lockouts now into the settings (on the
 * card SETTINGS_SAVE_DELAY_MS later), for the next start */
static void keep(void)
{
    struct settings set;
    struct scanner_saved sv;

    if (!s.m || !s.started)
        return;
    scanner_saved_get(&s.m->sc, &sv);
    settings_get(&set);
    scanner_saved_store(&set, &sv);
    settings_set(&set);                 /* not changed: nothing to save */
}

/* the last start's groups and lockouts on @sc, if they are of its list */
static void restore(struct scanner *sc)
{
    struct settings set;
    struct scanner_saved sv;

    settings_get(&set);
    scanner_saved_load(&sv, &set);
    scanner_saved_apply(sc, &sv);
}

/* the file read: the scan begins (on the memories without a file) */
static void loaded(uint32_t now)
{
    struct scanner_mem *m = s.m;
    struct scanner_cfg cfg;

    if (m->result != SCNR_R_FILE)
        scanner_list_from_mem(&m->list, memory_get, MEM_N);
    if (!m->list.n) {
        v.no_channels = 1;
        scanner_ui_stop();
        return;
    }
    scanner_cfg_default(&cfg);
    scanner_init(&m->sc, &m->list, &cfg);
    restore(&m->sc);
    scanner_start(&m->sc, now);
    s.started = 1;
}

void scanner_ui_poll(void)
{
    uint32_t now = now_ms(), hz = 0;
    int mode = -1, ev;

    if (!s.m)
        return;
    if (!s.started) {
        if (scanner_file_state() != SCNR_F_LOADED)
            return;
        loaded(now);
        if (!s.m)
            return;
    }
    ev = scanner_poll(&s.m->sc, now, radio.rx ? radio.hz : 0, radio.squelch_open, &hz, &mode);
    if (ev & SCNR_EV_ENDED)
        heard_end(s.m->sc.ended_ms);
    if (ev & SCNR_EV_HEARD)
        heard_begin(now);
    if (ev & SCNR_EV_TUNE)
        radio_request(hz, mode);
    heard_call(now);
    chip_update();
}

/* ------------------------------------------------------------ the page */

static void on_run(lv_event_t *e)
{
    (void)e;
    if (s.m)
        scanner_ui_stop();
    else
        begin();
}

static void on_hold(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started)
        scanner_hold(&s.m->sc, !s.m->sc.hold);
}

static void on_skip(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started)
        scanner_skip(&s.m->sc, now_ms(), SCNR_SKIP_MS);
}

static void on_lockout(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started) {
        scanner_lockout(&s.m->sc, now_ms());
        keep();
    }
}

static void on_unlock(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started) {
        scanner_unlock_all(&s.m->sc);
        keep();
    }
}

static void on_group(lv_event_t *e)
{
    int g = (int)(intptr_t)lv_event_get_user_data(e);

    if (s.m && s.started && g < s.m->list.n_groups) {
        scanner_group_set(&s.m->sc, g, !s.m->sc.on[g], now_ms());
        keep();
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (v.exit)
        v.exit();
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *k = ui_box(v.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, arg);
    return k;
}

static lv_obj_t *key_text(lv_obj_t *k, const char *t)
{
    lv_obj_t *l = ui_text(k, &ui_font_bold_16, UI_FG, t);

    lv_obj_center(l);
    return l;
}

static lv_obj_t *line(int y, const lv_font_t *font, uint32_t colour)
{
    lv_obj_t *l = ui_text(v.root, font, colour, "");

    lv_obj_set_pos(l, 10, y);
    return l;
}

void scanner_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k;

    memset(&v, 0, sizeof v);
    memset(v.look, -1, sizeof v.look);
    memset(v.colour, 0xFF, sizeof v.colour);
    v.root = root;
    v.exit = exit;
    v.status = line(top + 2, &ui_font_bold_16, UI_AMBER);
    v.source = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(v.source, LV_ALIGN_TOP_RIGHT, -10, top + 122);
    v.name = line(top + 18, &ui_font_bold_28, UI_FG);
    v.detail = line(top + 52, &ui_font_semi_14, UI_CYAN);
    v.ids = line(top + 70, &ui_font_semi_14, UI_FG);
    for (int g = 0; g < SCNR_GROUPS; g++) {
        v.group[g] = key(8 + g * 58, top + 90, 56, 28, on_group, (void *)(intptr_t)g);
        v.group_text[g] = ui_text(v.group[g], &ui_font_semi_12, UI_FG, "");
        lv_obj_center(v.group_text[g]);
        lv_obj_add_flag(v.group[g], LV_OBJ_FLAG_HIDDEN);
    }
    v.heard_head = line(top + 122, &ui_font_semi_12, UI_DIM);
    for (int i = 0; i < SCNR_RECENT; i++)
        v.heard[i] = line(top + 136 + i * 13, &ui_font_semi_12, UI_FG);
    v.run_text = key_text(key(8, top + 188, 64, 36, on_run, 0), "");
    v.hold_key = key(76, top + 188, 58, 36, on_hold, 0);
    key_text(v.hold_key, tr(STR_SCANNER_HOLD));
    key_text(key(138, top + 188, 56, 36, on_skip, 0), tr(STR_SCANNER_SKIP));
    key_text(key(198, top + 188, 82, 36, on_lockout, 0), tr(STR_SCANNER_LOCKOUT));
    v.unlock_text = key_text(key(284, top + 188, 90, 36, on_unlock, 0), "");
    k = key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, top + 188, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0);
    ui_return_icon(k);
    begin();                            /* already running: as it is */
    scanner_ui_update();
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

static void set_colour(lv_obj_t *l, uint32_t *now, uint32_t c)
{
    if (*now != c) {
        *now = c;
        lv_obj_set_style_text_color(l, ui_c(c), 0);
    }
}

static void set_look(lv_obj_t *o, int8_t *now, int look)
{
    if (*now != look) {
        *now = (int8_t)look;
        ui_tile_style(o, (enum ui_tile_look)look);
    }
}

/* one reception, short, for the page */
static void heard_text(char *t, int size, const struct scanner_heard *h)
{
    char when[12] = "--:--:--", ids[32] = "";

    if (h->date)
        lv_snprintf(when, sizeof when, "%02u:%02u:%02u", (unsigned)(h->sod / 3600), (unsigned)(h->sod / 60 % 60),
                    (unsigned)(h->sod % 60));
    if (h->crypt)
        lv_snprintf(ids, sizeof ids, "  %s", tr(STR_SCANNER_ENCRYPTED));
    else if (h->ids)
        lv_snprintf(ids, sizeof ids, h->to_group ? "  TG %u" : "  -> %u", (unsigned)h->dst);
    lv_snprintf(t, size, "%s  %u.%04u  %s  %s  %u s%s", when, (unsigned)(h->hz / 1000000),
                (unsigned)(h->hz / 100 % 10000), h->group, h->name, (unsigned)h->len_s, ids);
}

static void update_status(uint32_t now, const struct scanner_ch *c)
{
    struct scanner_mem *m = s.m;
    char t[96];
    uint32_t colour = UI_AMBER;
    const char *st;

    if (!m) {
        st = v.no_channels ? tr(STR_SCANNER_NO_CHANNELS) : tr(STR_SCANNER_STOPPED);
        colour = v.no_channels ? UI_RED : UI_DIM;
    } else if (!s.started) {
        st = tr(STR_SCANNER_LOADING);
    } else if ((int32_t)(s.crypt_until - now) > 0) {
        st = tr(STR_SCANNER_ENCRYPTED);
        colour = UI_RED;
    } else if (m->sc.state == SCNR_EMPTY) {
        st = tr(STR_SCANNER_NOTHING_TO_SCAN);
        colour = UI_RED;
    } else if (m->sc.state == SCNR_RECEIVING) {
        st = m->sc.hold ? tr(STR_SCANNER_HOLD) : c && (c->flags & SCNR_PRI) ? tr(STR_SCANNER_PRIORITY)
                                                                         : tr(STR_SCANNER_RECEIVING);
        colour = UI_GREEN;
    } else {
        st = m->sc.hold ? tr(STR_SCANNER_HOLD) : tr(STR_SCANNER_SCANNING);
    }
    set_text(v.status, st);
    set_colour(v.status, &v.colour[SCNR_GROUPS], colour);
    if (!m) {
        if (v.no_channels)
            lv_snprintf(t, sizeof t, tr(STR_SCANNER_NO_FILE), scanner_file_path());
        else
            t[0] = 0;
    } else if (!s.started) {
        lv_snprintf(t, sizeof t, "%s", scanner_file_path());
    } else if (m->result == SCNR_R_FILE) {
        lv_snprintf(t, sizeof t, tr(STR_SCANNER_FROM_FILE), scanner_file_path(), m->list.n, m->list.n_groups,
                    m->list.bad);
    } else {
        lv_snprintf(t, sizeof t, tr(STR_SCANNER_FROM_MEMORY), m->list.n);
    }
    set_text(v.source, t);
}

static void update_channel(const struct scanner_ch *c)
{
    struct scanner_mem *m = s.m;
    char t[80];

    set_text(v.name, c ? c->name : "");
    if (c)
        lv_snprintf(t, sizeof t, "%u.%06u MHz  %s  %s%s", (unsigned)(c->hz / 1000000), (unsigned)(c->hz % 1000000),
                    memory_mode_name(c->mode), m->list.group[c->group], c->flags & SCNR_PRI ? "  PRI" : "");
    else
        t[0] = 0;
    set_text(v.detail, t);
    t[0] = 0;
    if (c && s.in_rx && s.rx.hz == c->hz && s.rx.ids)
        lv_snprintf(t, sizeof t, s.rx.to_group ? tr(STR_SCANNER_TG_FROM) : tr(STR_SCANNER_TO_FROM),
                    (unsigned)s.rx.dst, (unsigned)s.rx.src);
    set_text(v.ids, t);
}

void scanner_ui_update(void)
{
    struct scanner_mem *m = s.m;
    const struct scanner_ch *c;
    char t[96];
    int n_groups;

    if (!v.root)
        return;
    c = m && s.started ? scanner_cur(&m->sc) : 0;
    update_status(now_ms(), c);
    update_channel(c);
    n_groups = m && s.started ? m->list.n_groups : 0;
    for (int g = 0; g < SCNR_GROUPS; g++) {
        if (g >= n_groups) {
            lv_obj_add_flag(v.group[g], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(v.group[g], LV_OBJ_FLAG_HIDDEN);
        set_text(v.group_text[g], m->list.group[g]);
        set_look(v.group[g], &v.look[g], m->sc.on[g] ? UI_TILE_CYAN : UI_TILE_OFF);
        set_colour(v.group_text[g], &v.colour[g], m->sc.on[g] ? UI_FG : UI_DIM);
    }
    set_text(v.heard_head, m && m->n_recent ? tr(STR_SCANNER_HEARD) : tr(STR_SCANNER_NOTHING_HEARD));
    for (int i = 0; i < SCNR_RECENT; i++) {
        t[0] = 0;
        if (m && i < m->n_recent)
            heard_text(t, sizeof t, &m->recent[i]);
        set_text(v.heard[i], t);
    }
    set_text(v.run_text, m ? tr(STR_SCANNER_STOP) : tr(STR_SCANNER_START));
    set_look(v.hold_key, &v.look[SCNR_GROUPS], m && s.started && m->sc.hold ? UI_TILE_AMBER : UI_TILE_NORMAL);
    lv_snprintf(t, sizeof t, tr(STR_SCANNER_UNLOCK), m && s.started ? scanner_locked(&m->sc) : 0);
    set_text(v.unlock_text, t);
}

void scanner_ui_closed(void)
{
    v.root = 0;
    if (s.m && !s.started)
        scanner_ui_stop();              /* still reading: not wanted now */
}
