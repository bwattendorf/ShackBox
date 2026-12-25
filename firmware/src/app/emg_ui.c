/* MENU > DIGITAL > EMERGENCY: see emg_ui.h. Receive and logging only. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "charger.h"
#include "cp_tune.h"
#include "dig_ui.h"
#include "display.h"
#include "emg.h"
#include "emg_card.h"
#include "emg_ui.h"
#include "entry.h"
#include "gps.h"
#include "heap_room.h"
#include "keys.h"
#include "lang.h"
#include "log.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "popup.h"
#include "radio.h"
#include "sd_paths.h"
#include "settings.h"
#include "stn_offer.h"
#include "theme.h"

#undef LOG_TAG
#define LOG_TAG "emerg"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define ROW_H    18
#define ROWS     6
#define LIST_Y   22
#define SEL_BG   0x0E6A80               /* the row picked, as MEMORY's */
#define BATT_S   60                     /* a battery sample a minute */

static struct emg_trig trig;            /* the quick presses: always (no page needed) */

static struct {
    lv_obj_t *root, *status, *row[ROWS], *row_l[ROWS], *sched, *batt, *left, *log_l, *note;
    lv_obj_t *kind_val, *ask, *ask_secs;
    void (*exit)(void), (*close)(void);
    int built, by_key, on, top;              /* on: confirmed, emergency mode */
    struct emg_confirm confirm;
    uint16_t cp_from;                   /* the code plug channel the page was opened on (cp_tune.h) */
    struct emg_saved saved;
    struct emg_mem *mem;
    int wait_mem;                       /* the last block still being written out: asked again */
    int loaded;                         /* the card's files taken (nets parsed) */
    int nets, picked, first, dirty;
    char error[96];                     /* the net list's error, "" none */
    struct emg_curve curve;
    uint32_t batt_at;                   /* s: the last sample; 0 none yet */
    int secs_shown;
    int kind;                           /* the next entry's kind, 0 check-in .. 6 note */
    char call[UI_ENTRY_MAX + 1];        /* the entry being made: its call, typed first */
    int want_note;                      /* the note's entry to open (after the call's closed) */
    char last[64];                      /* the last entry, for the page */
    int entries;
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static uint32_t hz_now(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

static const char *kind_name(int k)
{
    static const uint16_t names[] = {
        STR_EMG_KIND_CHECK_IN, STR_EMG_KIND_CHECK_OUT, STR_EMG_KIND_ROUTINE, STR_EMG_KIND_WELFARE,
        STR_EMG_KIND_PRIORITY, STR_EMG_KIND_EMERGENCY, STR_EMG_KIND_NOTE,
    };

    return tr_id(names[k >= 0 && k < (int)(sizeof names / sizeof names[0]) ? k : 0]);
}

/* ------------------------------------------------------------ the quick presses */

int emg_ui_key(const struct input_event *e)
{
    struct settings s;
    int r;

    if (e->type != INPUT_KEY)
        return 0;
    settings_get(&s);
    r = emg_trig_key(&trig, s.emg_key, e->id, e->value, now_ms());
    if (r == 1 && !u.built) {
        LOGW("emergency mode asked by %d quick presses of %s", emg_presses_of(s.emg_key), key_name(e->id));
        menu_ui_emergency();            /* the confirm screen: nothing changes before CONFIRM */
    }
    return r >= 0;
}

/* ------------------------------------------------------------ keys */

static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, const char *name,
                     lv_obj_t **val)
{
    lv_obj_t *k = ui_box(parent, x, y, w, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, val ? 1 : 9);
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

/* @l's text set only when it changes (each pass would redraw it) */
static void set_text(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

/* ------------------------------------------------------------ entering and leaving */

/* the confirm screen away: hidden, and deleted with the page (never
 * deleted later than the page itself) */
static void ask_close(void)
{
    if (u.ask)
        lv_obj_add_flag(u.ask, LV_OBJ_FLAG_HIDDEN);
    u.ask = 0;
    u.ask_secs = 0;
}

static void cancel(void)
{
    emg_confirm_cancel(&u.confirm);
    ask_close();
    if (u.by_key ? u.close : u.exit)
        (u.by_key ? u.close : u.exit)();
}

static void on_cancel(lv_event_t *e)
{
    (void)e;
    cancel();
}

/* the card's block (the files asked for), with the ADIF file's header */
static void take_block(void)
{
    u.mem = emg_card_open(&u.wait_mem);
    if (u.mem && sbx_emg_log_adif_header(u.mem->adif_head, sizeof u.mem->adif_head) < 0)
        u.mem->adif_head[0] = 0;
}

/* CONFIRM: the screen dimmed, the files asked for, the log begun */
static void enter(void)
{
    struct settings s;
    struct emg_look now = { display_backlight, display_saver_min }, set;

    settings_get(&s);
    if (!emg_work()) {                  /* the library's list and log: the heap's while it is on */
        void *w = page_mem_take(emg_work_size(), "emergency nets and log");

        if (emg_work_attach(w)) {
            if (w)
                vPortFree(w);
            lv_snprintf(u.error, sizeof u.error, "%s", HEAP_NO_ROOM);   /* no nets, nothing logged */
        }
    }
    emg_enter(&u.saved, &now, &set);
    display_backlight = set.backlight;  /* the gui task follows (display_ui_tick) */
    display_saver_min = set.saver_min;
    s.my_call[sizeof s.my_call - 1] = 0;
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    sbx_emg_log_set_call_in(emg_work(), s.my_call[0] ? s.my_call : s.ft8_call);
    sbx_emg_log_clear_in(emg_work());   /* the card keeps every entry; RAM the session's */
    sbx_emg_nets_load_in(emg_work(), (const uint8_t *)"", 0, 0);
    sbx_emg_batt_reset();
    u.on = 1;
    take_block();
    u.dirty = 1;
    LOGW("emergency mode on (receive only): backlight %d%%, screen saver %d min", set.backlight, set.saver_min);
}

static void on_confirm(lv_event_t *e)
{
    int r = emg_confirm_yes(&u.confirm, now_ms());

    (void)e;
    if (r == -2)
        return;                         /* too soon after it opened: ignored */
    if (r) {
        cancel();
        return;
    }
    ask_close();
    enter();
}

static void build_ask(void)
{
    lv_obj_t *box, *l, *k;

    lv_obj_update_layout(u.root);       /* its height known */
    u.ask = ui_box(u.root, 0, u.top, LV_HOR_RES, lv_obj_get_height(u.root) - u.top);
    lv_obj_add_flag(u.ask, LV_OBJ_FLAG_CLICKABLE);      /* touches stop here */
    lv_obj_set_style_bg_opa(u.ask, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u.ask, ui_c(UI_BG0), 0);
    box = ui_box(u.ask, 0, 0, 400, 188);
    ui_panel_style(box, 8, UI_PANEL, UI_PANEL_HI, UI_AMBER);
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, 30);
    l = ui_text(box, &ui_font_bold_18, UI_AMBER, tr(STR_EMG_ASK_TITLE));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 8);
    l = ui_text(box, &ui_font_semi_14, UI_FG, "");
    lv_label_set_text_fmt(l, tr(STR_EMG_ASK_BODY), EMG_NETS_FILE);
    lv_obj_set_width(l, 380);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 34);
    u.ask_secs = ui_text(box, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(u.ask_secs, LV_ALIGN_TOP_MID, 0, 104);
    k = key(box, 16, 128, 200, 50, on_cancel, tr(STR_EMG_CANCEL), 0);      /* the big one */
    lv_obj_set_style_border_color(k, ui_c(UI_CYAN), 0);
    lv_obj_set_style_border_width(k, 2, 0);
    key(box, 232, 128, 152, 50, on_confirm, tr(STR_EMG_CONFIRM), 0);
    u.secs_shown = -1;
}

/* ------------------------------------------------------------ the page */

/* net @i tuned (receive only): 0, or -1 (said on the page) */
static int tune(int i)
{
    struct sbx_emg_net n;
    int mode;

    if (!u.on || sbx_emg_net_get_in(emg_work(), (uint32_t)i, &n))
        return -1;
    mode = emg_radio_mode(n.mode);
    if (mode < 0 || !radio_can_tune(n.freq_hz) || !radio_mode_ok(mode, n.freq_hz)) {
        menu_ui_note(tr(STR_EMG_CANNOT_TUNE));
        return -1;
    }
    if (!u.saved.tuned)
        u.cp_from = cp_tune_from();
    emg_tuning(&u.saved, hz_now(), radio.mode);         /* the first time: what to go back to */
    radio_request(n.freq_hz, mode);
    return 0;
}

static void on_tune(lv_event_t *e)
{
    (void)e;
    if (u.nets)
        tune(u.picked);
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e) + u.first;

    if (i < u.nets) {
        u.picked = i;
        u.dirty = 1;
        tune(i);
    }
}

static void on_kind(lv_event_t *e)
{
    (void)e;
    u.kind = (u.kind + 1) % 7;
    u.dirty = 1;
}

/* the library's mode code for the radio's mode now */
static uint8_t mode_code(int mode)
{
    switch (mode) {
    case RADIO_AM:     return 2;
    case RADIO_USB:    return 3;
    case RADIO_LSB:    return 4;
    case RADIO_CW:
    case RADIO_CWR:    return 5;
    case RADIO_RTTY:   return 6;
    case RADIO_DV:     return 7;
    case RADIO_DMR:    return 8;
    case RADIO_YSF:    return 9;
    case RADIO_P25:    return 10;
    case RADIO_NXDN48:
    case RADIO_NXDN96: return 11;
    case RADIO_M17:    return 12;
    default:           return 0;    /* FM, WFM */
    }
}

/* the entry: @call (typed first) and @note */
static void add_entry(const char *note)
{
    struct sbx_emg_entry en;
    struct sbx_emg_net n;
    uint32_t hz = hz_now();
    int src, r, t, a;

    memset(&en, 0, sizeof en);
    src = emg_stamp(&gps, now_ms(), &en.date, &en.time);
    if (src < 0) {
        menu_ui_note(tr(STR_EMG_NO_TIME));
        return;
    }
    en.source = (uint8_t)src;
    en.freq_hz = hz;
    en.mode = mode_code(radio.mode);
    en.kind = (uint8_t)u.kind;
    en.station = u.call;
    en.text = note && note[0] ? note : 0;
    /* on the picked net's frequency: its name and mode */
    if (u.nets && !sbx_emg_net_get_in(emg_work(), (uint32_t)u.picked, &n) && hz + 1000 > n.freq_hz && hz < n.freq_hz + 1000) {
        en.net = n.name;
        en.mode = n.mode;
    }
    r = sbx_emg_log_add_in(emg_work(), &en);
    if (r == -4) {                      /* RAM's 64 full: the card has them all */
        sbx_emg_log_clear_in(emg_work());
        r = sbx_emg_log_add_in(emg_work(), &en);
    }
    if (r < 0) {
        menu_ui_note(r == -3 ? tr(STR_EMG_BAD_CALL) : tr(STR_EMG_NOT_LOGGED));
        return;
    }
    u.entries++;
    /* to the card: the block's buffers (the heap's, while the page is open) */
    t = a = -1;
    if (u.mem) {
        t = sbx_emg_log_text_in(emg_work(), (uint32_t)(r - 1), u.mem->rec_text, EMG_REC_TEXT - 2);
        a = sbx_emg_log_adif_in(emg_work(), (uint32_t)(r - 1), u.mem->rec_adif, EMG_REC_ADIF - 2);
    }
    if (t > 0 && a > 0) {
        memcpy(u.mem->rec_text + t, "\r\n", 2);
        memcpy(u.mem->rec_adif + a, "\r\n", 2);
        t += 2;
        a += 2;
    }
    if (t <= 0 || a <= 0 || emg_card_record(u.mem, u.mem->rec_text, t, u.mem->rec_adif, a))
        menu_ui_note(tr(STR_EMG_NOT_ON_CARD));
    lv_snprintf(u.last, sizeof u.last, "%s %s %02u%02uZ%s", u.call, kind_name(u.kind), (unsigned)(en.time / 10000),
                (unsigned)(en.time / 100 % 100), src ? "*" : "");
    u.dirty = 1;
}

static void on_note(const char *text)
{
    add_entry(text);
}

static void on_call(const char *text)
{
    int i = 0;

    for (; text[i] && text[i] != ' ' && i < (int)sizeof u.call - 1; i++)
        u.call[i] = text[i];
    u.call[i] = 0;
    u.want_note = u.call[0] != 0;       /* the note's entry once this one has closed */
}

/* the call being typed: the station's name and state offered beside it */
static void watch_call(const char *text, char *note, int size, uint32_t *colour)
{
    (void)note;
    (void)size;
    (void)colour;
    stn_offer_call(text);
}

static void on_log(lv_event_t *e)
{
    (void)e;
    if (u.on) {
        ui_entry_open(tr(STR_EMG_ENTRY_CALL), UI_ENTRY_CALL, "", 10, on_call);
        ui_entry_watch(watch_call);
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

void emg_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*close)(void), int by_key)
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.close = close;
    u.by_key = by_key;
    u.top = top;
    u.status = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = b;
        u.row_l[i] = clipped(b, 4, 2, LIST_W - 8, &ui_font_semi_12, UI_FG);
    }
    u.sched = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 2, LIST_W - 8, &ui_font_semi_12, UI_CYAN);
    u.batt = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 18, LIST_W - 8, &ui_font_semi_14, UI_FG);
    u.left = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 36, LIST_W - 8, &ui_font_bold_16, UI_GREEN);
    u.log_l = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 56, LIST_W - 8, &ui_font_semi_14, UI_FG);
    u.note = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 74, LIST_W - 8, &ui_font_semi_12, UI_DIM);
    lv_label_set_text(u.note, tr(STR_EMG_NOTE));
    key(root, DIG_UI_KEYS_X, top + 4, DIG_UI_KEY_W, 40, on_tune, tr(STR_EMG_TUNE), 0);
    key(root, DIG_UI_KEYS_X, top + 48, DIG_UI_KEY_W, 40, on_log, tr(STR_EMG_LOG), 0);
    key(root, DIG_UI_KEYS_X, top + 92, DIG_UI_KEY_W, 40, on_kind, tr(STR_EMG_KIND), &u.kind_val);
    ui_return_icon(key(root, DIG_UI_KEYS_X, UI_PAGE_RETURN_Y, DIG_UI_KEY_W, UI_POPUP_RETURN_H,
                       on_return, 0, 0));
    u.built = 1;
    u.dirty = 1;
    emg_confirm_open(&u.confirm, now_ms());
    build_ask();                        /* nothing changes before CONFIRM */
    emg_ui_update();
}

/* the card's files, once read: the nets to the library, the battery's table */
static void take_files(void)
{
    struct sbx_emg_error err;
    int r;

    if (!u.mem) {                       /* no block: asked again while the last one is written out */
        if (u.wait_mem)
            take_block();
        if (!u.mem) {
            if (!u.wait_mem && !u.loaded) {
                lv_snprintf(u.error, sizeof u.error, "%s", HEAP_NO_ROOM);
                u.loaded = 1;
                u.dirty = 1;
            }
            return;
        }
    }
    if (u.loaded || emg_card_state() != EMG_F_LOADED)
        return;
    u.loaded = 1;
    u.dirty = 1;
    memset(&err, 0, sizeof err);
    if (!emg_work()) {
        r = 0;                          /* no room for the list: HEAP_NO_ROOM said (enter) */
    } else if (u.mem->nets_r) {
        err.kind = (uint8_t)u.mem->nets_r;
        sbx_emg_nets_load_in(emg_work(), (const uint8_t *)"", 0, 0);
        r = -1;
    } else {
        r = emg_nets_load(u.mem->nets, u.mem->nets_n, &err);
    }
    if (r < 0) {
        emg_net_error_text(u.error, sizeof u.error, &err);
        u.nets = 0;
    } else {
        u.nets = r;
    }
    if (u.mem->batt_r || emg_curve_parse(&u.curve, (const char *)u.mem->batt, u.mem->batt_n) < 0)
        u.curve.n = 0;
    LOGI("%d nets, battery table %d points", u.nets, u.curve.n);
}

static void draw_rows(void)
{
    struct sbx_emg_net n;
    char t[96];

    if (u.picked < u.first)
        u.first = u.picked;
    if (u.picked >= u.first + ROWS)
        u.first = u.picked - ROWS + 1;
    for (int i = 0; i < ROWS; i++) {
        int k = u.first + i;

        if (k >= u.nets || sbx_emg_net_get_in(emg_work(), (uint32_t)k, &n)) {
            lv_label_set_text(u.row_l[i], i == 0 && !u.nets ? (u.error[0] ? u.error : u.on && u.loaded
                              ? tr(STR_EMG_NO_NETS) : "") : "");
            lv_obj_set_style_text_color(u.row_l[i], ui_c(u.error[0] ? UI_AMBER : UI_DIM), 0);
            lv_obj_set_style_bg_opa(u.row[i], LV_OPA_TRANSP, 0);
            continue;
        }
        emg_net_row(t, sizeof t, &n);
        lv_label_set_text(u.row_l[i], t);
        lv_obj_set_style_text_color(u.row_l[i], ui_c(UI_FG), 0);
        lv_obj_set_style_bg_opa(u.row[i], k == u.picked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    if (u.nets && !sbx_emg_net_get_in(emg_work(), (uint32_t)u.picked, &n) && n.schedule[0])
        lv_snprintf(t, sizeof t, tr(STR_EMG_SCHEDULE), n.schedule);
    else
        t[0] = 0;
    lv_label_set_text(u.sched, t);
    lv_label_set_text(u.kind_val, kind_name(u.kind));
}

/* a battery sample a minute (with the operator's table), and the lines */
static void draw_battery(uint32_t now)
{
    uint32_t s = now / 1000, minutes = 0;
    char t[96];
    int answer = 0;

    if (u.curve.n && charger.ok && charger.vbat_mv > 0 && (!u.batt_at || s - u.batt_at >= BATT_S)) {
        int level = emg_curve_level(&u.curve, charger.vbat_mv);

        u.batt_at = s ? s : 1;
        if (level >= 0)
            sbx_emg_batt_sample(s, (uint16_t)level);
    }
    if (u.curve.n)
        answer = sbx_emg_batt_estimate(&minutes);
    if (charger.ok && charger.vbat_mv > 0)
        lv_snprintf(t, sizeof t, tr(STR_EMG_BATT_LINE), charger.vbat_mv / 1000, charger.vbat_mv % 1000 / 10,
                    charger.idchg_ma / 1000, charger.idchg_ma % 1000 / 10);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_EMG_BATT_NONE));
    set_text(u.batt, t);
    emg_batt_text(t, sizeof t, u.curve.n != 0, answer, minutes);
    set_text(u.left, t);
}

void emg_ui_update(void)
{
    uint32_t now = now_ms(), written = 0, lost = 0, d, tm;
    char t[112], clock[24];
    int err = 0, src;

    if (!u.built)
        return;
    if (u.ask) {                        /* the confirm screen: its count, or cancelled */
        int secs = emg_confirm_secs(&u.confirm, now);

        if (emg_confirm_tick(&u.confirm, now)) {
            LOGI("emergency mode not confirmed: cancelled");
            cancel();
            return;
        }
        if (secs != u.secs_shown && u.ask_secs) {
            u.secs_shown = secs;
            lv_label_set_text_fmt(u.ask_secs, tr(STR_EMG_ASK_SECS), secs);
        }
        return;
    }
    if (!u.on)
        return;
    if (u.want_note && !ui_popup_is_open()) {
        u.want_note = 0;
        ui_entry_open(tr(STR_EMG_ENTRY_NOTE), UI_ENTRY_CALL, "", UI_ENTRY_MAX, on_note);
    }
    stn_offer_poll();
    take_files();
    src = emg_stamp(&gps, now, &d, &tm);
    if (src < 0)
        lv_snprintf(clock, sizeof clock, "%s", tr(STR_EMG_NO_CLOCK));
    else
        lv_snprintf(clock, sizeof clock, "%02u:%02u:%02uZ %s", (unsigned)(tm / 10000), (unsigned)(tm / 100 % 100),
                    (unsigned)(tm % 100), src ? tr(STR_EMG_CLOCK_HELD) : tr(STR_EMG_CLOCK_GPS));
    lv_snprintf(t, sizeof t, tr(STR_EMG_STATUS), u.nets, (unsigned long)(hz_now() / 1000000),
                (unsigned long)(hz_now() % 1000000 / 1000), clock);
    set_text(u.status, t);
    if (u.dirty) {
        u.dirty = 0;
        draw_rows();
    }
    draw_battery(now);
    if (u.mem)
        emg_card_counts(u.mem, &written, &lost, &err);
    lv_snprintf(t, sizeof t, tr(STR_EMG_LOG_LINE), u.entries, (unsigned)written, u.last[0] ? u.last : "-",
                lost || err ? tr(STR_EMG_CARD_TROUBLE) : "");
    set_text(u.log_l, t);
}

int emg_ui_back(void)
{
    if (!u.built || !u.ask)
        return 0;
    cancel();                           /* EXIT on the confirm screen: CANCEL */
    return 1;
}

void emg_ui_dial(int steps)
{
    if (!u.built || !u.on || !u.nets || !steps)
        return;
    u.picked += steps;
    u.picked = u.picked < 0 ? 0 : u.picked >= u.nets ? u.nets - 1 : u.picked;
    u.dirty = 1;
}

void emg_ui_push(void)
{
    if (u.built && u.on && u.nets)
        tune(u.picked);
}

void emg_ui_closed(void)
{
    struct emg_look look;
    uint32_t hz;
    int mode, back;

    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    u.ask = u.ask_secs = 0;             /* deleted with the page */
    u.want_note = 0;
    back = emg_leave(&u.saved, &look, &hz, &mode);
    if (back & EMG_BACK_LOOK) {
        display_backlight = look.backlight;
        display_saver_min = look.saver_min;
    }
    if ((back & EMG_BACK_RADIO) && !cp_tune_home(u.cp_from, hz, mode))
        radio_request(hz, mode);        /* the radio as the page found it */
    if (u.mem)
        emg_card_close(u.mem);          /* the rest written, the block freed */
    u.mem = 0;
    {
        void *w = emg_work_detach();    /* the library's list and log: back to the heap */

        if (w)
            vPortFree(w);
    }
    if (u.on)
        LOGW("emergency mode off: the screen and the radio put back");
    u.on = 0;
}
