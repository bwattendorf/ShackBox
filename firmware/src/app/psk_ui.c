/* The PSK receive page: see psk_ui.h */
#include <string.h>
#include "dig_cfg.h"
#include "dig_rx.h"
#include "dig_tune.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "menu_ui.h"
#include "psk_dec.h"
#include "psk_tx.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "tx_guard.h"
#include "psk_ui.h"
#include "theme.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "macro_ui.h"
#include "stn_touch.h"
#include "kit_qso.h"

#define SPAN_HZ  3000                   /* across the waterfall */
#define STEP_HZ  2                      /* a MULTI step */
#define SNAP     2                      /* a touch: the signal this many bins either side */
#define SNAP_MIN10 60                   /* .. 6 dB over the floor */
#define LO_HZ    200                    /* where the carrier may be put */
#define HI_HZ    3000
#define KEY_H    34
#define KEY_DY   37

/* the main receiver as it is now */
static struct kit_rx rx_now(void)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    return r;
}

static const int sql_steps[] = { 0, 15, PSK_DEC_SQUELCH, 50, 70 };
#define SQL_N ((int)(sizeof sql_steps / sizeof sql_steps[0]))

/* as last left, kept in the settings file (app/dig_cfg.h, bytes 649..653)
 * and read again when the page opens. At first PSK31 at 1000 Hz, AFC on,
 * the decoder's squelch */
static int hz = 1000, mode = PSK_UI_31, afc = 1, sql_i = 2;
static unsigned tune;                   /* counts the tunings (dig_psk_cfg.tune) */
_Static_assert(SQL_N == DIG_CFG_PSK_SQLS && LO_HZ == DIG_CFG_PSK_LO && HI_HZ == DIG_CFG_PSK_HI,
               "dig_cfg.h keeps what this page can take");

/* the label for a page mode (PSK_UI_*) */
static const char *mode_name(int m)
{
    return m == PSK_UI_63 ? tr(STR_PSK_PSK63) : m == PSK_UI_125 ? tr(STR_PSK_PSK125) : tr(STR_PSK_PSK31);
}

/* the mode the MODE key would move to from @m (31 -> 63 -> 125 -> 31) */
static int mode_next(int m)
{
    return m == PSK_UI_31 ? PSK_UI_63 : m == PSK_UI_63 ? PSK_UI_125 : PSK_UI_31;
}

static void load(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    hz = d.psk.hz;
    mode = d.psk.mode == PSK_UI_63 ? PSK_UI_63 : d.psk.mode == PSK_UI_125 ? PSK_UI_125 : PSK_UI_31;
    afc = d.psk.afc;
    sql_i = d.psk.sql_i;
}

/* the page's choices into the settings (saved a few seconds later) */
static void save(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.psk.hz = hz;
    d.psk.mode = mode;
    d.psk.afc = afc;
    d.psk.sql_i = sql_i;
    dig_cfg_store(&d);
}

static struct {
    struct dig_page p;
    lv_obj_t *line, *mode_val, *afc_val, *sql_val;
    lv_obj_t *kbd_panel, *kbd_ta;       /* the TX line, while it is open */
    int line_shown, keys_shown, sig_shown;
} r;

static int clamp_hz(int f)
{
    return f < LO_HZ ? LO_HZ : f > HI_HZ ? HI_HZ : f;
}

static void start(void)
{
    struct dig_psk_cfg c = { mode, clamp_hz(hz), afc, sql_steps[sql_i], tune };

    hz = c.hz;
    dig_rx_psk(&c);
    save();
}

/* a new tuning: the decoder starts again at hz */
static void retune(void)
{
    tune++;
    start();
}

static void on_mode(lv_event_t *e)
{
    (void)e;
    mode = mode_next(mode);
    retune();
}

static void on_afc(lv_event_t *e)
{
    (void)e;
    afc = !afc;
    start();
}

static void on_sql(lv_event_t *e)
{
    (void)e;
    sql_i = (sql_i + 1) % SQL_N;
    start();
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    dig_rx_clear();
}

/* The TX line: the text, sent in the page's mode with the carrier where
 * the page has it (psk_tx.h: locked until its bench check, and refused
 * while the ARM's transmit audio is compiled off; the note says why) */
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
        why = psk_tx_send(lv_textarea_get_text(r.kbd_ta), mode, hz, rx_now().hz, rx_now().mode);
        if (why != TXG_OK) {
            kit_note(why == TXG_NO_MODE ? "PSK TX: USB or LSB only" : gen_tx_why_tr(why));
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
    r.kbd_panel = ui_box(r.p.root, 0, r.p.top, LV_HOR_RES, ph);
    ui_panel_style(r.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(r.kbd_panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_pos(ui_text(r.kbd_panel, &ui_font_semi_14, UI_DIM, tr(STR_PSK_TX_LINE)), 10, 4);
    r.kbd_ta = lv_textarea_create(r.kbd_panel);
    lv_textarea_set_one_line(r.kbd_ta, true);
    lv_textarea_set_max_length(r.kbd_ta, PSK_TX_TEXT - 1);
    lv_obj_set_size(r.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(r.kbd_ta, 10, 24);
    kb = lv_keyboard_create(r.kbd_panel);
    macro_ui_row(r.kbd_panel, 10, 64, LV_HOR_RES - 20, 24, SBX_MACRO_PSK, r.kbd_ta);  /* into the line: ENTER sends */
    lv_obj_set_size(kb, LV_HOR_RES, ph - 92);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, r.kbd_ta);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_CANCEL, 0);
}

/* a touch on the waterfall: the carrier on the signal there */
static void on_wf(lv_event_t *e)
{
    int bin = DIG_HZ_BIN(dig_page_touch_hz(&r.p));

    (void)e;
    bin = dig_snap(r.p.db, r.p.bins, bin, SNAP, r.p.floor10, SNAP_MIN10);
    hz = DIG_BIN_HZ(bin);
    retune();
}

/* LOG: the call the operator tapped in the received text onto the confirm
 * card (none tapped: it opens the call entry). Keys nothing. */
static void on_log(lv_event_t *e)
{
    char call[16];

    (void)e;
    stn_last_text_call(call, sizeof call);
    kit_qso_log(call, "PSK", mode == PSK_UI_63 ? "PSK63" : "PSK31", "599", "599");
}

void psk_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const scale[4] = { "0", "1 kHz", "2 kHz", "3 kHz" };

    load();                             /* as last saved */
    memset(&r, 0, sizeof r);
    (void)macro_ui_open();              /* the macros lent while open; none: no macro keys */
    dig_page_build(&r.p, root, top, exit, SPAN_HZ, scale, LO_HZ);
    stn_touch_text(r.p.text);           /* a call in the text tapped: its station */
    dig_page_log_key(&r.p, on_log);
    kit_qso_set_busy(psk_tx_on_air);    /* never over the stop key, also before it is on the air */
    lv_obj_add_event_cb(r.p.wf, on_wf, LV_EVENT_CLICKED, 0);
    r.line = dig_page_line(&r.p, UI_AMBER);
    dig_page_key(&r.p, top + 2, KEY_H, on_mode, tr(STR_PSK_MODE), &r.mode_val);
    dig_page_key(&r.p, top + 2 + KEY_DY, KEY_H, on_afc, tr(STR_PSK_AFC), &r.afc_val);
    dig_page_key(&r.p, top + 2 + 2 * KEY_DY, KEY_H, on_sql, tr(STR_PSK_SQL), &r.sql_val);
    dig_page_key(&r.p, top + 2 + 3 * KEY_DY, KEY_H, on_clear, tr(STR_PSK_CLEAR), 0);
    dig_page_key(&r.p, top + 2 + 4 * KEY_DY, KEY_H, on_tx, tr(STR_PSK_TX), 0);
    dig_page_return(&r.p, top + 190);
    r.line_shown = r.keys_shown = r.sig_shown = -1;
    retune();
}

void psk_ui_update(void)
{
    struct dig_rx_status s;
    const char *problem;
    int keys = (mode * 2 + afc) * SQL_N + sql_i;
    int at, sig;
    char t[96], imd[24];

    psk_tx_poll();                      /* the line's transmission ended when it is out */
    if (!r.p.root)
        return;
    dig_page_update(&r.p);
    dig_rx_status(&s);
    sig = s.mode == DIG_PSK && s.signal;
    /* the carrier as the AFC follows it, once the decoder runs */
    at = s.mode == DIG_PSK && s.psk_centihz > 0 ? (s.psk_centihz + 50) / 100 : hz;
    if (at != r.line_shown) {
        r.line_shown = at;
        dig_page_line_at(&r.p, r.line, at);
    }
    if (keys != r.keys_shown) {
        r.keys_shown = keys;
        lv_label_set_text(r.mode_val, mode_name(mode));
        lv_label_set_text(r.afc_val, afc ? tr(STR_PSK_ON) : tr(STR_PSK_OFF));
        lv_obj_set_style_text_color(r.afc_val, ui_c(afc ? UI_CYAN : UI_DIM), 0);
        lv_label_set_text_fmt(r.sql_val, "%d", sql_steps[sql_i]);
    }
    imd[0] = 0;
    if (s.mode == DIG_PSK && s.psk_imd != PSK_IMD_NONE)
        lv_snprintf(imd, sizeof imd, tr(STR_PSK_IMD_DB), s.psk_imd == PSK_IMD_NOISE ? "<" : "",
                    (s.psk_imd10 - 5) / 10);
    if (s.mode == DIG_PSK)
        lv_snprintf(t, sizeof t, tr(STR_PSK_HZ_Q), mode_name(mode),
                    s.psk_centihz / 100, s.psk_centihz / 10 % 10, s.psk_quality, imd);
    else
        lv_snprintf(t, sizeof t, "%s   %d Hz", mode_name(mode), hz);
    dig_page_set(r.p.info, r.p.info_shown, t);
    if (sig != r.sig_shown) {
        r.sig_shown = sig;
        lv_obj_set_style_text_color(r.p.info, ui_c(sig ? UI_GREEN : UI_FG), 0);
    }
    problem = dig_page_radio_problem(DIG_PAGE_PSK);
    if (psk_tx_on_air())
        lv_snprintf(t, sizeof t, "%s", tr(STR_PSK_TX));      /* sending */
    else if (problem)
        lv_snprintf(t, sizeof t, "%s", problem);
    else if (s.no_mem)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    else if (s.mode != DIG_PSK)
        lv_snprintf(t, sizeof t, tr(STR_PSK_STARTING_THE_DECODER));
    else if (s.bad)
        lv_snprintf(t, sizeof t, tr(STR_PSK_THE_DECODER_REFUSED_THIS));
    else if (!s.signal)
        lv_snprintf(t, sizeof t, tr(STR_PSK_NO_PSK_HEARD_HERE));
    else
        lv_snprintf(t, sizeof t, tr(STR_PSK_RECEIVING_TEXT_GARBLED_TRY), mode_name(mode_next(mode)));
    dig_page_set(r.p.status, r.p.status_shown, t);
}

void psk_ui_dial(int steps)
{
    struct dig_rx_status s;

    if (!r.p.root)
        return;
    dig_rx_status(&s);
    if (s.mode == DIG_PSK && s.psk_centihz > 0)
        hz = (s.psk_centihz + 50) / 100;    /* from where the AFC has it */
    hz += steps * STEP_HZ;
    retune();
}

void psk_ui_closed(void)
{
    psk_tx_stop();                      /* nobody left to end it: now */
    r.kbd_panel = r.kbd_ta = 0;         /* deleted with the page */
    dig_page_closed(&r.p);       /* the waterfall's pixels given back */
    macro_ui_close();                   /* the macros' memory back */
    dig_rx_off();
}
