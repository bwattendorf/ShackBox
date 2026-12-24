/* MENU > DIGITAL > KEYER: see kmem_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_cfg.h"
#include "dig_cfg2.h"
#include "entry.h"
#include "kmem.h"
#include "kmem_file.h"
#include "kmem_layout.h"
#include "kmem_ui.h"
#include "lib.h"
#include "macro_ui.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "tx_guard.h"
#include "lang.h"

#include "status_bar.h"

_Static_assert(KMEM_RET_W == UI_POPUP_RETURN_W && KMEM_RET_H == UI_POPUP_RETURN_H, "kmem_layout.h: the return key");
_Static_assert(KMEM_STATUS_H == UI_STATUS_HEIGHT, "kmem_layout.h: the status bar");

_Static_assert(SBX_KMEM_CUT_NONE == 0 && SBX_KMEM_CUT_ALL == DIG_CFG_KMEM_CUTS - 1,
               "dig_cfg.h keeps what this page can take");

static const char *const rsts[] = { "599", "579", "559", "339" };
#define RST_N 4

static struct {
    lv_obj_t *root, *row[KMEM_N], *call_k, *nr_k, *rst_k, *cut_k, *macro_k, *tx, *info;
    void (*exit)(void);
    char *buf;                          /* KEYER.TXT's text, KMEM_TEXT_MAX, lent while open */
    int sel, rst, cut, state_shown, dirty;
    int tx_shown;                       /* kmem_tx_why's answer on the TX line */
    int sent_mem, sent_wpm;             /* the last SEND's memory and speed */
    int macros;                         /* the rows: the CW text macros (MACRO), else the memories */
    int sent_macro;                     /* the last SEND was a macro's */
} d;

/* kept while the radio is on: the contact being worked. NR, the serial
 * typed, is saved too (dig_cfg2.h) and read when the page first opens
 * after a start, so a contest goes on where it was */
static char call[12];
static uint32_t nr = 1;
static int nr_restored;
static int loaded;                      /* the library's defaults set once */

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static lv_obj_t *key(int top, int which, lv_event_cb_t cb, const char *name)
{
    struct kmem_box b = kmem_key_box(top, which);
    lv_obj_t *k = ui_box(d.root, b.x, b.y, b.w, b.h);
    lv_obj_t *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    l = ui_text(k, &ui_font_semi_12, UI_FG, name ? name : "");
    lv_obj_center(l);
    return l;
}

/* the station's call and grid from the settings, each field with a NUL
 * after it, for a ctx's pointers: these three fields, not the whole struct
 * settings kept for them */
struct own {
    char ft8_call[sizeof ((struct settings *)0)->ft8_call], end1;
    char my_call[sizeof ((struct settings *)0)->my_call], end2;
    char ft8_grid[sizeof ((struct settings *)0)->ft8_grid], end3;
};

static void ctx(struct sbx_kmem_ctx *c, struct own *s)
{
    memset(s, 0, sizeof *s);
    SETTINGS_FIELD(ft8_call, &s->ft8_call);
    SETTINGS_FIELD(my_call, &s->my_call);
    SETTINGS_FIELD(ft8_grid, &s->ft8_grid);
    memset(c, 0, sizeof *c);
    c->mycall = s->ft8_call[0] ? s->ft8_call : s->my_call;
    c->call = call;
    c->rst = rsts[d.rst];
    c->serial = nr;
    c->grid = s->ft8_grid;
}

/* a kmem_text/kmem_send error as words */
static const char *why_text(int r)
{
    static char t[64];

    if (r == KMEM_TOO_LONG) {
        format(t, sizeof t, tr(STR_KMEM_TOO_LONG), KMEM_SEND_MAX);
        return t;
    }
    return tr_id(r == -3 ? STR_KMEM_EMPTY_FIELD : r == -4 ? STR_KMEM_NOT_SENDABLE : STR_KMEM_BAD_MEMORY);
}

/* TXG_LOCKED's real reason at @wpm (kmem_locked_why) */
static const char *locked_text(int wpm)
{
    return tr_id(kmem_locked_why(wpm) == KMEM_LOCKED_SPEED ? STR_KMEM_LOCKED_SPEED : STR_KMEM_LOCKED);
}

/* the rows as the CW text macros (macro_set.h): label and text, or why
 * it cannot be sent now */
static void show_macros(void)
{
    static char t[SBX_MACRO_TEXT_MAX + 1], line[SBX_MACRO_TEXT_MAX + 32];
    struct macro_set *m = macro_ui_set();
    struct sbx_macro_ctx c;
    char label[SBX_MACRO_LABEL_MAX + 1];

    macro_ui_ctx(&c, call, rsts[d.rst], nr);
    for (int i = 0; i < KMEM_N && i < MACRO_SLOTS; i++) {
        int r = -1, empty = !m || macro_set_label(m, SBX_MACRO_CW, i, label) || !label[0];

        if (empty)
            format(line, sizeof line, "%s F%d  -", d.sel == i ? ">" : " ", i + 1);
        else {
            r = macro_set_text(m, SBX_MACRO_CW, i, &c, t, sizeof t);
            format(line, sizeof line, "%s F%d %s: %s", d.sel == i ? ">" : " ", i + 1, label,
                   r < 0 ? macro_ui_why(r) : t);
        }
        lv_label_set_text(d.row[i], line);
        lv_obj_set_style_text_color(d.row[i], ui_c(d.sel == i ? UI_AMBER : empty || r < 0 ? UI_DIM : UI_FG), 0);
    }
}

static void show(void)
{
    static struct own s;
    struct sbx_kmem_ctx c;
    char t[KMEM_LEN * 2], line[KMEM_LEN * 2 + 16];
    const char *cuts[] = { tr(STR_KMEM_CUT_NONE), "0=T 9=N", tr(STR_KMEM_CUT_ALL) };

    ctx(&c, &s);
    lv_label_set_text(d.macro_k, tr_id(d.macros ? STR_MACRO_MEM_KEY : STR_MACRO_KEY));
    for (int i = 0; i < KMEM_N && !d.macros; i++) {
        int r = kmem_text(i, &c, d.cut, t, sizeof t);

        format(line, sizeof line, "%s M%d  %s", d.sel == i ? ">" : " ", i + 1, r < 0 ? why_text(r) : t);
        lv_label_set_text(d.row[i], line);
        lv_obj_set_style_text_color(d.row[i], ui_c(d.sel == i ? UI_AMBER : r < 0 ? UI_DIM : UI_FG), 0);
    }
    if (d.macros)
        show_macros();
    format(line, sizeof line, "%s %s", tr(STR_KMEM_CALL), call[0] ? call : "-");
    lv_label_set_text(d.call_k, line);
    format(line, sizeof line, "NR %03lu", (unsigned long)nr);
    lv_label_set_text(d.nr_k, line);
    format(line, sizeof line, "RST %s", rsts[d.rst]);
    lv_label_set_text(d.rst_k, line);
    lv_label_set_text(d.cut_k, cuts[d.cut]);
}

static void on_row(lv_event_t *e)
{
    d.sel = (int)(intptr_t)lv_event_get_user_data(e);
    d.dirty = 1;
}

void kmem_ui_dial(int steps)
{
    if (!d.root)
        return;
    d.sel = (d.sel + steps % KMEM_N + KMEM_N) % KMEM_N;
    d.dirty = 1;
}

static void typed_call(const char *text)
{
    if (!d.root || !text)
        return;
    format(call, sizeof call, "%s", text);
    d.dirty = 1;
}

static void typed_nr(const char *text)
{
    unsigned long v = 0;

    if (!d.root || !text || !text[0])
        return;
    for (const char *p = text; *p >= '0' && *p <= '9'; p++)
        v = v * 10 + (unsigned long)(*p - '0');
    nr = v ? (uint32_t)v : 1;
    {
        struct dig_cfg2 c;

        dig_cfg2_load(&c);
        c.kmem.nr = nr;                 /* 1..9999 (four digits typed) */
        dig_cfg2_store(&c);
    }
    d.dirty = 1;
}

static void on_call(lv_event_t *e)
{
    (void)e;
    ui_entry_open(tr(STR_KMEM_TYPE_CALL), UI_ENTRY_CALL, call, 10, typed_call);
    ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
}

static void on_nr(lv_event_t *e)
{
    (void)e;
    ui_entry_open(tr(STR_KMEM_TYPE_NR), UI_ENTRY_DIGITS, "", 4, typed_nr);
    ui_entry_web_enter_ok();        /* its ENT sends nothing (entry.h) */
}

static void on_rst(lv_event_t *e)
{
    (void)e;
    d.rst = (d.rst + 1) % RST_N;
    d.dirty = 1;
}

static void on_cut(lv_event_t *e)
{
    (void)e;
    struct dig_cfg c;

    d.cut = d.cut == SBX_KMEM_CUT_ALL ? SBX_KMEM_CUT_NONE : d.cut + 1;
    d.dirty = 1;
    dig_cfg_load(&c);                   /* kept in the settings file (app/dig_cfg.h, byte 726) */
    c.kmem.cut = d.cut;
    dig_cfg_store(&c);
}

/* MACRO: the rows switched between the memories and the CW text macros
 * (their memory lent while the page is open: none, the note says so) */
static void on_macros(lv_event_t *e)
{
    (void)e;
    if (!d.macros && !macro_ui_set()) {
        menu_ui_note(tr(STR_MACRO_NO_HEAP));
        return;
    }
    d.macros = !d.macros;
    d.dirty = 1;
}

/* SEND: kmem_send only (kmem.h), at the keyer's speed (kmem_wpm) in the
 * radio's mode, a memory or (MACRO) a text macro's text through
 * kmem_send_text, the same way out; the note says what came of it */
/* a CW text macro (the selected row) made into @t: 0, or -1 (refused:
 * the note says why, nothing to send) */
static int macro_text(char *t, int cap)
{
    struct macro_set *m = macro_ui_set();
    struct sbx_macro_ctx mc;
    char line[96];
    int r;

    macro_ui_ctx(&mc, call, rsts[d.rst], nr);
    r = m ? macro_set_text(m, SBX_MACRO_CW, d.sel, &mc, t, cap) : SBX_MACRO_E_WORK;
    if (r >= 0)
        return 0;
    format(line, sizeof line, "F%d: %s", d.sel + 1, macro_ui_why(r));
    menu_ui_note(line);
    return -1;
}

static void on_send(lv_event_t *e)
{
    static struct own s;
    static char t[SBX_MACRO_TEXT_MAX + 1];
    struct sbx_kmem_ctx c;
    char line[160];
    int r, wpm = kmem_wpm();            /* the keyer's speed now, not the settings' field (kmem.h) */
    char tag = d.macros ? 'F' : 'M';

    (void)e;
    ctx(&c, &s);
    if (d.macros && macro_text(t, sizeof t))
        return;                         /* nothing asked: never half a message */
    r = kmem_send(d.macros ? KMEM_SEND_TEXT : d.sel, &c, d.cut, wpm, radio.mode, t,
                  d.macros ? (int)sizeof t : KMEM_LEN * 2);
    if (kmem_tx_why() != TXG_OK || r == TXG_OK) {     /* the TX line's (a second tap leaves the first's) */
        d.sent_mem = d.sel;
        d.sent_wpm = wpm;
        d.sent_macro = d.macros;
    }
    if (r < 0)
        format(line, sizeof line, "%c%d: %s", tag, d.sel + 1, why_text(r));
    else if (r == TXG_OK)
        format(line, sizeof line, tr_id(d.macros ? STR_MACRO_SENDING : STR_KMEM_SENDING), d.sel + 1, wpm);
    else if (r == TXG_TX_OFF)
        format(line, sizeof line, "%s", tr(STR_KMEM_TX_OFF));
    else if (r == TXG_LOCKED)
        format(line, sizeof line, "%s", locked_text(wpm));
    else
        format(line, sizeof line, "%s", tx_guard_why_text(r));
    menu_ui_note(line);
}

static void on_load(lv_event_t *e)
{
    (void)e;
    if (d.buf)
        kmem_file_read(d.buf, KMEM_TEXT_MAX);
}

static void on_save(lv_event_t *e)
{
    int n;

    (void)e;
    if (!d.buf || kmem_file_state() == KMEM_F_BUSY)
        return;
    n = kmem_format(d.buf, KMEM_TEXT_MAX);
    if (n > 0)
        kmem_file_write(d.buf, n);
}

void kmem_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = kmem_rows_y(top);
    struct dig_cfg c;

    if (!nr_restored) {
        struct dig_cfg2 c2;

        nr_restored = 1;
        dig_cfg2_load(&c2);
        nr = c2.kmem.nr;
    }
    memset(&d, 0, sizeof d);
    dig_cfg_load(&c);
    d.cut = c.kmem.cut;                 /* cut numbers as last saved */
    d.root = root;
    d.exit = exit;
    d.state_shown = -1;
    d.tx_shown = KMEM_TX_NONE - 1;      /* none shown yet */
    d.dirty = 1;
    kmem_tx_clear();                    /* the TX line starts empty */
    if (!loaded) {
        sbx_kmem_defaults();
        loaded = 1;
    }
    for (int i = 0; i < KMEM_N; i++, y += KMEM_ROW_H) {
        lv_obj_t *r = ui_box(d.root, KMEM_LBL_X, y, KMEM_ROWS_W, KMEM_ROW_H - 1);

        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        d.row[i] = ui_text(r, &ui_font_semi_12, UI_FG, "");
        lv_obj_set_pos(d.row[i], 4, 1);
        lv_obj_set_width(d.row[i], KMEM_ROWS_W - 8);
        lv_label_set_long_mode(d.row[i], LV_LABEL_LONG_CLIP);
    }
    d.call_k = key(top, KMEM_K_CALL, on_call, 0);
    d.nr_k = key(top, KMEM_K_NR, on_nr, 0);
    d.rst_k = key(top, KMEM_K_RST, on_rst, 0);
    d.cut_k = key(top, KMEM_K_CUT, on_cut, 0);
    key(top, KMEM_K_SEND, on_send, tr(STR_KMEM_SEND));
    key(top, KMEM_K_LOAD, on_load, tr(STR_KMEM_LOAD));
    key(top, KMEM_K_SAVE, on_save, tr(STR_KMEM_SAVE));
    d.macro_k = key(top, KMEM_K_MACRO, on_macros, 0);
    (void)macro_ui_open();              /* the CW text macros lent while open; none: MACRO says so */
    y = kmem_key_box(top, KMEM_K_CALL).y + KMEM_KEY_H + 4;
    d.tx = ui_text(d.root, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_set_pos(d.tx, KMEM_LBL_X, y);
    d.info = ui_text(d.root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(d.info, KMEM_LBL_X, y + 16);

    {
        struct kmem_box b = kmem_key_box(top, KMEM_K_RETURN);
        lv_obj_t *k = ui_box(d.root, b.x, b.y, b.w, b.h);

        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
        ui_return_icon(k);
    }

    d.buf = page_mem_take(KMEM_TEXT_MAX, "keyer memories");
    if (d.buf)
        kmem_file_read(d.buf, KMEM_TEXT_MAX);
    else
        lv_label_set_text(d.info, tr(STR_KMEM_NO_HEAP));
    kmem_ui_update();
}

void kmem_ui_update(void)
{
    int st;

    if (!d.root)
        return;
    st = kmem_file_state();
    if (st != d.state_shown && d.buf) {
        char t[96];
        int bad = 0, n;

        d.state_shown = st;
        switch (st) {
        case KMEM_F_READ:
            n = kmem_parse(d.buf, kmem_file_len(), &bad);
            format(t, sizeof t, tr(STR_KMEM_READ), n, bad);
            d.dirty = 1;
            break;
        case KMEM_F_SAVED:
            format(t, sizeof t, "%s", tr(STR_KMEM_SAVED));
            break;
        case KMEM_F_NOFILE:
            format(t, sizeof t, "%s", tr(STR_KMEM_NO_FILE));
            break;
        case KMEM_F_BUSY:
            format(t, sizeof t, "%s", tr(STR_KMEM_BUSY));
            break;
        case KMEM_F_NONE:
            t[0] = 0;
            break;
        default:
            format(t, sizeof t, "%s", tr(STR_KMEM_CARD));
            break;
        }
        lv_label_set_text(d.info, t);
    }
    if (d.dirty) {
        d.dirty = 0;
        show();
    }
    {   /* what the last SEND came to (kmem.h kmem_tx_why): Transmit OFF
         * first; "sending" while it waits or goes out; else why it was
         * refused, tx_guard's own reason when the radio task refused it */
        int why = kmem_tx_why();

        if (why != d.tx_shown) {
            char t[96];

            if (why == KMEM_TX_NONE)
                t[0] = 0;
            else if (why == TXG_OK)
                format(t, sizeof t, tr_id(d.sent_macro ? STR_MACRO_SENDING : STR_KMEM_SENDING), d.sent_mem + 1,
                       d.sent_wpm);
            else if (why == TXG_TX_OFF)
                format(t, sizeof t, "%s", tr(STR_KMEM_TX_OFF));
            else if (why == TXG_LOCKED)
                format(t, sizeof t, "%s", locked_text(d.sent_wpm));
            else if (why < 0)
                format(t, sizeof t, "%c%d: %s", d.sent_macro ? 'F' : 'M', d.sent_mem + 1, why_text(why));
            else
                format(t, sizeof t, tr(STR_KMEM_REFUSED), tx_guard_why_text(why));
            lv_label_set_text(d.tx, t);
            d.tx_shown = why;
        }
    }
}

void kmem_ui_closed(void)
{
    kmem_file_cancel();
    macro_ui_close();                   /* the macros' memory back */
    if (d.buf)
        vPortFree(d.buf);
    d.buf = 0;
    d.root = 0;
}
