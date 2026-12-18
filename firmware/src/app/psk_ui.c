/* The PSK receive page: see psk_ui.h */
#include <string.h>
#include "dig_cfg.h"
#include "dig_rx.h"
#include "dig_tune.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "menu_ui.h"
#include "psk_dec.h"
#include "psk_ui.h"
#include "theme.h"
#include "lang.h"

#define SPAN_HZ  3000                   /* across the waterfall */
#define STEP_HZ  2                      /* a MULTI step */
#define SNAP     2                      /* a touch: the signal this many bins either side */
#define SNAP_MIN10 60                   /* .. 6 dB over the floor */
#define LO_HZ    200                    /* where the carrier may be put */
#define HI_HZ    3000
#define KEY_H    34
#define KEY_DY   37

static const int sql_steps[] = { 0, 15, PSK_DEC_SQUELCH, 50, 70 };
#define SQL_N ((int)(sizeof sql_steps / sizeof sql_steps[0]))

/* as last left, kept in the settings file (app/dig_cfg.h, bytes 609..613)
 * and read again when the page opens. At first PSK31 at 1000 Hz, AFC on,
 * the decoder's squelch */
static int hz = 1000, mode = PSK_UI_31, afc = 1, sql_i = 2;
static unsigned tune;                   /* counts the tunings (dig_psk_cfg.tune) */
_Static_assert(SQL_N == DIG_CFG_PSK_SQLS && LO_HZ == DIG_CFG_PSK_LO && HI_HZ == DIG_CFG_PSK_HI,
               "dig_cfg.h keeps what this page can take");

static void load(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    hz = d.psk.hz;
    mode = d.psk.mode == 1 ? PSK_UI_63 : PSK_UI_31;
    afc = d.psk.afc;
    sql_i = d.psk.sql_i;
}

/* the page's choices into the settings (saved a few seconds later) */
static void save(void)
{
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.psk.hz = hz;
    d.psk.mode = mode == PSK_UI_63;
    d.psk.afc = afc;
    d.psk.sql_i = sql_i;
    dig_cfg_store(&d);
}

static struct {
    struct dig_page p;
    lv_obj_t *line, *mode_val, *afc_val, *sql_val;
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
    mode = mode == PSK_UI_31 ? PSK_UI_63 : PSK_UI_31;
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

/* a touch on the waterfall: the carrier on the signal there */
static void on_wf(lv_event_t *e)
{
    int bin = DIG_HZ_BIN(dig_page_touch_hz(&r.p));

    (void)e;
    bin = dig_snap(r.p.db, r.p.bins, bin, SNAP, r.p.floor10, SNAP_MIN10);
    hz = DIG_BIN_HZ(bin);
    retune();
}

void psk_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const scale[4] = { "0", "1 kHz", "2 kHz", "3 kHz" };

    load();                             /* as last saved */
    memset(&r, 0, sizeof r);
    dig_page_build(&r.p, root, top, exit, SPAN_HZ, scale, LO_HZ);
    lv_obj_add_event_cb(r.p.wf, on_wf, LV_EVENT_CLICKED, 0);
    r.line = dig_page_line(&r.p, UI_AMBER);
    dig_page_key(&r.p, top + 2, KEY_H, on_mode, tr(STR_PSK_MODE), &r.mode_val);
    dig_page_key(&r.p, top + 2 + KEY_DY, KEY_H, on_afc, tr(STR_PSK_AFC), &r.afc_val);
    dig_page_key(&r.p, top + 2 + 2 * KEY_DY, KEY_H, on_sql, tr(STR_PSK_SQL), &r.sql_val);
    dig_page_key(&r.p, top + 2 + 3 * KEY_DY, KEY_H, on_clear, tr(STR_PSK_CLEAR), 0);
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
        lv_label_set_text(r.mode_val, mode == PSK_UI_63 ? tr(STR_PSK_PSK63) : tr(STR_PSK_PSK31));
        lv_label_set_text(r.afc_val, afc ? tr(STR_PSK_ON) : tr(STR_PSK_OFF));
        lv_obj_set_style_text_color(r.afc_val, ui_c(afc ? UI_CYAN : UI_DIM), 0);
        lv_label_set_text_fmt(r.sql_val, "%d", sql_steps[sql_i]);
    }
    imd[0] = 0;
    if (s.mode == DIG_PSK && s.psk_imd != PSK_IMD_NONE)
        lv_snprintf(imd, sizeof imd, tr(STR_PSK_IMD_DB), s.psk_imd == PSK_IMD_NOISE ? "<" : "",
                    (s.psk_imd10 - 5) / 10);
    if (s.mode == DIG_PSK)
        lv_snprintf(t, sizeof t, tr(STR_PSK_HZ_Q), mode == PSK_UI_63 ? tr(STR_PSK_PSK63) : tr(STR_PSK_PSK31),
                    s.psk_centihz / 100, s.psk_centihz / 10 % 10, s.psk_quality, imd);
    else
        lv_snprintf(t, sizeof t, "%s   %d Hz", mode == PSK_UI_63 ? tr(STR_PSK_PSK63) : tr(STR_PSK_PSK31), hz);
    dig_page_set(r.p.info, r.p.info_shown, t);
    if (sig != r.sig_shown) {
        r.sig_shown = sig;
        lv_obj_set_style_text_color(r.p.info, ui_c(sig ? UI_GREEN : UI_FG), 0);
    }
    problem = dig_page_radio_problem(DIG_PAGE_PSK);
    if (problem)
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
        lv_snprintf(t, sizeof t, tr(STR_PSK_RECEIVING_TEXT_GARBLED_TRY), mode == PSK_UI_31 ? tr(STR_PSK_PSK63) : tr(STR_PSK_PSK31));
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
    dig_page_closed(&r.p);       /* the waterfall's pixels given back */
    dig_rx_off();
}

void psk_ui_open_tuned(int audio_hz, int m)
{
    if (!r.p.root)
        load();                         /* AFC and squelch as saved */
    hz = clamp_hz(audio_hz);
    mode = m == PSK_UI_63 ? PSK_UI_63 : PSK_UI_31;
    if (r.p.root)
        retune();
    else {
        save();                         /* the page opens with these */
        menu_ui_show(P_PSK);            /* built at the next update: psk_ui_build starts it at hz */
    }
}
