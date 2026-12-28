/* The RTTY receive page: see rtty_ui.h */
#include <string.h>
#include "dig_cfg.h"
#include "dig_rx.h"
#include "dig_tune.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "rtty_ui.h"
#include "rtty_tx.h"
#include "kit_qso.h"
#include "kit_radio.h"
#include "tx_guard.h"
#include "kit_page.h"
#include "theme.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "macro_ui.h"
#include "stn_touch.h"

#define SPAN_HZ  3000                   /* across the waterfall */
#define STEP_HZ  10                     /* a MULTI step */
#define SNAP     4                      /* a touch: the signal this many bins either side */
#define SNAP_MIN10 60                   /* .. 6 dB over the floor */
#define KEY_H    28                     /* six keys over the return key */
#define KEY_DY   31

/* as last left, kept in the settings file (app/dig_cfg.h, bytes 640..645)
 * and read again when the page opens. At first 2125 Hz mark, 170 Hz
 * shift, space above: the amateur custom, in LSB */
static int mark = 2125, shift_i, baud_i, rev, usos = 1;

static struct {
    struct dig_page p;
    lv_obj_t *mark_line, *space_line, *shift_val, *baud_val, *rev_val, *uos_val;
    lv_obj_t *kbd_panel, *kbd_ta;       /* the TX line, while open */
    int mark_shown, space_shown, keys_shown, sig_shown;
} r;

/* the main receiver as it is now */
static struct kit_rx rx_now(void)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    return r;
}

/* the choices as last saved (every change is saved, so the settings are
 * never behind these) */
static void load(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    mark = d.rtty.mark;
    shift_i = d.rtty.shift_i;
    baud_i = d.rtty.baud_i;
    rev = d.rtty.rev;
    usos = d.rtty.usos;
}

/* the page's choices into the settings (saved a few seconds later) */
static void save(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.rtty.mark = mark;
    d.rtty.shift_i = shift_i;
    d.rtty.baud_i = baud_i;
    d.rtty.rev = rev;
    d.rtty.usos = usos;
    dig_cfg_store(&d);
}

static void start(void)
{
    struct dig_rtty_cfg cfg;

    mark = dig_rtty_mark(mark, dig_shift_hz[shift_i], rev);
    cfg.baud = baud_i;
    cfg.mark_hz = mark;
    cfg.shift_hz = dig_shift_hz[shift_i];
    cfg.reverse = rev;
    cfg.usos = usos;
    dig_rx_rtty(&cfg);
    save();
}

static void on_shift(lv_event_t *e)
{
    (void)e;
    shift_i = (shift_i + 1) % DIG_SHIFTS;
    start();
}

static void on_baud(lv_event_t *e)
{
    (void)e;
    baud_i = (baud_i + 1) % DIG_BAUDS;
    start();
}

static void on_rev(lv_event_t *e)
{
    (void)e;
    rev = !rev;
    start();
}

static void on_uos(lv_event_t *e)
{
    (void)e;
    usos = !usos;
    start();
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    dig_rx_clear();
}

/* The TX line: Baudot's characters (the keyboard's own upper case, the
 * rest refused), sent with the page's tones and speed (rtty_tx.h:
 * locked until its bench check; Transmit OFF and the rest refuse, the
 * note says why) */
static void close_line(void)
{
    if (r.kbd_panel)
        lv_obj_delete_async(r.kbd_panel);
    r.kbd_panel = r.kbd_ta = 0;
}

static void on_line(lv_event_t *e)
{
    int why;

    if (lv_event_get_code(e) == LV_EVENT_READY && r.kbd_ta) {
        why = rtty_tx_send(lv_textarea_get_text(r.kbd_ta), baud_i, mark, dig_shift_hz[shift_i], rev,
                           rx_now().hz, rx_now().mode);
        if (why != TXG_OK) {
            kit_note(why == TXG_LOCKED && rtty_tx_locked() ? tr(STR_RTTY_TX_LOCKED)
                         : why == TXG_NO_MODE ? tr(STR_RTTY_TX_USB_LSB) : gen_tx_why_tr(why));
            return;                     /* the line kept: try again */
        }
    }
    close_line();
}

static void on_tx(lv_event_t *e)
{
    lv_obj_t *kb;
    int ph = lv_obj_get_height(r.p.root) - r.p.top - 4;

    (void)e;
    close_line();
    if (!rtty_tx_mode_ok(rx_now().mode)) {
        /* the page receives in RTTY mode too, but sends only in USB or
           LSB (rtty_tx_mode_ok): said before a line is typed (#109 A8) */
        kit_note(tr(STR_RTTY_TX_USB_LSB));
        return;
    }
    r.kbd_panel = ui_box(r.p.root, 0, r.p.top, LV_HOR_RES, ph);
    ui_panel_style(r.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(r.kbd_panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_pos(ui_text(r.kbd_panel, &ui_font_semi_14, UI_DIM, tr(STR_RTTY_TX_LINE)), 10, 4);
    r.kbd_ta = lv_textarea_create(r.kbd_panel);
    lv_textarea_set_one_line(r.kbd_ta, true);
    lv_textarea_set_accepted_chars(r.kbd_ta, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 /?,.-");
    lv_textarea_set_max_length(r.kbd_ta, RTTY_TX_TEXT - 1);
    lv_obj_set_size(r.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(r.kbd_ta, 10, 24);
    kb = lv_keyboard_create(r.kbd_panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
    macro_ui_row(r.kbd_panel, 10, 64, LV_HOR_RES - 20, 24, SBX_MACRO_RTTY, r.kbd_ta);  /* into the line: ENTER sends */
    lv_obj_set_size(kb, LV_HOR_RES, ph - 92);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, r.kbd_ta);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_CANCEL, 0);
}

/* a touch on the waterfall: the mark on the signal there */
static void on_wf(lv_event_t *e)
{
    int bin = DIG_HZ_BIN(dig_page_touch_hz(&r.p));

    (void)e;
    bin = dig_snap(r.p.db, r.p.bins, bin, SNAP, r.p.floor10, SNAP_MIN10);
    mark = DIG_BIN_HZ(bin);
    start();
}

/* LOG: the call tapped in the received text onto the confirm card (none
 * tapped: it opens the call entry). Keys nothing. */
static void on_log(lv_event_t *e)
{
    char call[16];

    (void)e;
    stn_last_text_call(call, sizeof call);
    kit_qso_log(call, "RTTY", "", "599", "599");
}

void rtty_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const scale[4] = { "0", "1 kHz", "2 kHz", "3 kHz" };

    load();                             /* as last saved */
    memset(&r, 0, sizeof r);
    (void)macro_ui_open();              /* the macros lent while open; none: no macro keys */
    dig_page_build(&r.p, root, top, exit, SPAN_HZ, scale, DIG_RTTY_LO);
    stn_touch_text(r.p.text);           /* a call in the text tapped: its station */
    dig_page_log_key(&r.p, on_log);
    kit_qso_set_busy(rtty_tx_on_air);   /* never over the stop key, also before it is on the air */
    lv_obj_add_event_cb(r.p.wf, on_wf, LV_EVENT_CLICKED, 0);
    r.space_line = dig_page_line(&r.p, UI_CYAN);
    r.mark_line = dig_page_line(&r.p, UI_AMBER);
    dig_page_key(&r.p, top + 2, KEY_H, on_shift, tr(STR_RTTY_SHIFT), &r.shift_val);
    dig_page_key(&r.p, top + 2 + KEY_DY, KEY_H, on_baud, tr(STR_RTTY_BAUD), &r.baud_val);
    dig_page_key(&r.p, top + 2 + 2 * KEY_DY, KEY_H, on_rev, tr(STR_RTTY_REV), &r.rev_val);
    dig_page_key(&r.p, top + 2 + 3 * KEY_DY, KEY_H, on_uos, tr(STR_RTTY_UOS), &r.uos_val);
    dig_page_key(&r.p, top + 2 + 4 * KEY_DY, KEY_H, on_clear, tr(STR_RTTY_CLEAR), 0);
    dig_page_key(&r.p, top + 2 + 5 * KEY_DY, KEY_H, on_tx, tr(STR_RTTY_TX), 0);
    dig_page_return(&r.p, top + 190);
    r.mark_shown = r.space_shown = r.keys_shown = r.sig_shown = -1;
    start();
}

static void on_off(lv_obj_t *l, int on)
{
    lv_label_set_text(l, on ? tr(STR_RTTY_ON) : tr(STR_RTTY_OFF));
    lv_obj_set_style_text_color(l, ui_c(on ? UI_CYAN : UI_DIM), 0);
}

void rtty_ui_update(void)
{
    struct dig_rx_status s;
    const char *problem;
    int space = dig_space_hz(mark, dig_shift_hz[shift_i], rev);
    int keys = ((shift_i * DIG_BAUDS + baud_i) * 2 + rev) * 2 + usos;
    char t[96];
    int sig;

    rtty_tx_poll();                     /* the line's transmission ended when it is out */
    if (!r.p.root)
        return;
    dig_page_update(&r.p);
    dig_rx_status(&s);
    if (mark != r.mark_shown) {
        r.mark_shown = mark;
        dig_page_line_at(&r.p, r.mark_line, mark);
    }
    if (space != r.space_shown) {
        r.space_shown = space;
        dig_page_line_at(&r.p, r.space_line, space);
    }
    if (keys != r.keys_shown) {
        r.keys_shown = keys;
        lv_label_set_text_fmt(r.shift_val, "%d", dig_shift_hz[shift_i]);
        lv_label_set_text(r.baud_val, dig_baud_name[baud_i]);
        on_off(r.rev_val, rev);
        on_off(r.uos_val, usos);
    }
    sig = s.mode == DIG_RTTY && s.signal;
    lv_snprintf(t, sizeof t, tr(STR_RTTY_BD_MARK_HZ_SPACE), dig_baud_name[baud_i], mark,
                space, sig ? tr(STR_RTTY_SIGNAL) : "");
    dig_page_set(r.p.info, r.p.info_shown, t);
    if (sig != r.sig_shown) {
        r.sig_shown = sig;
        lv_obj_set_style_text_color(r.p.info, ui_c(sig ? UI_GREEN : UI_FG), 0);
    }
    problem = dig_page_radio_problem(1);
    if (rtty_tx_on_air())
        lv_snprintf(t, sizeof t, "%s", tr(STR_RTTY_TX));     /* sending */
    else if (problem)
        lv_snprintf(t, sizeof t, "%s", problem);
    else if (s.no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (s.mode != DIG_RTTY)
        lv_snprintf(t, sizeof t, tr(STR_RTTY_STARTING_THE_DECODER));
    else if (s.bad)
        lv_snprintf(t, sizeof t, tr(STR_RTTY_THE_DECODER_REFUSED_THESE));
    else if (!s.signal)
        lv_snprintf(t, sizeof t, tr(STR_RTTY_NO_TONE_PAIR_TOUCH));
    else
        lv_snprintf(t, sizeof t, tr(STR_RTTY_TONES_HEARD_NO_TEXT));
    dig_page_set(r.p.status, r.p.status_shown, t);
}

void rtty_ui_dial(int steps)
{
    if (!r.p.root)
        return;
    mark += steps * STEP_HZ;
    start();
}

void rtty_ui_closed(void)
{
    rtty_tx_stop();                     /* nobody left to end it: now */
    r.kbd_panel = r.kbd_ta = 0;         /* deleted with the page */
    dig_page_closed(&r.p);       /* the waterfall's pixels given back */
    macro_ui_close();                   /* the macros' memory back */
    dig_rx_off();
}
